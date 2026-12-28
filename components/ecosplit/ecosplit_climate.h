#pragma once

#include "esphome/components/climate/climate.h"
#include "esphome/core/component.h"
#include "esphome/core/helpers.h"

#include "ecosplit.h"

namespace esphome::ecosplit {

// Termostato do aparelho. Enquanto o controlador da parede está no cabo, só mostra o que ele pede. Quando a placa
// responde no lugar dele, os pedidos feitos aqui vão para a líder.
class EcosplitClimate : public climate::Climate, public Component, public Parented<Ecosplit> {
 public:
  void setup() override;
  void dump_config() override;

  // Estado lido do quadro do controlador da parede.
  void mirror(bool on, uint8_t setpoint, uint8_t mode_byte, float room);
  // Temperatura ambiente mandada pela placa.
  void set_room(float room);

  bool desired_on() const { return this->mode != climate::CLIMATE_MODE_OFF; }
  uint8_t desired_setpoint() const;
  uint8_t desired_mode_byte() const { return this->mode_byte_; }

 protected:
  climate::ClimateTraits traits() override;
  void control(const climate::ClimateCall &call) override;

  uint8_t mode_byte_{1};  // modo do quadro, guardado também com o aparelho desligado: 1 frio, 2 aquecer, 3 ventilar
};

}  // namespace esphome::ecosplit
