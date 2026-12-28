#include "ecosplit_climate.h"

#include <cmath>

#include "esphome/core/log.h"

namespace esphome::ecosplit {

static const char *const TAG = "ecosplit.climate";

// Faixa do controlador ECOCKFR6A (docs/carrier-ecosplit/protocolo.md).
static const float SETPOINT_MIN = 17.0f;
static const float SETPOINT_MAX = 30.0f;
static const float SETPOINT_DEFAULT = 24.0f;

static climate::ClimateMode mode_from_byte(uint8_t mode_byte) {
  switch (mode_byte) {
    case 2:
      return climate::CLIMATE_MODE_HEAT;
    case 3:
      return climate::CLIMATE_MODE_FAN_ONLY;
    default:
      return climate::CLIMATE_MODE_COOL;
  }
}

static uint8_t byte_from_mode(climate::ClimateMode mode, uint8_t current) {
  switch (mode) {
    case climate::CLIMATE_MODE_COOL:
      return 1;
    case climate::CLIMATE_MODE_HEAT:
      return 2;
    case climate::CLIMATE_MODE_FAN_ONLY:
      return 3;
    default:
      return current;
  }
}

void EcosplitClimate::setup() {
  auto restore = this->restore_state_();
  if (restore.has_value()) {
    restore->apply(this);
  } else {
    this->mode = climate::CLIMATE_MODE_OFF;
    this->target_temperature = SETPOINT_DEFAULT;
  }
  if (std::isnan(this->target_temperature))
    this->target_temperature = SETPOINT_DEFAULT;
  this->mode_byte_ = byte_from_mode(this->mode, this->mode_byte_);
  this->publish_state();
}

climate::ClimateTraits EcosplitClimate::traits() {
  auto traits = climate::ClimateTraits();
  traits.add_feature_flags(climate::CLIMATE_SUPPORTS_CURRENT_TEMPERATURE);
  traits.add_supported_mode(climate::CLIMATE_MODE_OFF);
  traits.add_supported_mode(climate::CLIMATE_MODE_COOL);
  traits.add_supported_mode(climate::CLIMATE_MODE_HEAT);
  traits.add_supported_mode(climate::CLIMATE_MODE_FAN_ONLY);
  traits.set_visual_min_temperature(SETPOINT_MIN);
  traits.set_visual_max_temperature(SETPOINT_MAX);
  traits.set_visual_target_temperature_step(1.0f);
  traits.set_visual_current_temperature_step(0.1f);
  return traits;
}

void EcosplitClimate::control(const climate::ClimateCall &call) {
  if (!this->parent_->is_active()) {
    ESP_LOGW(TAG, "Pedido ignorado: o controlador da parede está no comando. Mude por ele ou tire-o do cabo");
    this->publish_state();  // devolve ao Home Assistant o estado real
    return;
  }
  if (call.get_mode().has_value()) {
    this->mode = *call.get_mode();
    this->mode_byte_ = byte_from_mode(this->mode, this->mode_byte_);
  }
  if (call.get_target_temperature().has_value()) {
    float target = roundf(*call.get_target_temperature());
    this->target_temperature = std::min(std::max(target, SETPOINT_MIN), SETPOINT_MAX);
  }
  ESP_LOGI(TAG, "Novo pedido: %s, %.0f °C", this->mode == climate::CLIMATE_MODE_OFF ? "desligado" : "ligado",
           this->target_temperature);
  this->publish_state();
}

uint8_t EcosplitClimate::desired_setpoint() const {
  float target = std::isnan(this->target_temperature) ? SETPOINT_DEFAULT : this->target_temperature;
  return static_cast<uint8_t>(std::min(std::max(roundf(target), SETPOINT_MIN), SETPOINT_MAX));
}

void EcosplitClimate::mirror(bool on, uint8_t setpoint, uint8_t mode_byte, float room) {
  if (mode_byte >= 1 && mode_byte <= 3)
    this->mode_byte_ = mode_byte;
  climate::ClimateMode mode = on ? mode_from_byte(this->mode_byte_) : climate::CLIMATE_MODE_OFF;
  float target = setpoint;
  if (mode == this->mode && target == this->target_temperature && room == this->current_temperature)
    return;
  this->mode = mode;
  this->target_temperature = target;
  this->current_temperature = room;
  this->publish_state();
}

void EcosplitClimate::set_room(float room) {
  if (room == this->current_temperature)
    return;
  this->current_temperature = room;
  this->publish_state();
}

void EcosplitClimate::dump_config() { LOG_CLIMATE("", "Carrier Ecosplit", this); }

}  // namespace esphome::ecosplit
