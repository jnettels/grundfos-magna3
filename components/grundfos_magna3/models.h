#pragma once
#include <cstdint>

namespace esphome::grundfos_magna3 {

// Grundfos MAGNA3 pump model definitions with hardware-specific parameters
struct PumpModel {
  const char* name;
  uint8_t address;           // BLE/GENI pump address
  float constant_flow_min;   // m³/h minimum flow setpoint
  float constant_flow_max;   // m³/h maximum flow setpoint
};

// Known pump models with their specifications
// Based on empirical testing and datasheet information
inline constexpr PumpModel MODEL_25_80{
    .name = "MAGNA3 25-80",
    .address = 0xE7,
    .constant_flow_min = 1.2f,
    .constant_flow_max = 10.5f,
};

inline constexpr PumpModel MODEL_25_60{
    .name = "MAGNA3 25-60",
    .address = 0x20,
    .constant_flow_min = 1.2f,
    .constant_flow_max = 10.5f,
};

inline constexpr PumpModel MODEL_25_40{
    .name = "MAGNA3 25-40",
    .address = 0xE7,
    .constant_flow_min = 0.9f,
    .constant_flow_max = 7.875f,
};

// Get model by name
inline const PumpModel* get_model(const char* model_name) {
  if (model_name == nullptr) return &MODEL_25_80;  // Default

  // Search for "25-X" pattern anywhere in the string
  for (int i = 0; model_name[i] != '\0'; i++) {
    if (model_name[i] == '2' && model_name[i+1] == '5' && model_name[i+2] == '-') {
      if (model_name[i+3] == '8') return &MODEL_25_80;
      if (model_name[i+3] == '6') return &MODEL_25_60;
      if (model_name[i+3] == '4') return &MODEL_25_40;
      break;
    }
  }

  return &MODEL_25_80;  // Default fallback
}

}  // namespace esphome::grundfos_magna3
