import esphome.codegen as cg
from esphome.components import text_sensor
import esphome.config_validation as cv
from esphome.const import CONF_MODE, ENTITY_CATEGORY_DIAGNOSTIC

from . import CONF_ECOSPLIT_ID, ECOSPLIT_CHILD_SCHEMA

CONF_ERROR = "error"
CONF_ROOM_TEMPERATURE_SOURCE = "room_temperature_source"
CONF_CONTROL_STATE = "control_state"

CONFIG_SCHEMA = ECOSPLIT_CHILD_SCHEMA.extend(
    {
        cv.Optional(CONF_MODE): text_sensor.text_sensor_schema(),
        cv.Optional(CONF_ERROR): text_sensor.text_sensor_schema(icon="mdi:alert-circle-outline"),
        # De onde vem a temperatura que a placa mandaria à líder: Home Assistant, Placa ou Nenhuma.
        cv.Optional(CONF_ROOM_TEMPERATURE_SOURCE): text_sensor.text_sensor_schema(
            icon="mdi:thermometer-lines", entity_category=ENTITY_CATEGORY_DIAGNOSTIC
        ),
        # Desligado, esperando o controlador da parede parar de responder, ou respondendo no lugar dele.
        cv.Optional(CONF_CONTROL_STATE): text_sensor.text_sensor_schema(icon="mdi:remote"),
    }
)


async def to_code(config):
    hub = await cg.get_variable(config[CONF_ECOSPLIT_ID])
    if CONF_MODE in config:
        sens = await text_sensor.new_text_sensor(config[CONF_MODE])
        cg.add(hub.set_mode_text_sensor(sens))
    if CONF_ERROR in config:
        sens = await text_sensor.new_text_sensor(config[CONF_ERROR])
        cg.add(hub.set_error_text_sensor(sens))
    if CONF_ROOM_TEMPERATURE_SOURCE in config:
        sens = await text_sensor.new_text_sensor(config[CONF_ROOM_TEMPERATURE_SOURCE])
        cg.add(hub.set_temperature_source_text_sensor(sens))
    if CONF_CONTROL_STATE in config:
        sens = await text_sensor.new_text_sensor(config[CONF_CONTROL_STATE])
        cg.add(hub.set_control_state_text_sensor(sens))
