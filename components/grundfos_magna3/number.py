import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import number
from esphome.const import CONF_ID, CONF_UNIT_OF_MEASUREMENT
from . import ns, Magna3

SetpointNumber = ns.class_("SetpointNumber", number.Number)
MODES = {
    "constant_pressure": (0x00, "m", 1.02, 7.45, 0.01),
    "proportional_pressure": (0x01, "m", 1.94, 7.45, 0.01),
    "constant_curve": (0x02, "%", 35, 100, 1),
    "constant_temperature": (0x06, "°C", -10, 130, 1),
    "constant_flow": (0x08, "m³/h", None, None, 0.1),  # min/max set dynamically
    "differential_temperature": (0x0C, "°C", 0, 140, 1),
}

def validate_unit(config):
    unit = MODES[config["control_mode"]][1]
    if CONF_UNIT_OF_MEASUREMENT in config and config[CONF_UNIT_OF_MEASUREMENT] != unit:
        raise cv.Invalid(f"This setpoint requires unit {unit}")
    config[CONF_UNIT_OF_MEASUREMENT] = unit
    return config

CONFIG_SCHEMA = cv.All(number.number_schema(SetpointNumber, icon="mdi:tune").extend({
    cv.Required("grundfos_magna3_id"): cv.use_id(Magna3),
    cv.Required("control_mode"): cv.one_of(*MODES, lower=True),
}), validate_unit)

async def to_code(config):
    control_mode = config["control_mode"]
    raw, unit, minimum, maximum, step = MODES[control_mode]
    
    var = cg.new_Pvariable(config[CONF_ID])
    parent = await cg.get_variable(config["grundfos_magna3_id"])
    
    # For constant_flow mode, get the range from parent's pump model
    if control_mode == "constant_flow":
        try:
            # Try to get the parent component's configuration
            # from the core's configuration dictionary
            from esphome.core import CORE
            
            parent_id = config["grundfos_magna3_id"]
            if hasattr(parent_id, 'id'):
                parent_id_str = parent_id.id
                
                # Try to find the component config in CORE.config
                if hasattr(CORE, 'config') and CORE.config:
                    # Look through the config for the grundfos_magna3 section
                    for section_name, section_config in CORE.config.items():
                        if section_name == 'grundfos_magna3':
                            if isinstance(section_config, list):
                                # Multiple instances
                                for comp_config in section_config:
                                    if comp_config.get(CONF_ID) and hasattr(comp_config.get(CONF_ID), 'id'):
                                        if comp_config[CONF_ID].id == parent_id_str:
                                            model_info = comp_config.get('pump_model', {})
                                            minimum = model_info.get('flow_min', 0.9)
                                            maximum = model_info.get('flow_max', 10.5)
                                            break
                            else:
                                # Single instance
                                if section_config.get(CONF_ID) and hasattr(section_config.get(CONF_ID), 'id'):
                                    if section_config[CONF_ID].id == parent_id_str:
                                        model_info = section_config.get('pump_model', {})
                                        minimum = model_info.get('flow_min', 0.9)
                                        maximum = model_info.get('flow_max', 10.5)
        except (AttributeError, KeyError, ImportError, TypeError):
            # If anything fails, use the fallback range
            minimum = 0.9
            maximum = 10.5
        
        # Ensure we have valid values
        if minimum is None:
            minimum = 0.9
        if maximum is None:
            maximum = 10.5
    
    await number.register_number(var, config, min_value=minimum, max_value=maximum, step=step)
    cg.add(var.set_parent(parent))
    cg.add(var.set_control_mode(raw))
    cg.add(parent.set_number(raw, var))










