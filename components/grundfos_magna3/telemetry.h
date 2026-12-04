#pragma once
#include "protocol.h"
#include <cstring>

namespace esphome::grundfos_magna3::protocol {
// Sensor slots shared by all telemetry groups. sensor.py must list the sensors in exactly this order.
namespace slot {
enum : size_t {
  OPERATING_HOURS, MOTOR_CURRENT, POWER, MOTOR_SPEED, HEAD_RAW, FLOW_RAW, LIQUID_TEMPERATURE,
  CONTROL_SOURCE_RAW, ENERGY_CONSUMPTION, HEAD, NUMBER_OF_STARTS, CONTROL_MODE_RAW, VOLUME_FLOW,
  ALARM_CODE, WARNING_CODE,
  ALARM_LOG_1, ALARM_LOG_2, ALARM_LOG_3, ALARM_LOG_4, ALARM_LOG_5,
  WARNING_LOG_1, WARNING_LOG_2, WARNING_LOG_3, WARNING_LOG_4, WARNING_LOG_5,
  CONTROLLER_GAIN, CONTROLLER_INTEGRAL_TIME,
  COUNT
};
}  // namespace slot
// Slots that the extended (higher precision) group replaces once it answers.
inline constexpr std::array<size_t, 6> EXTENDED_OVERRIDES{
    slot::OPERATING_HOURS, slot::MOTOR_CURRENT, slot::POWER, slot::MOTOR_SPEED, slot::HEAD, slot::VOLUME_FLOW};
inline bool extended_overrides(size_t index) {
  for (auto value : EXTENDED_OVERRIDES) if (value == index) return true;
  return false;
}
// Class 2 (8 bit measured data). The first sixteen IDs keep their original order; the alarm and warning
// codes (158, 156) and the alarm/warning logs (163..167, 173..177) are appended.
inline constexpr std::array<uint8_t, 28> TELEMETRY_IDS{
    0x18, 0x19, 0x1E, 0x22, 0x23, 0x24, 0x25, 0x27, 0x3A, 0x5A, 0x98, 0x99, 0x0B, 0x0C, 0x70, 0x55,
    158, 156, 163, 164, 165, 166, 167, 173, 174, 175, 176, 177};
// Class 14 (32 bit measured data): pump clock (Unix time), operating time (s), power (W), motor current (mA),
// speed (rpm, float), head (m, float), flow (m3/h, float).
inline constexpr std::array<uint8_t, 7> EXTENDED_MEASURED_IDS{30, 40, 37, 89, 190, 192, 193};
// Class 15 (32 bit configuration parameters): controller gain Kp and integral time Ti, both in 0.01 units.
inline constexpr std::array<uint8_t, 2> EXTENDED_CONFIG_IDS{94, 95};
// GET request for single-byte IDs of one data class (at most 63 IDs per APDU).
template<size_t N>
inline std::array<uint8_t, N + 8> register_get(uint8_t data_class, const std::array<uint8_t, N> &ids,
                                               uint8_t pump_address = 0x20) {
  static_assert(N <= 63, "one APDU carries at most 63 data bytes");
  std::array<uint8_t, N + 8> frame{};
  frame[0] = 0x27;
  frame[1] = N + 4;
  frame[2] = pump_address;
  frame[3] = 0xF8;
  frame[4] = data_class;
  frame[5] = N;
  for (size_t i = 0; i < N; i++) frame[6 + i] = ids[i];
  checksum(frame);
  return frame;
}
inline std::array<uint8_t, TELEMETRY_IDS.size() + 8> telemetry_get(uint8_t pump_address = 0x20) {
  return register_get(0x02, TELEMETRY_IDS, pump_address);
}
// Returns the data bytes of a complete, CRC-valid reply with a positive ack, or nullptr.
inline const uint8_t *register_payload(const uint8_t *f, size_t n, uint8_t data_class, size_t payload_size,
                                       uint8_t pump_address = 0x20) {
  if (n != payload_size + 8 || f[0] != 0x24 || f[1] != payload_size + 4 || f[2] != 0xF8 || f[3] != pump_address ||
      f[4] != data_class || f[5] != payload_size) return nullptr;
  if (crc(f + 1, n - 3) != ((uint16_t(f[n - 2]) << 8) | f[n - 1])) return nullptr;
  return f + 6;
}
// Empirical conversion derived from measurements on MAGNA3 25-80 180.
// Not confirmed as the protocol-defined scaling for all MAGNA3 models.
inline float head_meters(uint8_t raw) {
  const float head = 0.07767643f * raw - 0.02687265f;
  return head < 0.0f ? 0.0f : (head > 10.0f ? 10.0f : head);
}
// Flow conversion: scales raw byte value to m³/h based on pump model.
// Different pump models have different flow ranges:
// - MAGNA3 25-80: 1.2-10.5 m³/h (derived from measurements)
// - MAGNA3 25-60: 1.2-10.5 m³/h (currently unknown!)
// - MAGNA3 25-40: 0.9-7.875 m³/h (derived from measurements, results in 75% of 25-80 range)
// Linear mapping: flow = min + (raw / 255.0) * (max - min)
// The 8 bit flow is coarse (about 0.4 m³/h per count on a 25-40); it is only a fallback for the class 14 value.
inline float flow_m3_per_h(uint8_t raw, float flow_min = 1.2f, float flow_max = 10.5f) {
  return flow_min + (raw / 255.0f) * (flow_max - flow_min);
}
using SensorValues = std::array<float, slot::COUNT>;
inline SensorValues empty_values() {
  SensorValues values;
  values.fill(NAN);
  return values;
}
struct Telemetry { SensorValues values; uint8_t operating_mode_raw; };
// Class 2 ID 90 (contr_source): bit 5 was set whenever Grundfos GO/BLE had taken control (raw 52 and 60) and clear
// for local control (raw 31). Two observations only; the other bits are not interpreted.
inline const char *control_source_name(uint8_t raw) {
  if (raw == 0xFF) return "Unknown";
  return (raw & 0x20) ? "Grundfos GO" : "Pump";
}
inline float code_or_nan(uint8_t raw) { return raw == 0xFF ? NAN : float(raw); }
// current_scale/power_scale convert the 8 bit class 2 counts; they differ per pump model (INFO scaling).
inline bool read_telemetry(const uint8_t *f, size_t n, Telemetry &result, uint8_t pump_address = 0x20,
                          float flow_min = 1.2f, float flow_max = 10.5f,
                          float current_scale = 0.1f, float power_scale = 1.0f) {
  // One complete APDU: 6 header + the requested values + 2 CRC bytes.
  // Reject trailing data as well as truncated frames; reassembly splits frames upstream.
  const auto *d = register_payload(f, n, 0x02, TELEMETRY_IDS.size(), pump_address);
  if (!d) return false;
  const float temperature = d[8] < 128 ? float(d[8]) : float(int(d[8]) - 256);
  auto values = empty_values();
  values[slot::OPERATING_HOURS] = float((uint16_t(d[0]) << 8) | d[1]) * 2.0f;
  values[slot::MOTOR_CURRENT] = d[2] * current_scale;
  values[slot::POWER] = d[3] * power_scale;
  values[slot::MOTOR_SPEED] = float((uint16_t(d[4]) << 8) | d[5]);
  values[slot::HEAD_RAW] = d[6];
  values[slot::FLOW_RAW] = d[7];
  values[slot::LIQUID_TEMPERATURE] = temperature;
  values[slot::CONTROL_SOURCE_RAW] = d[9];
  values[slot::ENERGY_CONSUMPTION] = float((uint16_t(d[10]) << 8) | d[11]) * 2.0f;
  values[slot::HEAD] = head_meters(d[6]);
  values[slot::NUMBER_OF_STARTS] = float((uint16_t(d[12]) << 8) | d[13]);
  values[slot::CONTROL_MODE_RAW] = d[14];
  values[slot::VOLUME_FLOW] = flow_m3_per_h(d[7], flow_min, flow_max);
  values[slot::ALARM_CODE] = code_or_nan(d[16]);
  values[slot::WARNING_CODE] = code_or_nan(d[17]);
  for (size_t i = 0; i < 5; i++) {
    values[slot::ALARM_LOG_1 + i] = code_or_nan(d[18 + i]);
    values[slot::WARNING_LOG_1 + i] = code_or_nan(d[23 + i]);
  }
  result.values = values;
  result.operating_mode_raw = d[15];
  return true;
}
inline uint32_t be32(const uint8_t *p) {
  return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | p[3];
}
inline float be_float(const uint8_t *p) {
  const uint32_t bits = be32(p);
  float value;
  static_assert(sizeof(value) == sizeof(bits), "float must be 32 bit");
  std::memcpy(&value, &bits, sizeof(value));
  return value;
}
// 0x7FFFFFFF and 0xFFFFFFFF mean "not available" (both are also NaN as float).
inline bool available32(const uint8_t *p) { return be32(p) != 0x7FFFFFFFu && be32(p) != 0xFFFFFFFFu; }
inline float float_or_nan(const uint8_t *p) {
  const float value = be_float(p);
  return std::isfinite(value) && value >= 0.0f ? value : NAN;
}
struct ExtendedMeasured {
  SensorValues values;
  uint32_t clock_epoch;
  bool clock_valid;
};
inline bool read_extended_measured(const uint8_t *f, size_t n, ExtendedMeasured &result, uint8_t pump_address = 0x20) {
  const auto *d = register_payload(f, n, 0x0E, EXTENDED_MEASURED_IDS.size() * 4, pump_address);
  if (!d) return false;
  auto values = empty_values();
  if (available32(d + 4)) values[slot::OPERATING_HOURS] = be32(d + 4) / 3600.0f;
  if (available32(d + 8)) values[slot::POWER] = float(be32(d + 8));
  if (available32(d + 12)) values[slot::MOTOR_CURRENT] = be32(d + 12) / 1000.0f;
  values[slot::MOTOR_SPEED] = float_or_nan(d + 16);
  values[slot::HEAD] = float_or_nan(d + 20);
  values[slot::VOLUME_FLOW] = float_or_nan(d + 24);
  result.values = values;
  result.clock_valid = available32(d) && be32(d) != 0;
  result.clock_epoch = result.clock_valid ? be32(d) : 0;
  return true;
}
inline bool read_extended_config(const uint8_t *f, size_t n, SensorValues &values, uint8_t pump_address = 0x20) {
  const auto *d = register_payload(f, n, 0x0F, EXTENDED_CONFIG_IDS.size() * 4, pump_address);
  if (!d) return false;
  auto parsed = empty_values();
  if (available32(d)) parsed[slot::CONTROLLER_GAIN] = be32(d) * 0.01f;
  if (available32(d + 4)) parsed[slot::CONTROLLER_INTEGRAL_TIME] = be32(d + 4) * 0.01f;
  values = parsed;
  return true;
}
}  // namespace esphome::grundfos_magna3::protocol
