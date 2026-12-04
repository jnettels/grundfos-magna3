import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import text_sensor
from esphome.const import CONF_TYPE
from . import Magna3

CONF_OPERATING_MODE = "operating_mode"
CONF_CONTROLLED_BY = "controlled_by"
CONF_PUMP_CLOCK = "pump_clock"
SETTERS = {
    CONF_OPERATING_MODE: "set_operating_mode_text",
    CONF_CONTROLLED_BY: "set_controlled_by_text",
    CONF_PUMP_CLOCK: "set_pump_clock_text",
}

CONFIG_SCHEMA = text_sensor.text_sensor_schema().extend({
    cv.Required("grundfos_magna3_id"): cv.use_id(Magna3),
    cv.Optional(CONF_TYPE, default=CONF_OPERATING_MODE): cv.one_of(*SETTERS, lower=True),
})

async def to_code(config):
    var = await text_sensor.new_text_sensor(config)
    parent = await cg.get_variable(config["grundfos_magna3_id"])
    cg.add(getattr(parent, SETTERS[config[CONF_TYPE]])(var))
