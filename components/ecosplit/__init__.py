import esphome.codegen as cg
from esphome.components import sensor, uart
import esphome.config_validation as cv
from esphome.const import CONF_ID

DEPENDENCIES = ["uart"]
AUTO_LOAD = ["sensor", "binary_sensor", "text_sensor", "climate", "switch"]
MULTI_CONF = True

CONF_ECOSPLIT_ID = "ecosplit_id"
CONF_DC_BUS_STEP = "dc_bus_step"
CONF_TRANSMIT = "transmit"
CONF_ROOM_TEMPERATURE_SENSOR = "room_temperature_sensor"
CONF_FALLBACK_TEMPERATURE_SENSOR = "fallback_temperature_sensor"

ecosplit_ns = cg.esphome_ns.namespace("ecosplit")
Ecosplit = ecosplit_ns.class_("Ecosplit", cg.Component, uart.UARTDevice)

# Mesmos valores do enum Source e do enum Decode em ecosplit.h.
SOURCE_CONTROLLER = 0
SOURCE_UNIT = 1
DECODE_RAW = 0
DECODE_TEMPERATURE = 1
DECODE_QUARTER = 2
DECODE_DC_BUS = 3
DECODE_TENTHS_16 = 4
DECODE_LOW_7 = 5
DECODE_TIMES_4 = 6

CONFIG_SCHEMA = (
    cv.Schema(
        {
            cv.GenerateID(): cv.declare_id(Ecosplit),
            # Volts por passo do byte 20. Muda de um aparelho para o outro (docs/carrier-ecosplit/protocolo.md).
            cv.Optional(CONF_DC_BUS_STEP, default=4): cv.int_range(min=1, max=10),
            # Permite responder no lugar do controlador da parede. Precisa do tx_pin no UART, do climate e da chave
            # de controle (switch). Sem isto, a placa nunca transmite.
            cv.Optional(CONF_TRANSMIT, default=False): cv.boolean,
            # Temperatura ambiente que a placa mandaria à líder no lugar do controlador: a primeira, normalmente um
            # sensor do Home Assistant, e a segunda quando a primeira não tem valor ou a API está desconectada.
            cv.Optional(CONF_ROOM_TEMPERATURE_SENSOR): cv.use_id(sensor.Sensor),
            cv.Optional(CONF_FALLBACK_TEMPERATURE_SENSOR): cv.use_id(sensor.Sensor),
        }
    )
    .extend(cv.COMPONENT_SCHEMA)
    .extend(uart.UART_DEVICE_SCHEMA)
)


# 9600 baud, 8 bits, sem paridade. A líder manda 2 bits de parada, e ler com 1 também funciona. O TX só é exigido
# com transmit: true.
def _final_validate(config):
    return uart.final_validate_device_schema(
        "ecosplit",
        baud_rate=9600,
        require_rx=True,
        require_tx=config[CONF_TRANSMIT],
        data_bits=8,
        parity="NONE",
    )(config)


FINAL_VALIDATE_SCHEMA = _final_validate

ECOSPLIT_CHILD_SCHEMA = cv.Schema({cv.GenerateID(CONF_ECOSPLIT_ID): cv.use_id(Ecosplit)})


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    await uart.register_uart_device(var, config)
    cg.add(var.set_dc_bus_step(config[CONF_DC_BUS_STEP]))
    cg.add(var.set_transmit(config[CONF_TRANSMIT]))
    if CONF_ROOM_TEMPERATURE_SENSOR in config:
        sens = await cg.get_variable(config[CONF_ROOM_TEMPERATURE_SENSOR])
        cg.add(var.set_room_temperature_sensor(sens))
    if CONF_FALLBACK_TEMPERATURE_SENSOR in config:
        sens = await cg.get_variable(config[CONF_FALLBACK_TEMPERATURE_SENSOR])
        cg.add(var.set_fallback_temperature_sensor(sens))
