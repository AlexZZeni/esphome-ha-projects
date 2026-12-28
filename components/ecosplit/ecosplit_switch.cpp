#include "ecosplit_switch.h"

#include "esphome/core/log.h"

namespace esphome::ecosplit {

static const char *const TAG = "ecosplit.switch";

void EcosplitControlSwitch::dump_config() { LOG_SWITCH("", "Controle do Carrier Ecosplit", this); }

}  // namespace esphome::ecosplit
