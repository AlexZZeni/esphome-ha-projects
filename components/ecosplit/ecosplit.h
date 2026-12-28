#pragma once

#include <vector>

#include "esphome/components/binary_sensor/binary_sensor.h"
#include "esphome/components/sensor/sensor.h"
#include "esphome/components/switch/switch.h"
#include "esphome/components/text_sensor/text_sensor.h"
#include "esphome/components/uart/uart.h"
#include "esphome/core/component.h"
#include "esphome/core/helpers.h"

namespace esphome::ecosplit {

class EcosplitClimate;

// Controle pela placa (só com transmit: true no YAML).
enum ControlState : uint8_t {
  CONTROL_OFF = 0,      // só escuta
  CONTROL_WAITING = 1,  // pronta para assumir quando o controlador da parede parar de responder
  CONTROL_ACTIVE = 2,   // respondendo às consultas da líder no lugar do controlador
};

// Quadro de onde vem cada valor.
enum Source : uint8_t {
  SOURCE_CONTROLLER = 0,  // C1 -> FE, 13 bytes: pedidos do controlador da parede
  SOURCE_UNIT = 1,        // 01 -> FE, 31 bytes: leituras da placa da condensadora líder
};

// Conversão do byte (ou dos bytes) para o valor publicado. Mapa em docs/carrier-ecosplit/protocolo.md.
enum Decode : uint8_t {
  DECODE_RAW = 0,          // byte como está
  DECODE_TEMPERATURE = 1,  // °C + 55
  DECODE_QUARTER = 2,      // passos de 0,25
  DECODE_DC_BUS = 3,       // passos de dc_bus_step volts
  DECODE_TENTHS_16 = 4,    // 16 bits, byte mais alto primeiro, em décimos
  DECODE_LOW_7 = 5,        // bits 0 a 6
  DECODE_TIMES_4 = 6,      // passos de 4
};

// Escuta o barramento RS-485 entre o controlador e a placa da condensadora.
//
// Controle: com transmit: true e a chave de controle ligada, a placa espera o controlador da parede parar de
// responder (tirado do cabo) e então responde às consultas da líder no lugar dele. Se outro controlador responder, ela
// para de responder e volta a esperar. Para devolver o comando ao controlador, desligue a chave antes de religá-lo.
//
// Modo sombra: a cada consulta da líder ao controlador, monta a resposta que a placa mandaria no lugar dele e
// compara com a resposta real, sem enviar nada. Serve para validar a montagem do quadro, a temperatura ambiente que
// seria enviada e se a placa vê as consultas a tempo, antes de trocar o controlador.
class Ecosplit : public Component, public uart::UARTDevice {
 public:
  void setup() override;
  void loop() override;
  void dump_config() override;
  float get_setup_priority() const override { return setup_priority::DATA; }

  void add_sensor(sensor::Sensor *sensor, uint8_t source, uint8_t index, uint8_t decode) {
    this->sensors_.push_back({sensor, source, index, decode, NAN});
  }
  void add_binary_sensor(binary_sensor::BinarySensor *sensor, uint8_t source, uint8_t index, uint8_t mask) {
    this->binary_sensors_.push_back({sensor, source, index, mask, -1});
  }
  void set_dc_bus_step(uint8_t step) { this->dc_bus_step_ = step; }
  void set_mode_text_sensor(text_sensor::TextSensor *sensor) { this->mode_sensor_ = sensor; }
  void set_error_text_sensor(text_sensor::TextSensor *sensor) { this->error_sensor_ = sensor; }
  void set_online_binary_sensor(binary_sensor::BinarySensor *sensor) { this->online_sensor_ = sensor; }

  // Temperatura ambiente para mandar à líder: a do Home Assistant e, sem ela, a da placa.
  void set_room_temperature_sensor(sensor::Sensor *sensor) { this->room_temperature_sensor_ = sensor; }
  void set_fallback_temperature_sensor(sensor::Sensor *sensor) { this->fallback_temperature_sensor_ = sensor; }
  // Resultados do modo sombra.
  void set_sent_temperature_sensor(sensor::Sensor *sensor) { this->sent_temperature_sensor_ = sensor; }
  void set_temperature_source_text_sensor(text_sensor::TextSensor *sensor) { this->temperature_source_sensor_ = sensor; }
  void set_reply_mismatches_sensor(sensor::Sensor *sensor) { this->reply_mismatches_sensor_ = sensor; }
  void set_missed_queries_sensor(sensor::Sensor *sensor) { this->missed_queries_sensor_ = sensor; }
  void set_unanswered_queries_sensor(sensor::Sensor *sensor) { this->unanswered_queries_sensor_ = sensor; }
  void set_loop_delay_sensor(sensor::Sensor *sensor) { this->loop_delay_sensor_ = sensor; }

  // Controle.
  void set_transmit(bool transmit) { this->transmit_ = transmit; }
  void set_climate(EcosplitClimate *climate) { this->climate_ = climate; }
  void set_control_switch(switch_::Switch *control_switch) { this->control_switch_ = control_switch; }
  void set_control_state_text_sensor(text_sensor::TextSensor *sensor) { this->control_state_sensor_ = sensor; }
  // Liga ou desliga a chave de controle. Devolve o estado que ficou valendo.
  bool set_control_enabled(bool enabled);
  bool is_active() const { return this->control_state_ == CONTROL_ACTIVE; }

  // Monta a resposta do controlador (C1 -> FE, 13 bytes). room em °C; NAN não é aceito.
  static void build_controller_frame(bool on, uint8_t setpoint, float room, uint8_t mode, uint8_t *out);

 protected:
  struct SensorBinding {
    sensor::Sensor *sensor;
    uint8_t source;
    uint8_t index;
    uint8_t decode;
    float last;
  };
  struct BinarySensorBinding {
    binary_sensor::BinarySensor *sensor;
    uint8_t source;
    uint8_t index;
    uint8_t mask;
    int8_t last;  // -1 = ainda não publicado
  };

  void parse_buffer_();
  void handle_frame_(const uint8_t *frame, uint8_t size);
  void publish_source_(uint8_t source, const uint8_t *frame);
  void set_online_(bool online);
  void shadow_reply_(const uint8_t *frame);
  void publish_shadow_stats_();
  float room_temperature_(const char **source);
  void publish_controller_frame_(const uint8_t *frame);
  void set_control_state_(ControlState state);
  void send_reply_();

  std::vector<uint8_t> buffer_;
  std::vector<SensorBinding> sensors_;
  std::vector<BinarySensorBinding> binary_sensors_;
  text_sensor::TextSensor *mode_sensor_{nullptr};
  text_sensor::TextSensor *error_sensor_{nullptr};
  binary_sensor::BinarySensor *online_sensor_{nullptr};
  uint8_t dc_bus_step_{4};
  uint8_t last_mode_{0};
  int16_t last_error_{-1};  // -1 = ainda não publicado
  bool online_{false};
  bool online_published_{false};
  uint32_t last_frame_ms_{0};
  uint32_t valid_frames_{0};
  uint32_t invalid_frames_{0};

  sensor::Sensor *room_temperature_sensor_{nullptr};
  sensor::Sensor *fallback_temperature_sensor_{nullptr};
  sensor::Sensor *sent_temperature_sensor_{nullptr};
  text_sensor::TextSensor *temperature_source_sensor_{nullptr};
  sensor::Sensor *reply_mismatches_sensor_{nullptr};
  sensor::Sensor *missed_queries_sensor_{nullptr};
  sensor::Sensor *unanswered_queries_sensor_{nullptr};
  sensor::Sensor *loop_delay_sensor_{nullptr};
  HighFrequencyLoopRequester high_frequency_;
  bool query_pending_{false};
  uint32_t query_us_{0};
  uint32_t queries_{0};
  uint32_t reply_mismatches_{0};
  uint32_t missed_queries_{0};      // resposta do controlador sem a placa ter visto a consulta
  uint32_t unanswered_queries_{0};  // consulta sem resposta do controlador
  // Janela de 60 s para as estatísticas de tempo.
  uint32_t window_start_ms_{0};
  uint32_t last_loop_us_{0};
  uint32_t max_loop_gap_us_{0};
  uint32_t reply_delay_min_us_{UINT32_MAX};
  uint32_t reply_delay_max_us_{0};
  uint32_t reply_delay_sum_us_{0};
  uint32_t reply_delay_count_{0};
  const char *last_temperature_source_{nullptr};

  bool transmit_{false};
  EcosplitClimate *climate_{nullptr};
  switch_::Switch *control_switch_{nullptr};
  text_sensor::TextSensor *control_state_sensor_{nullptr};
  ControlState control_state_{CONTROL_OFF};
  uint8_t unanswered_streak_{0};  // consultas seguidas sem resposta do controlador
  bool reply_due_{false};
  uint8_t last_sent_[13]{};
  uint32_t stray_bytes_{0};  // bytes descartados pelo leitor, fora de qualquer quadro válido
  uint32_t stray_at_send_{0};
  bool checking_interference_{false};
  uint8_t interference_streak_{0};  // ciclos seguidos com bytes estranhos depois da resposta da placa
  float last_room_{NAN};      // última temperatura ambiente no cabo, para quando nenhuma fonte tem valor
  uint32_t replies_sent_{0};
  uint32_t replies_skipped_{0};
  uint32_t takeovers_{0};
};

}  // namespace esphome::ecosplit
