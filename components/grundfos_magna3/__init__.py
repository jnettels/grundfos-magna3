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
    "MAGNA3 25-80": {"address": 0xE7, "flow_min": 1.2, "flow_max": 10.5},
    "MAGNA3 25-60": {"address": 0x20, "flow_min": 1.2, "flow_max": 10.5},
    "MAGNA3 25-40": {"address": 0xE7, "flow_min": 0.9, "flow_max": 7.875},
}

# Global registry to store pump model info and names for each component instance
_PUMP_MODEL_REGISTRY = {}

def validate_pump_model(value):
    """Validate pump model and store both name and config."""
    if isinstance(value, dict):
        # If it's already a dict, we don't know the original name, so try to reverse lookup
        for name, model_dict in PUMP_MODELS.items():
            if model_dict == value:
                # Store both the name and config
                return {"_name": name, **model_dict}
        raise cv.Invalid(f"Unknown pump model configuration: {value}")
    if isinstance(value, str):
        if value in PUMP_MODELS:
            # Store both the name and config
            return {"_name": value, **PUMP_MODELS[value]}
        raise cv.Invalid(f"Unknown pump model: {value}. Must be one of: {', '.join(PUMP_MODELS.keys())}")
    raise cv.Invalid("pump_model must be a string or dict")

CONFIG_SCHEMA = cv.Schema({
    cv.GenerateID(): cv.declare_id(Magna3),
    cv.Optional("request_encryption", default=False): cv.boolean,
    cv.Optional("discovery", default=False): cv.boolean,
    cv.Required("pump_model"): validate_pump_model,
    cv.Optional("pump_address"): cv.hex_int_range(min=0x00, max=0xFF),  # Can override model address
}).extend(
    ble_client.BLE_CLIENT_SCHEMA
).extend(cv.polling_component_schema("30s"))

async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    cg.add(var.set_request_encryption(config["request_encryption"]))
    cg.add(var.set_discovery(config["discovery"]))

    # Get pump model configuration
    model_config = config["pump_model"]
    
    # Extract the pump model name (stored with _name key by validate_pump_model)
    pump_model_name = model_config.get("_name", "MAGNA3 25-80")

    # Use explicit pump_address if provided, otherwise use model's default
    if "pump_address" in config:
        pump_address = config["pump_address"]
    else:
        pump_address = model_config["address"]

    cg.add(var.set_pump_address(pump_address))
    cg.add(var.set_flow_range(model_config["flow_min"], model_config["flow_max"]))
    cg.add(var.set_pump_model_name(pump_model_name))

    await cg.register_component(var, config)
    await ble_client.register_ble_node(var, config)



