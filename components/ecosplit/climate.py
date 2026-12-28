import esphome.codegen as cg
from esphome.components import climate

from . import CONF_ECOSPLIT_ID, ECOSPLIT_CHILD_SCHEMA, ecosplit_ns

EcosplitClimate = ecosplit_ns.class_("EcosplitClimate", climate.Climate, cg.Component)

CONFIG_SCHEMA = climate.climate_schema(EcosplitClimate).extend(ECOSPLIT_CHILD_SCHEMA)


async def to_code(config):
    hub = await cg.get_variable(config[CONF_ECOSPLIT_ID])
    var = await climate.new_climate(config)
    await cg.register_component(var, config)
    cg.add(var.set_parent(hub))
    cg.add(hub.set_climate(var))
