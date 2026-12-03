import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import select
from esphome.const import CONF_ID, CONF_TYPE
from . import ns, Magna3

CONF_CONTROL_MODE = "control_mode"
CONF_OPERATING_MODE = "operating_mode"
ControlModeSelect = ns.class_("ControlModeSelect", select.Select)
OperatingModeSelect = ns.class_("OperatingModeSelect", select.Select)
CONTROL_OPTIONS = ["Constant Pressure", "Proportional Pressure", "Constant Curve", "AUTOADAPT",
                   "Constant Temperature", "Constant Flow", "FLOWADAPT", "Differential Temperature"]
# Stop is controlled by the Pump Running switch.
OPERATING_OPTIONS = ["Min", "Normal", "Max"]

def _schema(cls):
    return select.select_schema(cls).extend({cv.Required("grundfos_magna3_id"): cv.use_id(Magna3)})

CONFIG_SCHEMA = cv.typed_schema({
    CONF_CONTROL_MODE: _schema(ControlModeSelect),
    CONF_OPERATING_MODE: _schema(OperatingModeSelect),
}, default_type=CONF_CONTROL_MODE)

async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    is_operating = config[CONF_TYPE] == CONF_OPERATING_MODE
    await select.register_select(var, config, options=OPERATING_OPTIONS if is_operating else CONTROL_OPTIONS)
    parent = await cg.get_variable(config["grundfos_magna3_id"])
    cg.add(var.set_parent(parent))
    cg.add(parent.set_operating_mode_select(var) if is_operating else parent.set_mode_select(var))
