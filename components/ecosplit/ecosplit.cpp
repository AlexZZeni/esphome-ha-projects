#include "ecosplit.h"

#include <cmath>
#include <cstdio>

#include "esphome/core/hal.h"
#include "esphome/core/helpers.h"
#include "esphome/core/log.h"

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

static const uint8_t CONTROLLER_MODE_BYTE = 10;
static const uint8_t UNIT_ERROR_BYTE = 6;  // código do erro atual, em binário: 24 = E-24. 0 sem erro
static const uint8_t TEMPERATURE_OFFSET = 55;

// Sem quadro válido por este tempo, os valores deixam de valer. O ciclo normal é de 656 ms.
static const uint32_t OFFLINE_TIMEOUT_MS = 5000;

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

void Ecosplit::loop() {
  uint8_t byte;
  while (this->available() && this->read_byte(&byte)) {
    this->buffer_.push_back(byte);
    this->parse_buffer_();
  }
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
      this->buffer_.erase(this->buffer_.begin());
      continue;
    }
    if (this->buffer_.size() < 5)
      return;
    uint8_t size = this->buffer_[4];
    if (size < MIN_FRAME_SIZE || size > MAX_BUFFER) {
      this->invalid_frames_++;
      this->buffer_.erase(this->buffer_.begin());
      continue;
    }
    if (this->buffer_.size() < size)
      return;
    if (!checksum_ok(this->buffer_.data(), size)) {
      this->invalid_frames_++;
      ESP_LOGV(TAG, "Quadro com verificação errada: %s", format_hex_pretty(this->buffer_.data(), size).c_str());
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
  ESP_LOGV(TAG, "%02X -> %02X: %s", src, dst, format_hex_pretty(frame, size).c_str());

  if (src == ADDR_CONTROLLER && dst == ADDR_ALL && size == CONTROLLER_FRAME_SIZE) {
    this->publish_source_(SOURCE_CONTROLLER, frame);
    uint8_t mode = frame[CONTROLLER_MODE_BYTE];
    if (this->mode_sensor_ != nullptr && mode != this->last_mode_) {
      this->last_mode_ = mode;
      this->mode_sensor_->publish_state(mode_name(mode));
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
                "Carrier Ecosplit (só escuta):\n"
                "  Barramento DC: passos de %u V\n"
                "  Sensores: %u\n"
                "  Sensores binários: %u\n"
                "  Quadros válidos: %u, descartados: %u",
                (unsigned) this->dc_bus_step_, (unsigned) this->sensors_.size(),
                (unsigned) this->binary_sensors_.size(),
                (unsigned) this->valid_frames_, (unsigned) this->invalid_frames_);
}

}  // namespace esphome::ecosplit
