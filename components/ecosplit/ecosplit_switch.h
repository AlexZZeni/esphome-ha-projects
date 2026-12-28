#pragma once

#include "esphome/components/switch/switch.h"
#include "esphome/core/component.h"
#include "esphome/core/helpers.h"

#include "ecosplit.h"

namespace esphome::ecosplit {

// Chave "Controle pelo ESP32": ligada, a placa assume quando o controlador da parede parar de responder.
class EcosplitControlSwitch : public switch_::Switch, public Component, public Parented<Ecosplit> {
 public:
  void setup() override {
    auto initial = this->get_initial_state_with_restore_mode();
    this->write_state(initial.has_value() && *initial);
  }
  void dump_config() override;

 protected:
  void write_state(bool state) override { this->publish_state(this->parent_->set_control_enabled(state)); }
};

}  // namespace esphome::ecosplit
