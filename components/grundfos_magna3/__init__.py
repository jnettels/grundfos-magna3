"""Minimal Grundfos MAGNA3 GENI/BLE setpoint component."""
import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import ble_client
from esphome.const import CONF_ID

DEPENDENCIES = ["ble_client"]
AUTO_LOAD = ["number", "sensor", "select", "switch", "text_sensor"]
MULTI_CONF = True
ns = cg.esphome_ns.namespace("grundfos_magna3")
Magna3 = ns.class_("Magna3", cg.PollingComponent, ble_client.BLEClientNode)

PUMP_MODELS = {
    "MAGNA3 25-80": {"address": 0x20, "flow_min": 1.2, "flow_max": 10.5},
    "MAGNA3 25-60": {"address": 0x20, "flow_min": 1.2, "flow_max": 10.5},
    "MAGNA3 25-40": {"address": 0xE7, "flow_min": 0.9, "flow_max": 7.875},
}

def validate_pump_model(value):
    """Validate and extract pump model configuration."""
    if isinstance(value, dict):
        return value
    if isinstance(value, str):
        if value in PUMP_MODELS:
            return PUMP_MODELS[value]
        raise cv.Invalid(f"Unknown pump model: {value}. Must be one of: {', '.join(PUMP_MODELS.keys())}")
    raise cv.Invalid("pump_model must be a string or dict")

CONFIG_SCHEMA = cv.Schema({
    cv.GenerateID(): cv.declare_id(Magna3),
    cv.Optional("request_encryption", default=False): cv.boolean,
    cv.Required("pump_model"): validate_pump_model,
    cv.Optional("pump_address"): cv.hex_int_range(min=0x00, max=0xFF),  # Can override model address
}).extend(
    ble_client.BLE_CLIENT_SCHEMA
).extend(cv.polling_component_schema("30s"))

async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    cg.add(var.set_request_encryption(config["request_encryption"]))
    
    # Get pump model configuration
    model_config = config["pump_model"]
    
    # Use explicit pump_address if provided, otherwise use model's default
    if "pump_address" in config:
        pump_address = config["pump_address"]
    else:
        pump_address = model_config["address"]
    
    cg.add(var.set_pump_address(pump_address))
    cg.add(var.set_flow_range(model_config["flow_min"], model_config["flow_max"]))
    
    await cg.register_component(var, config)
    await ble_client.register_ble_node(var, config)


