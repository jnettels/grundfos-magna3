#include "../../components/grundfos_magna3/telemetry.h"
#include <cassert>
#include <string>
using namespace esphome::grundfos_magna3;
using protocol::slot::COUNT;
namespace {
constexpr uint8_t PUMP = 0xE7;
bool near(float a, float b, float tolerance = 0.0005f) { return std::fabs(a - b) <= tolerance; }
}  // namespace
int main() {
  // CRCs of all fixtures were calculated independently with Python binascii.crc_hqx(data, 0xFFFF) ^ 0xFFFF.
  const std::array<uint8_t, 36> request{
      0x27, 0x20, 0xE7, 0xF8, 0x02, 0x1C, 0x18, 0x19, 0x1E, 0x22, 0x23, 0x24, 0x25, 0x27, 0x3A, 0x5A, 0x98, 0x99,
      0x0B, 0x0C, 0x70, 0x55, 0x9E, 0x9C, 0xA3, 0xA4, 0xA5, 0xA6, 0xA7, 0xAD, 0xAE, 0xAF, 0xB0, 0xB1, 0xE4, 0x36};
  assert(protocol::telemetry_get(PUMP) == request);
  const std::array<uint8_t, 15> measured_request{
      0x27, 0x0B, 0xE7, 0xF8, 0x0E, 0x07, 0x1E, 0x28, 0x25, 0x59, 0xBE, 0xC0, 0xC1, 0x44, 0xC9};
  assert(protocol::register_get(0x0E, protocol::EXTENDED_MEASURED_IDS, PUMP) == measured_request);

  // Class 2 reply recorded in Min mode (25-40): 544 h, 3 W, 1057 rpm, 60 degC, 202 starts, no alarm/warning.
  std::array<uint8_t, 36> reply{
      0x24, 0x20, 0xF8, 0xE7, 0x02, 0x1C, 0x01, 0x10, 0x01, 0x03, 0x04, 0x21, 0x07, 0x02, 0x3C, 0x3C, 0x00, 0x01,
      0x00, 0xCA, 0x08, 0x32, 0x00, 0xFF, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x07, 0x9B, 0xFE};
  protocol::Telemetry result{};
  assert(protocol::read_telemetry(reply.data(), reply.size(), result, PUMP, 0.9f, 7.875f, 12.0f / 254.0f, 300.0f / 254.0f));
  using namespace protocol::slot;
  assert(result.values[OPERATING_HOURS] == 544);
  assert(near(result.values[MOTOR_CURRENT], 0.0472f, 0.0001f));
  assert(near(result.values[POWER], 3.543f, 0.001f));
  assert(result.values[MOTOR_SPEED] == 1057);
  assert(result.values[HEAD_RAW] == 7 && result.values[FLOW_RAW] == 2);
  assert(result.values[LIQUID_TEMPERATURE] == 60);
  assert(result.values[CONTROL_SOURCE_RAW] == 60);
  assert(result.values[ENERGY_CONSUMPTION] == 2);
  assert(result.values[NUMBER_OF_STARTS] == 202);
  assert(result.values[CONTROL_MODE_RAW] == 8);
  assert(result.operating_mode_raw == 50);
  assert(result.values[ALARM_CODE] == 0);
  assert(std::isnan(result.values[WARNING_CODE]));  // 0xFF = not available
  assert(result.values[WARNING_LOG_5] == 7);
  assert(std::isnan(result.values[CONTROLLER_GAIN]));
  // Without a model scale the original conversion applies: current in 0.1 A, power in W.
  assert(protocol::read_telemetry(reply.data(), reply.size(), result, PUMP));
  assert(near(result.values[MOTOR_CURRENT], 0.1f) && result.values[POWER] == 3);

  // Truncated, corrupted, header-mutated and over-long frames are rejected and leave the result untouched.
  const auto expected = result.values;
  for (size_t n = 0; n < reply.size(); n++) assert(!protocol::read_telemetry(reply.data(), n, result, PUMP));
  for (size_t i = 0; i < reply.size(); i++) {
    auto corrupted = reply; corrupted[i] ^= 1;
    assert(!protocol::read_telemetry(corrupted.data(), corrupted.size(), result, PUMP));
  }
  for (size_t i = 0; i < 6; i++) {
    auto invalid = reply; invalid[i] ^= 1; protocol::checksum(invalid);
    assert(!protocol::read_telemetry(invalid.data(), invalid.size(), result, PUMP));
  }
  std::array<uint8_t, 37> extra{};
  std::copy(reply.begin(), reply.end(), extra.begin());
  assert(!protocol::read_telemetry(extra.data(), extra.size(), result, PUMP));
  for (size_t i = 0; i < COUNT; i++) assert(result.values[i] == expected[i] || std::isnan(expected[i]));  // unchanged
  // A reply to the old sixteen-ID request must not be accepted as the new layout.
  const uint8_t old[]{0x24, 0x14, 0xF8, 0xE7, 0x02, 0x10, 0x10, 0x2D, 0x09, 0x43, 0x0C, 0xA0,
                      0x46, 0x08, 0x0D, 0x3F, 0x00, 0xF4, 0x02, 0x2F, 0x05, 0x02, 0x0E, 0x34};
  assert(!protocol::read_telemetry(old, sizeof(old), result, PUMP));

  for (auto temperature : {0x80, 0xFF, 0x7F}) {
    reply[14] = temperature; protocol::checksum(reply);
    assert(protocol::read_telemetry(reply.data(), reply.size(), result, PUMP));
    assert(result.values[LIQUID_TEMPERATURE] == (temperature < 128 ? temperature : temperature - 256));
  }
  for (uint16_t starts : {0, 255, 256, 559, 65535}) {
    reply[18] = starts >> 8; reply[19] = starts; protocol::checksum(reply);
    assert(protocol::read_telemetry(reply.data(), reply.size(), result, PUMP));
    assert(result.values[NUMBER_OF_STARTS] == starts);
  }
  for (uint8_t op : {0, 1, 2, 3, 255}) {
    reply[21] = op; protocol::checksum(reply);
    assert(protocol::read_telemetry(reply.data(), reply.size(), result, PUMP));
    assert(result.operating_mode_raw == op);
  }
  assert(near(protocol::head_meters(27), 2.070391f, 0.00001f));
  assert(protocol::head_meters(0) == 0 && protocol::head_meters(255) == 10);

  // Class 14 reply with the values of the Min report: runtime 545 h 52 min, 3 W,
  // 53 mA, 1054.94 rpm, 0.5866 m, 0.618 m3/h and the pump clock 2026-12-04 10:56:15 UTC.
  const std::array<uint8_t, 36> ext{
      0x24, 0x20, 0xF8, 0xE7, 0x0E, 0x1C, 0x6B, 0x12, 0x9C, 0x4F, 0x00, 0x1D, 0xFC, 0x4E, 0x00, 0x00, 0x00, 0x03,
      0x00, 0x00, 0x00, 0x35, 0x44, 0x83, 0xDE, 0x10, 0x3F, 0x16, 0x2B, 0x6B, 0x3F, 0x1E, 0x35, 0x3F, 0x6F, 0xAA};
  protocol::ExtendedMeasured measured{};
  assert(protocol::read_extended_measured(ext.data(), ext.size(), measured, PUMP));
  assert(near(measured.values[OPERATING_HOURS], 545.8706f, 0.001f));
  assert(measured.values[POWER] == 3);
  assert(near(measured.values[MOTOR_CURRENT], 0.053f));
  assert(near(measured.values[MOTOR_SPEED], 1054.94f, 0.01f));
  assert(near(measured.values[HEAD], 0.5866f, 0.0001f));
  assert(near(measured.values[VOLUME_FLOW], 0.618f, 0.0001f));
  assert(std::isnan(measured.values[LIQUID_TEMPERATURE]));
  assert(measured.clock_valid && measured.clock_epoch == 1796381775u);
  for (size_t n = 0; n < ext.size(); n++) assert(!protocol::read_extended_measured(ext.data(), n, measured, PUMP));
  assert(!protocol::read_extended_measured(ext.data(), ext.size(), measured, 0x20));
  assert(!protocol::read_telemetry(ext.data(), ext.size(), result, PUMP));
  for (size_t i = 0; i < ext.size(); i++) {
    auto corrupted = ext; corrupted[i] ^= 1;
    assert(!protocol::read_extended_measured(corrupted.data(), corrupted.size(), measured, PUMP));
  }
  // Unavailable markers (0x7FFFFFFF, 0xFFFFFFFF) and non-finite floats are skipped instead of published.
  auto unavailable = ext;
  for (size_t i : {6, 7, 8, 9}) unavailable[i] = 0xFF;                 // clock
  for (size_t i : {10, 11, 12, 13}) unavailable[i] = i == 10 ? 0x7F : 0xFF;  // runtime
  for (size_t i : {26, 27, 28, 29}) unavailable[i] = i == 26 ? 0x7F : 0xFF;  // head: NaN
  for (size_t i : {30, 31, 32, 33}) unavailable[i] = 0xBF;             // flow: negative float
  protocol::checksum(unavailable);
  assert(protocol::read_extended_measured(unavailable.data(), unavailable.size(), measured, PUMP));
  assert(!measured.clock_valid);
  assert(std::isnan(measured.values[OPERATING_HOURS]) && std::isnan(measured.values[HEAD]));
  assert(std::isnan(measured.values[VOLUME_FLOW]));
  assert(measured.values[POWER] == 3 && near(measured.values[MOTOR_CURRENT], 0.053f));

  // Class 15 reply: Kp raw 100 and Ti raw 800 in 0.01 units.
  const std::array<uint8_t, 16> config{
      0x24, 0x0C, 0xF8, 0xE7, 0x0F, 0x08, 0x00, 0x00, 0x00, 0x64, 0x00, 0x00, 0x03, 0x20, 0x3C, 0xA0};
  protocol::SensorValues values;
  assert(protocol::read_extended_config(config.data(), config.size(), values, PUMP));
  assert(near(values[CONTROLLER_GAIN], 1.0f) && near(values[CONTROLLER_INTEGRAL_TIME], 8.0f));
  assert(!protocol::read_extended_config(ext.data(), ext.size(), values, PUMP));

  assert(protocol::extended_overrides(VOLUME_FLOW) && protocol::extended_overrides(POWER));
  assert(!protocol::extended_overrides(LIQUID_TEMPERATURE) && !protocol::extended_overrides(ALARM_CODE));
  assert(std::string(protocol::control_source_name(31)) == "Pump");
  assert(std::string(protocol::control_source_name(60)) == "Grundfos GO");
  assert(std::string(protocol::control_source_name(52)) == "Grundfos GO");
}
