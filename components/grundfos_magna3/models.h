#pragma once
#include <cstdint>

namespace esphome::grundfos_magna3 {

// Grundfos MAGNA3 pump model definitions with hardware-specific parameters
struct PumpModel {
  const char* name;
  uint8_t address;           // BLE/GENI pump address
  float constant_flow_min;   // m³/h minimum flow setpoint
  float constant_flow_max;   // m³/h maximum flow setpoint
  float current_per_count;   // A per class 2 motor current count (fallback when class 14 is unavailable)
  float power_per_count;     // W per class 2 power count (fallback when class 14 is unavailable)
};

// Known pump models with their specifications
// Based on empirical testing and datasheet information
inline constexpr PumpModel MODEL_25_80{
    .name = "MAGNA3 25-80",
    .address = 0xE7,
    .constant_flow_min = 1.2f,
    .constant_flow_max = 10.5f,
    .current_per_count = 0.1f,
    .power_per_count = 1.0f,
};

inline constexpr PumpModel MODEL_25_60{
    .name = "MAGNA3 25-60",
    .address = 0x20,
    .constant_flow_min = 1.2f,
    .constant_flow_max = 10.5f,
    .current_per_count = 0.1f,
    .power_per_count = 1.0f,
};

// Scaling from the pump's INFO reply: current range 120 x 0.1 A / 254, power range 3 x 100 W / 254.
inline constexpr PumpModel MODEL_25_40{
    .name = "MAGNA3 25-40",
    .address = 0xE7,
    .constant_flow_min = 0.9f,
    .constant_flow_max = 7.875f,
    .current_per_count = 12.0f / 254.0f,
    .power_per_count = 300.0f / 254.0f,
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
