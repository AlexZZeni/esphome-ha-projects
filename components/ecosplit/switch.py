import esphome.codegen as cg
from esphome.components import switch

from . import CONF_ECOSPLIT_ID, ECOSPLIT_CHILD_SCHEMA, ecosplit_ns

EcosplitControlSwitch = ecosplit_ns.class_("EcosplitControlSwitch", switch.Switch, cg.Component)

# Volta como estava depois de reiniciar, para a placa reassumir sem o controlador da parede no cabo.
CONFIG_SCHEMA = switch.switch_schema(
    EcosplitControlSwitch, default_restore_mode="RESTORE_DEFAULT_OFF", icon="mdi:remote"
).extend(ECOSPLIT_CHILD_SCHEMA)


async def to_code(config):
    hub = await cg.get_variable(config[CONF_ECOSPLIT_ID])
    var = await switch.new_switch(config)
    await cg.register_component(var, config)
    cg.add(var.set_parent(hub))
    cg.add(hub.set_control_switch(var))
