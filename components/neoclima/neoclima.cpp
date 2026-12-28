#include "neoclima.h"

#include <cmath>

#include "esphome/core/helpers.h"
#include "esphome/core/log.h"

namespace esphome::neoclima {

static const char *const TAG = "neoclima.climate";

// Quadro de 12 bytes, enviado do bit menos significativo para o mais significativo. Layout conforme o
// IRremoteESP8266 (ir_Neoclima.h), conferido com capturas do controle do ELECTRO EL-18H2A.
static const size_t FRAME_SIZE = 12;

static const uint32_t HEADER_MARK = 6112;
static const uint32_t HEADER_SPACE = 7391;
static const uint32_t BIT_MARK = 537;
static const uint32_t ONE_SPACE = 1651;
static const uint32_t ZERO_SPACE = 571;
static const uint32_t GAP = 100000;

// Bytes fixos em todas as capturas. A biblioteca usa zero nos bytes 3 e 8, mas o controle do EL-18H2A envia estes.
static const uint8_t BYTE3 = 0x20;
static const uint8_t BYTE8 = 0x80;
static const uint8_t BYTE10 = 0xA5;

// Byte 5, bits 0-4: botão apertado.
static const uint8_t BUTTON_POWER = 0x00;
static const uint8_t BUTTON_MODE = 0x01;
static const uint8_t BUTTON_TEMP_UP = 0x02;
static const uint8_t BUTTON_TEMP_DOWN = 0x03;
static const uint8_t BUTTON_SWING = 0x04;
static const uint8_t BUTTON_FAN = 0x05;

// Byte 7: bit 1 ligado, bits 2-3 aleta vertical, bits 5-6 ventilação.
static const uint8_t POWER_BIT = 0x02;
static const uint8_t SWING_ON = 0b01;
static const uint8_t SWING_OFF = 0b10;
static const uint8_t FAN_AUTO = 0;
static const uint8_t FAN_HIGH = 1;
static const uint8_t FAN_MEDIUM = 2;
static const uint8_t FAN_LOW = 3;

// Byte 9: bits 0-4 temperatura menos 16 °C, bits 5-7 modo.
static const uint8_t MODE_AUTO = 0;
static const uint8_t MODE_COOL = 1;
static const uint8_t MODE_DRY = 2;
static const uint8_t MODE_FAN = 3;
static const uint8_t MODE_HEAT = 4;

static uint8_t sum(const uint8_t *d) {
  uint8_t s = 0;
  for (size_t i = 0; i < FRAME_SIZE - 1; i++)
    s += d[i];
  return s;
}

void NeoclimaClimate::transmit_state() {
  const bool on = this->mode != climate::CLIMATE_MODE_OFF;
  const auto fan_mode = this->fan_mode.value_or(climate::CLIMATE_FAN_AUTO);
  const auto swing = this->swing_mode;
  const float temperature = clamp(this->target_temperature, NEOCLIMA_TEMP_MIN, NEOCLIMA_TEMP_MAX);

  // O aparelho aplica o estado inteiro do quadro. O botão só diz o que foi apertado, e segue o que mudou.
  uint8_t button = BUTTON_POWER;
  if (on && this->last_on_) {
    if (this->mode != this->last_mode_) {
      button = BUTTON_MODE;
    } else if (temperature != this->last_temperature_) {
      button = temperature > this->last_temperature_ ? BUTTON_TEMP_UP : BUTTON_TEMP_DOWN;
    } else if (fan_mode != this->last_fan_) {
      button = BUTTON_FAN;
    } else if (swing != this->last_swing_) {
      button = BUTTON_SWING;
    }
  }

  // Com o ar desligado, o quadro mantém o último modo, como faz o controle.
  const auto mode = on ? this->mode : this->last_mode_;
  uint8_t neo_mode;
  switch (mode) {
    case climate::CLIMATE_MODE_HEAT:
      neo_mode = MODE_HEAT;
      break;
    case climate::CLIMATE_MODE_DRY:
      neo_mode = MODE_DRY;
      break;
    case climate::CLIMATE_MODE_FAN_ONLY:
      neo_mode = MODE_FAN;
      break;
    case climate::CLIMATE_MODE_HEAT_COOL:
      neo_mode = MODE_AUTO;
      break;
    default:
      neo_mode = MODE_COOL;
      break;
  }

  uint8_t fan;
  switch (fan_mode) {
    case climate::CLIMATE_FAN_LOW:
      fan = FAN_LOW;
      break;
    case climate::CLIMATE_FAN_MEDIUM:
      fan = FAN_MEDIUM;
      break;
    case climate::CLIMATE_FAN_HIGH:
      fan = FAN_HIGH;
      break;
    default:
      fan = FAN_AUTO;
      break;
  }
  // No modo desumidificar, o controle sempre envia ventilação baixa.
  if (neo_mode == MODE_DRY)
    fan = FAN_LOW;

  uint8_t d[FRAME_SIZE] = {};
  d[3] = BYTE3;
  d[5] = button;
  d[7] = (on ? POWER_BIT : 0) | ((swing == climate::CLIMATE_SWING_VERTICAL ? SWING_ON : SWING_OFF) << 2) | (fan << 5);
  d[8] = BYTE8;
  d[9] = (static_cast<uint8_t>(roundf(temperature)) - static_cast<uint8_t>(NEOCLIMA_TEMP_MIN)) | (neo_mode << 5);
  d[10] = BYTE10;
  d[11] = sum(d);
  char hex[format_hex_pretty_size(FRAME_SIZE)];
  ESP_LOGD(TAG, "Enviando: %s", format_hex_pretty_to(hex, d, FRAME_SIZE, '.'));

  auto transmit = this->transmitter_->transmit();
  auto *data = transmit.get_data();
  data->set_carrier_frequency(38000);
  data->reserve(2 + FRAME_SIZE * 16 + 4);
  data->item(HEADER_MARK, HEADER_SPACE);
  for (uint8_t byte : d) {
    for (uint8_t bit = 0; bit < 8; bit++)
      data->item(BIT_MARK, (byte >> bit) & 1 ? ONE_SPACE : ZERO_SPACE);
  }
  data->item(BIT_MARK, HEADER_SPACE);
  data->item(BIT_MARK, GAP);
  transmit.perform();

  this->last_on_ = on;
  if (on)
    this->last_mode_ = this->mode;
  this->last_temperature_ = temperature;
  this->last_fan_ = fan_mode;
  this->last_swing_ = swing;
}

bool NeoclimaClimate::on_receive(remote_base::RemoteReceiveData data) {
  if (!data.expect_item(HEADER_MARK, HEADER_SPACE))
    return false;
  uint8_t d[FRAME_SIZE] = {};
  for (uint8_t &byte : d) {
    for (uint8_t bit = 0; bit < 8; bit++) {
      if (data.expect_item(BIT_MARK, ONE_SPACE)) {
        byte |= 1 << bit;
      } else if (!data.expect_item(BIT_MARK, ZERO_SPACE)) {
        return false;
      }
    }
  }
  if (!data.expect_mark(BIT_MARK) || d[10] != BYTE10 || d[11] != sum(d))
    return false;
  char hex[format_hex_pretty_size(FRAME_SIZE)];
  ESP_LOGD(TAG, "Recebido: %s", format_hex_pretty_to(hex, d, FRAME_SIZE, '.'));

  climate::ClimateMode mode;
  switch (d[9] >> 5) {
    case MODE_HEAT:
      mode = climate::CLIMATE_MODE_HEAT;
      break;
    case MODE_COOL:
      mode = climate::CLIMATE_MODE_COOL;
      break;
    case MODE_DRY:
      mode = climate::CLIMATE_MODE_DRY;
      break;
    case MODE_FAN:
      mode = climate::CLIMATE_MODE_FAN_ONLY;
      break;
    case MODE_AUTO:
      mode = climate::CLIMATE_MODE_HEAT_COOL;
      break;
    default:
      ESP_LOGW(TAG, "Modo desconhecido: %u", d[9] >> 5);
      return false;
  }
  this->last_mode_ = mode;
  this->last_on_ = d[7] & POWER_BIT;
  this->mode = this->last_on_ ? mode : climate::CLIMATE_MODE_OFF;

  this->target_temperature = this->last_temperature_ = NEOCLIMA_TEMP_MIN + (d[9] & 0x1F);

  switch ((d[7] >> 5) & 0x03) {
    case FAN_LOW:
      this->fan_mode = climate::CLIMATE_FAN_LOW;
      break;
    case FAN_MEDIUM:
      this->fan_mode = climate::CLIMATE_FAN_MEDIUM;
      break;
    case FAN_HIGH:
      this->fan_mode = climate::CLIMATE_FAN_HIGH;
      break;
    default:
      this->fan_mode = climate::CLIMATE_FAN_AUTO;
      break;
  }
  this->last_fan_ = *this->fan_mode;

  this->swing_mode = ((d[7] >> 2) & 0x03) == SWING_ON ? climate::CLIMATE_SWING_VERTICAL : climate::CLIMATE_SWING_OFF;
  this->last_swing_ = this->swing_mode;

  this->publish_state();
  return true;
}

}  // namespace esphome::neoclima
