#include "ecosplit.h"
#include "ecosplit_climate.h"

#include <cmath>
#include <cstdio>
#include <cstring>

#include "esphome/core/hal.h"
#include "esphome/core/helpers.h"
#include "esphome/core/log.h"

#ifdef USE_API
#include "esphome/components/api/api_server.h"
#endif

namespace esphome::ecosplit {

static const char *const TAG = "ecosplit";

// Formato do quadro: 9A 56 | origem | destino | tamanho | dados | XOR | soma.
static const uint8_t HEADER_0 = 0x9A;
static const uint8_t HEADER_1 = 0x56;
static const uint8_t MIN_FRAME_SIZE = 7;
static const size_t MAX_BUFFER = 64;

static const uint8_t ADDR_CONTROLLER = 0xC1;
static const uint8_t ADDR_UNIT = 0x01;
static const uint8_t ADDR_ALL = 0xFE;
static const uint8_t CONTROLLER_FRAME_SIZE = 13;
static const uint8_t UNIT_FRAME_SIZE = 31;

static const uint8_t QUERY_FRAME_SIZE = 9;

static const uint8_t CONTROLLER_POWER_SETPOINT_BYTE = 5;  // bit 7 ligado, bits 0 a 6 temperatura desejada
static const uint8_t CONTROLLER_ROOM_BYTE = 6;            // e 7: décimos de °C, byte mais alto primeiro
static const uint8_t CONTROLLER_MODE_BYTE = 10;
static const uint8_t UNIT_ERROR_BYTE = 6;  // código do erro atual, em binário: 24 = E-24. 0 sem erro
static const uint8_t TEMPERATURE_OFFSET = 55;

// Sem quadro válido por este tempo, os valores deixam de valer. O ciclo normal é de 656 ms.
static const uint32_t OFFLINE_TIMEOUT_MS = 5000;
static const uint32_t SHADOW_WINDOW_MS = 60000;

// Tempos da resposta, contados de quando a placa termina de receber a consulta. O controlador da parede começa a
// responder uns 20 ms depois disso (35 ms depois do início da consulta, no protocolo.md). Depois do limite, a placa
// não responde mais àquela consulta, para não falar junto com a líder.
static const uint32_t REPLY_DELAY_US = 18000;
static const uint32_t REPLY_LATEST_US = 30000;
// O módulo não devolve o que a placa manda: enquanto ele transmite, a saída TXD dele fica solta e o pull-up segura o
// pino de RX em 1. Bytes fora de quadro depois da resposta podem ser outro aparelho falando junto, ou um pulso do
// próprio módulo ao voltar a ouvir. Por enquanto só ficam no log, até sabermos qual dos dois aparece.
// Consultas seguidas sem resposta do controlador antes de a placa assumir (o ciclo é de 656 ms).
static const uint8_t TAKEOVER_STREAK = 3;

// Faixa aceita para a temperatura ambiente enviada à líder. Fora dela, vale a próxima fonte.
static const float ROOM_MIN = 0.0f;
static const float ROOM_MAX = 50.0f;

static bool checksum_ok(const uint8_t *frame, uint8_t size) {
  uint8_t xor_value = 0;
  uint8_t sum = 0;
  for (uint8_t i = 0; i < size - 2; i++) {
    xor_value ^= frame[i];
    sum += frame[i];
  }
  sum += xor_value;
  return frame[size - 2] == xor_value && frame[size - 1] == sum;
}

static float decode_value(const uint8_t *frame, uint8_t index, uint8_t decode, uint8_t dc_bus_step) {
  uint8_t value = frame[index];
  switch (decode) {
    case DECODE_TEMPERATURE:
      return static_cast<float>(value) - TEMPERATURE_OFFSET;
    case DECODE_QUARTER:
      return value * 0.25f;
    case DECODE_DC_BUS:
      return static_cast<float>(value) * dc_bus_step;
    case DECODE_TENTHS_16:
      return ((static_cast<uint16_t>(value) << 8) | frame[index + 1]) / 10.0f;
    case DECODE_LOW_7:
      return value & 0x7F;
    case DECODE_TIMES_4:
      return value * 4.0f;
    default:
      return value;
  }
}

static const char *mode_name(uint8_t mode) {
  switch (mode) {
    case 1:
      return "Frio";
    case 2:
      return "Aquecer";
    case 3:
      return "Ventilar";
    default:
      return "Desconhecido";
  }
}

// Tabela 5.12 do manual de instalação do Ecosplit, para os modelos de 380 e 440 V.
static const char *error_name(uint8_t code) {
  switch (code) {
    case 1:
      return "Sequência de fase errada";
    case 2:
      return "Falta de fase";
    case 3:
      return "Sensor da temperatura externa";
    case 4:
      return "Sensor do condensador";
    case 5:
      return "Sensor de sucção";
    case 6:
      return "Sensor de descarga 1";
    case 7:
      return "Sensor de descarga 2";
    case 8:
      return "Pressão de sucção baixa";
    case 9:
      return "Pressão de descarga alta";
    case 10:
      return "Pressão de sucção baixa repetida";
    case 11:
      return "Pressão de descarga alta repetida";
    case 12:
      return "Comunicação";
    case 13:
      return "Descarga 1 quente";
    case 14:
      return "Descarga 2 quente";
    case 15:
      return "Chaves DIP";
    case 16:
      return "Parada de emergência";
    case 17:
      return "Condensador quente";
    case 18:
      return "Conexão do compressor inverter";
    case 19:
      return "Conexão do controle";
    case 20:
      return "Corrente alta no compressor fixo 1";
    case 21:
      return "Corrente alta no compressor fixo 2";
    case 22:
      return "Sensor remoto";
    case 23:
      return "Comunicação com a placa do ventilador";
    case 24:
      return "Temperatura de sucção alta";
    case 25:
      return "Temperatura de sucção baixa";
    case 27:
      return "Comunicação com a escrava 2";
    case 28:
      return "Comunicação com a escrava 3";
    case 38:
      return "Corrente alta na placa do compressor";
    case 40:
      return "Placa do inverter (corrente)";
    case 41:
      return "Placa do inverter (processadores)";
    case 42:
      return "Sensor do dissipador do inverter";
    case 43:
      return "Falta de fase na placa do inverter";
    case 44:
      return "Módulo inverter quente";
    case 45:
      return "Módulo inverter";
    case 46:
      return "Placa do inverter";
    case 47:
      return "Corrente alta no compressor inverter";
    case 48:
      return "Tensão do barramento DC";
    case 49:
      return "Dissipador do inverter quente";
    case 50:
      return "Corrente alta no ventilador";
    case 51:
      return "Corrente alta na placa do ventilador";
    case 52:
      return "Motor do ventilador travado";
    case 53:
      return "Falta de fase no ventilador";
    case 54:
      return "Ventilador lento";
    case 55:
      return "Sobrecarga na partida do ventilador";
    case 56:
      return "Sensor hall do ventilador";
    case 57:
      return "Placa do ventilador";
    case 58:
      return "Barramento DC da placa do ventilador";
    case 59:
      return "Placa do ventilador quente";
    case 60:
      return "Processador";
    default:
      return "Desconhecido";
  }
}

void Ecosplit::setup() {
  // O controlador responde 35 ms depois da consulta. O loop normal roda a cada 16 ms ou mais, então o modo sombra
  // mede o loop rápido, o mesmo que vai ser usado para responder.
  this->high_frequency_.start();
  this->window_start_ms_ = millis();
  this->last_loop_us_ = micros();
  if (this->control_state_sensor_ != nullptr && !this->control_state_sensor_->has_state())
    this->set_control_state_(this->control_state_);
}

void Ecosplit::build_controller_frame(bool on, uint8_t setpoint, float room, uint8_t mode, uint8_t *out) {
  int tenths = static_cast<int>(lroundf(room * 10.0f));
  if (tenths < 0)
    tenths = 0;
  out[0] = HEADER_0;
  out[1] = HEADER_1;
  out[2] = ADDR_CONTROLLER;
  out[3] = ADDR_ALL;
  out[4] = CONTROLLER_FRAME_SIZE;
  out[5] = (on ? 0x80 : 0x00) | (setpoint & 0x7F);
  out[6] = (tenths >> 8) & 0xFF;
  out[7] = tenths & 0xFF;
  out[8] = 0x00;  // sempre 00 00 nas capturas
  out[9] = 0x00;
  out[10] = mode;
  uint8_t xor_value = 0;
  uint8_t sum = 0;
  for (uint8_t i = 0; i < CONTROLLER_FRAME_SIZE - 2; i++) {
    xor_value ^= out[i];
    sum += out[i];
  }
  out[11] = xor_value;
  out[12] = sum + xor_value;
}

void Ecosplit::loop() {
  uint32_t now_us = micros();
  uint32_t gap = now_us - this->last_loop_us_;
  this->last_loop_us_ = now_us;
  if (gap > this->max_loop_gap_us_)
    this->max_loop_gap_us_ = gap;
  if (millis() - this->window_start_ms_ >= SHADOW_WINDOW_MS)
    this->publish_shadow_stats_();

  uint8_t byte;
  while (this->available() && this->read_byte(&byte)) {
    this->buffer_.push_back(byte);
    this->parse_buffer_();
  }
  if (this->reply_due_ && micros() - this->query_us_ >= REPLY_DELAY_US)
    this->send_reply_();
  if (this->online_ && millis() - this->last_frame_ms_ > OFFLINE_TIMEOUT_MS) {
    ESP_LOGW(TAG, "Nenhum quadro válido há %u ms", (unsigned) OFFLINE_TIMEOUT_MS);
    this->set_online_(false);
  } else if (!this->online_published_ && millis() > OFFLINE_TIMEOUT_MS) {
    // Nunca chegou um quadro desde que ligou: avisa o Home Assistant em vez de ficar sem estado.
    ESP_LOGW(TAG, "Nenhum quadro válido desde que a placa ligou. Confira A, B e GND");
    this->set_online_(false);
  }
}

// Acha quadros completos no buffer e descarta bytes que não formam um quadro válido.
void Ecosplit::parse_buffer_() {
  while (!this->buffer_.empty()) {
    if (this->buffer_[0] != HEADER_0 || (this->buffer_.size() > 1 && this->buffer_[1] != HEADER_1)) {
      this->stray_bytes_++;
      this->buffer_.erase(this->buffer_.begin());
      continue;
    }
    if (this->buffer_.size() < 5)
      return;
    uint8_t size = this->buffer_[4];
    if (size < MIN_FRAME_SIZE || size > MAX_BUFFER) {
      this->invalid_frames_++;
      this->stray_bytes_++;
      this->buffer_.erase(this->buffer_.begin());
      continue;
    }
    if (this->buffer_.size() < size)
      return;
    if (!checksum_ok(this->buffer_.data(), size)) {
      this->invalid_frames_++;
      char hex[format_hex_pretty_size(MAX_BUFFER)];
      ESP_LOGV(TAG, "Quadro com verificação errada: %s",
               format_hex_pretty_to(hex, this->buffer_.data(), size, '.'));
      this->stray_bytes_++;
      this->buffer_.erase(this->buffer_.begin());
      continue;
    }
    this->handle_frame_(this->buffer_.data(), size);
    this->buffer_.erase(this->buffer_.begin(), this->buffer_.begin() + size);
  }
}

void Ecosplit::handle_frame_(const uint8_t *frame, uint8_t size) {
  this->valid_frames_++;
  this->last_frame_ms_ = millis();
  if (!this->online_)
    this->set_online_(true);

  uint8_t src = frame[2];
  uint8_t dst = frame[3];
  char hex[format_hex_pretty_size(MAX_BUFFER)];
  ESP_LOGV(TAG, "%02X -> %02X: %s", src, dst, format_hex_pretty_to(hex, frame, size, '.'));

  if (src == ADDR_UNIT && this->checking_interference_) {
    // Primeiro quadro da líder depois da resposta da placa: houve bytes estranhos no meio?
    this->checking_interference_ = false;
    uint32_t stray = this->stray_bytes_ - this->stray_at_send_;
    if (stray > 0) {
      this->interference_streak_++;
      ESP_LOGW(TAG, "%u bytes fora de quadro depois da resposta da placa (%u ciclos seguidos)", (unsigned) stray,
               (unsigned) this->interference_streak_);
    } else {
      this->interference_streak_ = 0;
    }
  }

  if (src == ADDR_UNIT) {
    // Qualquer quadro da líder depois de uma consulta sem resposta: o controlador não respondeu.
    if (this->query_pending_) {
      this->query_pending_ = false;
      this->unanswered_queries_++;
      this->unanswered_streak_++;
      ESP_LOGW(TAG, "A líder consultou o controlador e ele não respondeu (%u seguidas)",
               (unsigned) this->unanswered_streak_);
      if (this->control_state_ == CONTROL_WAITING && this->unanswered_streak_ >= TAKEOVER_STREAK) {
        ESP_LOGW(TAG, "O controlador da parede não responde. A placa assume no lugar dele");
        this->takeovers_++;
        this->set_control_state_(CONTROL_ACTIVE);
      }
    }
    if (dst == ADDR_CONTROLLER && size == QUERY_FRAME_SIZE) {
      this->query_pending_ = true;
      this->query_us_ = micros();
      this->queries_++;
      if (this->control_state_ == CONTROL_ACTIVE)
        this->reply_due_ = true;
    }
  }

  if (src == ADDR_CONTROLLER && dst == ADDR_ALL && size == CONTROLLER_FRAME_SIZE) {
    float room = ((frame[CONTROLLER_ROOM_BYTE] << 8) | frame[CONTROLLER_ROOM_BYTE + 1]) / 10.0f;
    if (this->control_state_ == CONTROL_ACTIVE) {
      ESP_LOGW(TAG, "Outro controlador respondeu no cabo. A placa para de responder e volta a esperar");
      this->set_control_state_(CONTROL_WAITING);
    }
    this->unanswered_streak_ = 0;
    this->last_room_ = room;
    this->shadow_reply_(frame);
    this->publish_controller_frame_(frame);
    if (this->climate_ != nullptr) {
      this->climate_->mirror(frame[CONTROLLER_POWER_SETPOINT_BYTE] & 0x80,
                             frame[CONTROLLER_POWER_SETPOINT_BYTE] & 0x7F, frame[CONTROLLER_MODE_BYTE], room);
    }
  } else if (src == ADDR_UNIT && dst == ADDR_ALL && size == UNIT_FRAME_SIZE) {
    this->publish_source_(SOURCE_UNIT, frame);
    uint8_t error = frame[UNIT_ERROR_BYTE];
    if (this->error_sensor_ != nullptr && error != this->last_error_) {
      this->last_error_ = error;
      if (error == 0) {
        this->error_sensor_->publish_state("Sem erro");
      } else {
        char text[64];
        snprintf(text, sizeof(text), "E-%02u: %s", (unsigned) error, error_name(error));
        this->error_sensor_->publish_state(text);
      }
    }
  }
}

void Ecosplit::publish_controller_frame_(const uint8_t *frame) {
  this->publish_source_(SOURCE_CONTROLLER, frame);
  uint8_t mode = frame[CONTROLLER_MODE_BYTE];
  if (this->mode_sensor_ != nullptr && mode != this->last_mode_) {
    this->last_mode_ = mode;
    this->mode_sensor_->publish_state(mode_name(mode));
  }
}

bool Ecosplit::set_control_enabled(bool enabled) {
  if (!enabled) {
    if (this->control_state_ != CONTROL_OFF)
      ESP_LOGI(TAG, "Controle desligado: a placa só escuta");
    this->set_control_state_(CONTROL_OFF);
    return false;
  }
  if (!this->transmit_ || this->climate_ == nullptr) {
    ESP_LOGE(TAG, "Controle indisponível: falta transmit: true ou o climate no YAML");
    this->set_control_state_(CONTROL_OFF);
    return false;
  }
  if (this->control_state_ == CONTROL_OFF) {
    ESP_LOGI(TAG, "Controle ligado: a placa assume quando o controlador da parede parar de responder");
    this->unanswered_streak_ = 0;
    this->set_control_state_(CONTROL_WAITING);
  }
  return true;
}

void Ecosplit::set_control_state_(ControlState state) {
  bool changed = state != this->control_state_;
  this->control_state_ = state;
  if (state != CONTROL_ACTIVE) {
    this->reply_due_ = false;
    this->checking_interference_ = false;
  }
  this->interference_streak_ = 0;
  if (this->control_switch_ != nullptr && this->control_switch_->state != (state != CONTROL_OFF))
    this->control_switch_->publish_state(state != CONTROL_OFF);
  if (this->control_state_sensor_ != nullptr && (changed || !this->control_state_sensor_->has_state())) {
    switch (state) {
      case CONTROL_OFF:
        this->control_state_sensor_->publish_state("Desligado, só escuta");
        break;
      case CONTROL_WAITING:
        this->control_state_sensor_->publish_state("Esperando, o controlador da parede responde");
        break;
      case CONTROL_ACTIVE:
        this->control_state_sensor_->publish_state("Respondendo no lugar do controlador");
        break;
    }
  }
}

void Ecosplit::send_reply_() {
  this->reply_due_ = false;
  this->query_pending_ = false;
  uint32_t elapsed = micros() - this->query_us_;
  if (elapsed > REPLY_LATEST_US || this->available() > 0) {
    // Tarde demais, ou alguém já está falando no cabo: não arrisca falar junto.
    this->replies_skipped_++;
    ESP_LOGW(TAG, "Resposta não enviada: %.1f ms depois da consulta, %d bytes chegando", elapsed / 1000.0f,
             this->available());
    return;
  }
  const char *source;
  float room = this->room_temperature_(&source);
  if (std::isnan(room))
    room = this->last_room_;
  if (std::isnan(room))
    room = this->climate_->desired_setpoint();  // sem nenhuma leitura: a líder vê o ambiente já na temperatura
  build_controller_frame(this->climate_->desired_on(), this->climate_->desired_setpoint(), room,
                         this->climate_->desired_mode_byte(), this->last_sent_);
  this->write_array(this->last_sent_, CONTROLLER_FRAME_SIZE);
  this->stray_at_send_ = this->stray_bytes_;
  this->checking_interference_ = true;
  this->replies_sent_++;
  this->last_room_ = room;
  this->climate_->set_room(room);
  // O módulo não devolve o que a placa manda: os sensores do controlador mostram o que ela mandou.
  this->publish_controller_frame_(this->last_sent_);
}

// Publica só o que mudou, para não encher o histórico do Home Assistant a cada 656 ms.
void Ecosplit::publish_source_(uint8_t source, const uint8_t *frame) {
  for (auto &binding : this->sensors_) {
    if (binding.source != source)
      continue;
    float value = decode_value(frame, binding.index, binding.decode, this->dc_bus_step_);
    if (value != binding.last) {
      binding.last = value;
      binding.sensor->publish_state(value);
    }
  }
  for (auto &binding : this->binary_sensors_) {
    if (binding.source != source)
      continue;
    int8_t state = (frame[binding.index] & binding.mask) ? 1 : 0;
    if (state != binding.last) {
      binding.last = state;
      binding.sensor->publish_state(state);
    }
  }
}

// Compara a resposta real do controlador com a que a placa montaria a partir do mesmo estado.
void Ecosplit::shadow_reply_(const uint8_t *frame) {
  if (this->query_pending_) {
    this->query_pending_ = false;
    uint32_t delay = micros() - this->query_us_;
    this->reply_delay_sum_us_ += delay;
    this->reply_delay_count_++;
    if (delay < this->reply_delay_min_us_)
      this->reply_delay_min_us_ = delay;
    if (delay > this->reply_delay_max_us_)
      this->reply_delay_max_us_ = delay;
  } else if (this->queries_ > 0) {  // logo depois de ligar, a primeira consulta pode ter passado antes
    this->missed_queries_++;
    ESP_LOGW(TAG, "Resposta do controlador sem a placa ter visto a consulta");
  }

  bool on = frame[CONTROLLER_POWER_SETPOINT_BYTE] & 0x80;
  uint8_t setpoint = frame[CONTROLLER_POWER_SETPOINT_BYTE] & 0x7F;
  float room = ((frame[CONTROLLER_ROOM_BYTE] << 8) | frame[CONTROLLER_ROOM_BYTE + 1]) / 10.0f;
  uint8_t built[CONTROLLER_FRAME_SIZE];
  build_controller_frame(on, setpoint, room, frame[CONTROLLER_MODE_BYTE], built);
  if (memcmp(built, frame, CONTROLLER_FRAME_SIZE) != 0) {
    this->reply_mismatches_++;
    char real_hex[format_hex_pretty_size(CONTROLLER_FRAME_SIZE)];
    char built_hex[format_hex_pretty_size(CONTROLLER_FRAME_SIZE)];
    ESP_LOGW(TAG, "Resposta simulada diferente da real:\n  real:     %s\n  simulada: %s",
             format_hex_pretty_to(real_hex, frame, CONTROLLER_FRAME_SIZE, '.'),
             format_hex_pretty_to(built_hex, built, CONTROLLER_FRAME_SIZE, '.'));
  }
}

float Ecosplit::room_temperature_(const char **source) {
  auto valid = [](float value) { return !std::isnan(value) && value >= ROOM_MIN && value <= ROOM_MAX; };
  bool api_connected = true;
#ifdef USE_API
  api_connected = api::global_api_server != nullptr && api::global_api_server->is_connected();
#endif
  if (this->room_temperature_sensor_ != nullptr && api_connected && valid(this->room_temperature_sensor_->state)) {
    *source = "Home Assistant";
    return this->room_temperature_sensor_->state;
  }
  if (this->fallback_temperature_sensor_ != nullptr && valid(this->fallback_temperature_sensor_->state)) {
    *source = "Placa";
    return this->fallback_temperature_sensor_->state;
  }
  *source = "Nenhuma";
  return NAN;
}

void Ecosplit::publish_shadow_stats_() {
  const char *source;
  float room = this->room_temperature_(&source);
  if (this->sent_temperature_sensor_ != nullptr)
    this->sent_temperature_sensor_->publish_state(room);
  if (this->temperature_source_sensor_ != nullptr && source != this->last_temperature_source_) {
    this->last_temperature_source_ = source;
    this->temperature_source_sensor_->publish_state(source);
  }
  if (this->reply_mismatches_sensor_ != nullptr)
    this->reply_mismatches_sensor_->publish_state(this->reply_mismatches_);
  if (this->missed_queries_sensor_ != nullptr)
    this->missed_queries_sensor_->publish_state(this->missed_queries_);
  if (this->unanswered_queries_sensor_ != nullptr)
    this->unanswered_queries_sensor_->publish_state(this->unanswered_queries_);
  if (this->loop_delay_sensor_ != nullptr)
    this->loop_delay_sensor_->publish_state(this->max_loop_gap_us_ / 1000.0f);

  if (this->reply_delay_count_ > 0) {
    ESP_LOGD(TAG,
             "Modo sombra: %u respostas, da consulta à resposta %.1f a %.1f ms (média %.1f), maior intervalo do loop "
             "%.1f ms, temperatura para a líder %.1f °C (%s)",
             (unsigned) this->reply_delay_count_, this->reply_delay_min_us_ / 1000.0f,
             this->reply_delay_max_us_ / 1000.0f, this->reply_delay_sum_us_ / 1000.0f / this->reply_delay_count_,
             this->max_loop_gap_us_ / 1000.0f, room, source);
  }
  this->window_start_ms_ = millis();
  this->max_loop_gap_us_ = 0;
  this->reply_delay_min_us_ = UINT32_MAX;
  this->reply_delay_max_us_ = 0;
  this->reply_delay_sum_us_ = 0;
  this->reply_delay_count_ = 0;
}

void Ecosplit::set_online_(bool online) {
  this->online_ = online;
  if (this->online_sensor_ != nullptr && (!this->online_published_ || this->online_sensor_->state != online)) {
    this->online_published_ = true;
    this->online_sensor_->publish_state(online);
  }
  if (online)
    return;
  // Sem comunicação, os últimos valores não valem mais. Eles voltam no próximo quadro.
  for (auto &binding : this->sensors_) {
    binding.last = NAN;
    binding.sensor->publish_state(NAN);
  }
  for (auto &binding : this->binary_sensors_)
    binding.last = -1;
  this->last_mode_ = 0;
  if (this->mode_sensor_ != nullptr)
    this->mode_sensor_->publish_state("Sem comunicação");
  this->last_error_ = -1;
  if (this->error_sensor_ != nullptr)
    this->error_sensor_->publish_state("Sem comunicação");
}

void Ecosplit::dump_config() {
  ESP_LOGCONFIG(TAG,
                "Carrier Ecosplit (%s):\n"
                "  Barramento DC: passos de %u V\n"
                "  Sensores: %u\n"
                "  Sensores binários: %u\n"
                "  Quadros válidos: %u, descartados: %u, bytes fora de quadro: %u\n"
                "  Modo sombra: %u consultas, %u respostas simuladas diferentes, %u consultas perdidas, %u sem "
                "resposta do controlador",
                this->transmit_ ? "pode responder no lugar do controlador" : "só escuta",
                (unsigned) this->dc_bus_step_, (unsigned) this->sensors_.size(),
                (unsigned) this->binary_sensors_.size(),
                (unsigned) this->valid_frames_, (unsigned) this->invalid_frames_, (unsigned) this->stray_bytes_,
                (unsigned) this->queries_,
                (unsigned) this->reply_mismatches_, (unsigned) this->missed_queries_,
                (unsigned) this->unanswered_queries_);
  if (this->transmit_) {
    ESP_LOGCONFIG(TAG, "  Controle: %u vezes assumiu, %u respostas enviadas, %u não enviadas",
                  (unsigned) this->takeovers_, (unsigned) this->replies_sent_, (unsigned) this->replies_skipped_);
  }
}

}  // namespace esphome::ecosplit
