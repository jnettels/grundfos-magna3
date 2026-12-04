"""Telemetry sensors: class 0x02 bulk read, class 0x0E/0x0F high precision groups."""
import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import sensor
from esphome.const import ENTITY_CATEGORY_DIAGNOSTIC
from . import Magna3

# key, unit, accuracy, device class, state class
# The order must match protocol::slot in telemetry.h.
SENSORS = (
    ("operating_hours", "h", 2, "duration", "total_increasing"),
    ("motor_current", "A", 3, "current", "measurement"),
    ("power", "W", 0, "power", "measurement"),
    ("motor_speed", "rpm", 0, None, "measurement"),
    ("head_raw", None, 0, None, "measurement"),
    ("flow_raw", None, 0, None, "measurement"),
    ("liquid_temperature", "°C", 0, "temperature", "measurement"),
    ("control_source_raw", None, 0, None, None),
    ("energy_consumption", "kWh", 0, "energy", "total_increasing"),
    ("head", "m", 2, "distance", "measurement"),
    ("number_of_starts", None, 0, None, "total_increasing"),
    ("control_mode_raw", None, 0, None, None),
    ("volume_flow", "m³/h", 2, "volume_flow_rate", "measurement"),
    ("alarm_code", None, 0, None, None),
    ("warning_code", None, 0, None, None),
    ("alarm_log_1", None, 0, None, None),
    ("alarm_log_2", None, 0, None, None),
    ("alarm_log_3", None, 0, None, None),
    ("alarm_log_4", None, 0, None, None),
    ("alarm_log_5", None, 0, None, None),
    ("warning_log_1", None, 0, None, None),
    ("warning_log_2", None, 0, None, None),
    ("warning_log_3", None, 0, None, None),
    ("warning_log_4", None, 0, None, None),
    ("warning_log_5", None, 0, None, None),
    ("controller_gain", None, 2, None, None),
    ("controller_integral_time", "s", 1, None, None),
)

# Raw values, alarm history and controller settings are diagnostic by default; YAML can override this.
DIAGNOSTIC = {"head_raw", "flow_raw", "control_source_raw", "control_mode_raw", "alarm_code", "warning_code",
              *(f"alarm_log_{i}" for i in range(1, 6)), *(f"warning_log_{i}" for i in range(1, 6)),
              "controller_gain", "controller_integral_time"}

def schema(key, unit, accuracy, device_class, state_class):
    options = {"accuracy_decimals": accuracy}
    if key in DIAGNOSTIC:
        options["entity_category"] = ENTITY_CATEGORY_DIAGNOSTIC
    if unit is not None:
        options["unit_of_measurement"] = unit
    if device_class is not None:
        options["device_class"] = device_class
    if state_class is not None:
        options["state_class"] = state_class
    return sensor.sensor_schema(**options)

CONFIG_SCHEMA = cv.Schema({
    cv.Required("grundfos_magna3_id"): cv.use_id(Magna3),
    **{cv.Optional(key): schema(key, unit, accuracy, device_class, state_class)
       for key, unit, accuracy, device_class, state_class in SENSORS},
})

async def to_code(config):
    parent = await cg.get_variable(config["grundfos_magna3_id"])
    for index, (key, *_) in enumerate(SENSORS):
        if key in config:
            sens = await sensor.new_sensor(config[key])
            cg.add(parent.set_telemetry_sensor(index, sens))
