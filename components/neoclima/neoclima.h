#pragma once

#include "esphome/components/climate_ir/climate_ir.h"

namespace esphome::neoclima {

const float NEOCLIMA_TEMP_MIN = 16.0f;
const float NEOCLIMA_TEMP_MAX = 32.0f;

// Ar-condicionado com controle remoto Neoclima de 12 bytes, como o do ELECTRO EL-18H2A.
class NeoclimaClimate final : public climate_ir::ClimateIR {
 public:
  NeoclimaClimate()
      : climate_ir::ClimateIR(NEOCLIMA_TEMP_MIN, NEOCLIMA_TEMP_MAX, 1.0f, true, true,
                              {climate::CLIMATE_FAN_AUTO, climate::CLIMATE_FAN_LOW, climate::CLIMATE_FAN_MEDIUM,
                               climate::CLIMATE_FAN_HIGH},
                              {climate::CLIMATE_SWING_OFF, climate::CLIMATE_SWING_VERTICAL}) {}

 protected:
  void transmit_state() override;
  bool on_receive(remote_base::RemoteReceiveData data) override;

  // Último estado enviado ou recebido. O quadro leva o código do botão apertado, escolhido pelo que mudou.
  bool last_on_{false};
  climate::ClimateMode last_mode_{climate::CLIMATE_MODE_OFF};
  float last_temperature_{0};
  climate::ClimateFanMode last_fan_{climate::CLIMATE_FAN_AUTO};
  climate::ClimateSwingMode last_swing_{climate::CLIMATE_SWING_OFF};
};

}  // namespace esphome::neoclima
