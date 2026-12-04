#include "grundfos_magna3.h"
#include "protocol.h"
#include "telemetry.h"
#include "control_mode.h"
#include "operating_mode.h"
#include "models.h"
#include "esphome/core/log.h"
#include "esphome/core/helpers.h"
#include "esphome/core/time.h"
#include <algorithm>

namespace esphome::grundfos_magna3 {
static const char *const TAG = "grundfos_magna3";
void PumpRunningSwitch::write_state(bool value) { parent_->write_pump_running(value); }
void ControlModeSelect::control(const std::string &value) { parent_->write_control_mode(value); }
void OperatingModeSelect::control(const std::string &value) { parent_->write_operating_mode(value); }
void SetpointNumber::control(float value) { parent_->write_number_setpoint(control_mode_, value); }
void Magna3::dump_config() {
  ESP_LOGCONFIG(TAG, "Grundfos MAGNA3: class 0x0C / parameter 0xCA, mode-dependent setpoint");
  LOG_UPDATE_INTERVAL(this);
}
void Magna3::clear_setpoints_() {
  for (auto *number : numbers_) if (number) number->publish_state(NAN);
}
void Magna3::cancel_setpoint_(const char *reason) {
  if (setpoint_write_ != SetpointWrite::IDLE) ESP_LOGW(TAG, "Pending setpoint cancelled: %s", reason);
  setpoint_write_ = SetpointWrite::IDLE;
}
void Magna3::reset_() {
  cancel_setpoint_("BLE disconnect/reset");
  operating_mode_ = 0xFF;
  if (mode_write_ != ModeWrite::IDLE) ESP_LOGW(TAG, "Control mode transaction cancelled by disconnect/reset");
  mode_write_ = ModeWrite::IDLE;
  requested_mode_ = -1;
  cancel_timeout("mode_readback");
  operating_write_ = false;
  setpoint_context_.invalidate();
  ready_ = pending_ = authenticating_ = awaiting_get_ = false;
  probe_waiting_ = false;
  probe_started_at_ = millis();
  cancel_timeout("probe_timeout");
  telemetry_pending_ = false;
  telemetry_stage_ = Stage::NONE;
  extended_ok_ = false;
  extended_failures_ = config_failures_ = config_cycle_ = 0;
  extended_retry_at_ = 0;
  last_telemetry_poll_ = millis();
  cancel_timeout("telemetry_timeout");
  cancel_timeout("telemetry_tail");
  handle_ = cccd_ = 0;
  failures_ = 0;
  rx_.clear();
  services_.clear();
  cancel_timeout("read_timeout");
  cancel_timeout("readback");
  cancel_timeout("subscribe");
  clear_setpoints_();
}
void Magna3::reconnect_(const char *reason) {
  ESP_LOGW(TAG, "%s; reconnecting", reason);
  reset_();
  status_set_warning();
  parent()->disconnect();
}
bool Magna3::send_(uint8_t *data, size_t size) {
  if (!ready_) return false;
  char tx_buffer[format_hex_pretty_size(100)];
  format_hex_pretty_to(tx_buffer, data, std::min(size, (size_t)100));
  ESP_LOGD(TAG, "TX %s", tx_buffer);
  const auto status = esp_ble_gattc_write_char(parent()->get_gattc_if(), parent()->get_conn_id(),
      handle_, size, data, ESP_GATT_WRITE_TYPE_NO_RSP, ESP_GATT_AUTH_REQ_NONE);
  if (status != ESP_OK) {
    ESP_LOGW(TAG, "BLE write failed: %d", status);
    reconnect_("Write failed");
    return false;
  }
  return true;
}
void Magna3::update() {
  if (!ready_ || pending_ || telemetry_pending_ || probe_waiting_ || (mode_write_ == ModeWrite::WAIT_ACK || mode_write_ == ModeWrite::READBACK)) return;
  if (protocol::mode_index(setpoint_context_.mode) < 0) return;
  setpoint_context_.begin_read();
  auto frame = protocol::get(pump_address_);
  if (!send_(frame.data(), frame.size())) return;
  pending_ = awaiting_get_ = true;
  set_timeout("read_timeout", 5000, [this]() {
    pending_ = awaiting_get_ = false;
    status_set_warning();
    cancel_setpoint_("0xCA readback timeout");
    clear_setpoints_();
    ESP_LOGW(TAG, "No valid 0xCA reply in 5 seconds (%u/3)", ++failures_);
    if (failures_ >= 3) reconnect_("Repeated GET timeout");
  });
}
void Magna3::write_number_setpoint(uint8_t mode, float value) {
  const int requested = protocol::mode_index(mode);
  const int active = protocol::mode_index(setpoint_context_.mode);
  if (requested < 0 || active < 0 || mode != setpoint_context_.mode) {
    ESP_LOGW(TAG, "Setpoint write rejected: %s setpoint is inactive while control mode is %s",
             requested < 0 ? "Unknown" : protocol::CONTROL_MODES[requested].name,
             active < 0 ? "Unknown" : protocol::CONTROL_MODES[active].name);
    return;
  }
  const auto model = get_model(pump_model_name_);
  const auto cfg = protocol::setpoint_config(mode, model);
  if (!cfg.writable) {
    ESP_LOGW(TAG, "Setpoint write rejected: %s controls setpoint automatically", protocol::CONTROL_MODES[active].name);
    return;
  }
  if (!std::isfinite(value)) { ESP_LOGW(TAG, "Setpoint must be finite"); return; }
  if (operating_mode_ == 0xFF) { ESP_LOGW(TAG, "Setpoint write rejected: operating mode is not known yet"); return; }
  if (operating_mode_ == 1) { ESP_LOGW(TAG, "Setpoint write rejected: pump is stopped"); return; }
  value = std::clamp(value, cfg.min_value, cfg.max_value);
  if (setpoint_write_ == SetpointWrite::WAIT_NORMAL || setpoint_write_ == SetpointWrite::READY) {
    if (pending_setpoint_mode_ == mode) {
      pending_setpoint_value_ = value;
      ESP_LOGD(TAG, "Pending setpoint updated: %.3f %s", value, cfg.unit);
    }
    return;
  }
  if (!ready_ || pending_ || telemetry_pending_ || mode_write_ != ModeWrite::IDLE ||
      setpoint_write_ != SetpointWrite::IDLE || !setpoint_context_.fresh) {
    ESP_LOGW(TAG, "Setpoint rejected: busy or fresh readback required"); return;
  }
  ESP_LOGD(TAG, "Setpoint request: mode=%s value=%.3f %s", protocol::CONTROL_MODES[active].name, value, cfg.unit);
  pending_setpoint_mode_ = mode;
  pending_setpoint_value_ = value;
  if (operating_mode_ == 2 || operating_mode_ == 3) {
    ESP_LOGD(TAG, "Pump operating mode is %s; requesting Normal first", operating_mode_ == 2 ? "Min" : "Max");
    setpoint_write_ = SetpointWrite::WAIT_NORMAL;
    write_pump_running(true);
  } else {
    write_setpoint_(value);
  }
}
void Magna3::process_setpoint_() {
  if (setpoint_write_ != SetpointWrite::READY) return;
  if (pending_setpoint_mode_ != setpoint_context_.mode || operating_mode_ != 0) {
    cancel_setpoint_("control mode changed or operating mode is no longer Normal"); return;
  }
  if (pending_ || telemetry_pending_ || mode_write_ != ModeWrite::IDLE) return;
  if (!ready_ || !setpoint_context_.fresh) { cancel_setpoint_("fresh readback required"); return; }
  write_setpoint_(pending_setpoint_value_);
}
void Magna3::write_setpoint_(float value) {
  const uint8_t mode = setpoint_context_.mode;
  const int index = protocol::mode_index(mode);
  if (index < 0) {
    ESP_LOGW(TAG, "Cannot set setpoint: unknown control mode 0x%02X", mode);
    return;
  }
  const auto model = get_model(pump_model_name_);
  const auto cfg = protocol::setpoint_config(mode, model);
  if (!cfg.writable) {
    ESP_LOGW(TAG, "Setpoint write rejected: %s controls setpoint automatically", protocol::CONTROL_MODES[index].name);
    return;
  }
  uint16_t raw;
  if (!protocol::setpoint_to_raw(mode, value, raw, model)) {
    ESP_LOGW(TAG, "Setpoint must be finite");
    return;
  }
  if (!ready_ || pending_ || telemetry_pending_ || mode_write_ != ModeWrite::IDLE || !setpoint_context_.fresh) {
    ESP_LOGW(TAG, "SET rejected: disconnected, transaction pending or fresh setpoint readback required");
    return;
  }
  if (mode != pending_setpoint_mode_ || operating_mode_ != 0) {
    cancel_setpoint_("mode changed before SET"); return;
  }
  auto frame = protocol::set(raw, pump_address_);
  if (!send_(frame.data(), frame.size())) return;
  ESP_LOGD(TAG, "Setpoint %s: %.3f %s -> raw=%u", protocol::CONTROL_MODES[index].name,
           std::clamp(value, cfg.min_value, cfg.max_value), cfg.unit, raw);
  pending_setpoint_raw_ = raw;
  setpoint_write_ = SetpointWrite::WAIT_READBACK;
  pending_ = true;
  set_timeout("readback", 500, [this]() { pending_ = false; update(); });
}
void Magna3::write_control_mode(const std::string &value) {
  const int index = protocol::mode_index(value.c_str());
  if (index < 0) { ESP_LOGW(TAG, "Invalid control mode option: %s", value.c_str()); return; }
  if (!ready_ || mode_write_ != ModeWrite::IDLE) {
    ESP_LOGW(TAG, "Control mode rejected: disconnected or previous mode transaction pending");
    return;
  }
  cancel_setpoint_("Control Mode command");
  operating_write_ = false;
  requested_mode_ = index;
  mode_write_ = ModeWrite::QUEUED;
}
void Magna3::queue_operating_mode_(int index) {
  if (!ready_ || mode_write_ != ModeWrite::IDLE) {
    ESP_LOGW(TAG, "Operating mode rejected: disconnected or previous mode transaction pending");
    return;
  }
  if (setpoint_write_ != SetpointWrite::WAIT_NORMAL) cancel_setpoint_("Operating Mode command");
  operating_write_ = true;
  requested_mode_ = index;
  mode_write_ = ModeWrite::QUEUED;
}
void Magna3::write_pump_running(bool value) {
  queue_operating_mode_(value ? 0 : 1);  // The switch only writes Normal/Stop.
}
void Magna3::write_operating_mode(const std::string &value) {
  const int index = protocol::operating_mode_index(value.c_str());
  if (index < 0) { ESP_LOGW(TAG, "Invalid operating mode option: %s", value.c_str()); return; }
  queue_operating_mode_(index);
}
const char *Magna3::requested_mode_name_() const {
  return operating_write_ ? protocol::OPERATING_MODES[requested_mode_].name
                          : protocol::CONTROL_MODES[requested_mode_].name;
}
void Magna3::process_mode_write_() {
  if (mode_write_ != ModeWrite::QUEUED || !ready_ || pending_ || telemetry_pending_) return;
  const auto &mode = operating_write_ ? protocol::OPERATING_MODES[requested_mode_]
                                      : protocol::CONTROL_MODES[requested_mode_];
  if (operating_write_) {
    ESP_LOGD(TAG, "Setting operating mode to %s", mode.name);
    ESP_LOGD(TAG, "TX operating mode class03 value=0x%02X", mode.command);
  } else {
    ESP_LOGD(TAG, "Setting control mode to %s", mode.name);
    ESP_LOGD(TAG, "TX class03 control mode command: value=0x%02X", mode.command);
  }
  if (!operating_write_) {
    setpoint_context_.invalidate();
    clear_setpoints_();
  }
  mode_write_ = ModeWrite::WAIT_ACK;
  auto frame = protocol::mode_command(mode, pump_address_);
  if (!send_(frame.data(), frame.size())) return;
  // Only class 03 writes the mode. Positive ACK enables confirmation by the existing GET.
  set_timeout("mode_readback", 12000, [this]() {
    if (mode_write_ == ModeWrite::WAIT_ACK || mode_write_ == ModeWrite::READBACK) {
      ESP_LOGW(TAG, "%s mode change not confirmed: %s (%s)",
               operating_write_ ? "Operating" : "Control", requested_mode_name_(),
               mode_write_ == ModeWrite::WAIT_ACK ? "missing class03 ACK" : "missing matching readback");
      cancel_setpoint_("Normal ACK/readback timeout");
      mode_write_ = ModeWrite::IDLE;
      requested_mode_ = -1;
    }
  });
}

void Magna3::publish_control_mode_(uint8_t raw) {
  ESP_LOGD(TAG, "Control mode readback raw=0x%02X", raw);
  if (setpoint_context_.mode != raw) {
    cancel_setpoint_("Control Mode changed in telemetry");
    setpoint_context_.observe(raw);
    clear_setpoints_();
  }
  const int index = protocol::mode_index(raw);
  if (index < 0) { ESP_LOGD(TAG, "Unknown control mode raw: 0x%02X", raw); return; }
  // publish_state does not call control(), so telemetry cannot create a write loop.
  if (mode_select_) mode_select_->publish_state(protocol::CONTROL_MODES[index].name);
  if (!operating_write_ && mode_write_ == ModeWrite::READBACK && index == requested_mode_) {
    ESP_LOGD(TAG, "Control mode confirmed: %s", protocol::CONTROL_MODES[index].name);
    cancel_timeout("mode_readback");
    mode_write_ = ModeWrite::IDLE;
    requested_mode_ = -1;
  }
}
void Magna3::publish_operating_mode_(uint8_t raw) {
  const auto mode = protocol::operating_mode(raw);
  operating_mode_ = static_cast<uint8_t>(mode);
  const char *name = protocol::operating_mode_name(mode);
  ESP_LOGD(TAG, "Operating mode raw=0x%02X decoded=%s", raw, name);
  if (operating_mode_text_) operating_mode_text_->publish_state(name);
  // Stop is not a select option; the Pump Running switch reports it.
  if (operating_mode_select_ && operating_mode_select_->has_option(name)) operating_mode_select_->publish_state(name);
  bool running;
  if (!protocol::operating_running(mode, running)) {
    ESP_LOGD(TAG, "Unknown operating mode raw: 0x%02X", raw);
    return;
  }
  // Publishing state never invokes write_state: Min/Max readback cannot send Normal.
  if (running_switch_) running_switch_->publish_state(running);
  ESP_LOGD(TAG, "Operating mode: %s", name);
  if (operating_write_ && mode_write_ == ModeWrite::READBACK && static_cast<uint8_t>(mode) == requested_mode_) {
    ESP_LOGD(TAG, "Operating mode confirmed: %s (raw=0x%02X)", name, raw);
    if (setpoint_write_ == SetpointWrite::WAIT_NORMAL && operating_mode_ == 0)
      setpoint_write_ = SetpointWrite::READY;
    cancel_timeout("mode_readback");
    mode_write_ = ModeWrite::IDLE;
    requested_mode_ = -1;
  }
}
void Magna3::poll_telemetry_() {
  if (!telemetry_enabled_ || !ready_ || pending_ || telemetry_pending_ || probe_waiting_ ||
      mode_write_ == ModeWrite::QUEUED || mode_write_ == ModeWrite::WAIT_ACK) return;
  const uint32_t now = millis();
  if (now - last_telemetry_poll_ < 5000) return;
  last_telemetry_poll_ = now;
  request_stage_(Stage::CLASS2);
}
bool Magna3::extended_due_() {
  if (extended_failures_ < 3) return true;
  if (static_cast<int32_t>(millis() - extended_retry_at_) < 0) return false;
  extended_failures_ = 2;  // A single retry after the back-off; one more failure restarts it.
  return true;
}
// Class 14/15 are only requested after class 2 answered, so a pump without them cannot block the basic telemetry.
Magna3::Stage Magna3::next_stage_(Stage stage) {
  switch (stage) {
    case Stage::CLASS2: return extended_due_() ? Stage::MEASURED : Stage::NONE;
    case Stage::MEASURED:
      // Configuration changes rarely: read it on every 12th cycle (once a minute).
      return (config_failures_ < 3 && config_cycle_++ % 12 == 0) ? Stage::CONFIG : Stage::NONE;
    default: return Stage::NONE;
  }
}
void Magna3::send_paced_(std::vector<uint8_t> frame, size_t offset) {
  // GENI is a byte stream. Default ATT MTU 23 allows 20 bytes per write; pace the chunks.
  const size_t chunk = std::min<size_t>(20, frame.size() - offset);
  if (!send_(frame.data() + offset, chunk)) return;
  offset += chunk;
  if (offset >= frame.size()) return;
  set_timeout("telemetry_tail", 20, [this, frame = std::move(frame), offset]() mutable {
    if (ready_ && telemetry_pending_) send_paced_(std::move(frame), offset);
  });
}
void Magna3::request_stage_(Stage stage) {
  std::vector<uint8_t> frame;
  switch (stage) {
    case Stage::CLASS2: {
      const auto request = protocol::telemetry_get(pump_address_);
      frame.assign(request.begin(), request.end());
      break;
    }
    case Stage::MEASURED: {
      const auto request = protocol::register_get(0x0E, protocol::EXTENDED_MEASURED_IDS, pump_address_);
      frame.assign(request.begin(), request.end());
      break;
    }
    case Stage::CONFIG: {
      const auto request = protocol::register_get(0x0F, protocol::EXTENDED_CONFIG_IDS, pump_address_);
      frame.assign(request.begin(), request.end());
      break;
    }
    default: return;
  }
  telemetry_stage_ = stage;
  telemetry_pending_ = true;
  set_timeout("telemetry_timeout", stage == Stage::CLASS2 ? 5000 : 1500, [this, stage]() {
    telemetry_pending_ = false;
    telemetry_stage_ = Stage::NONE;
    cancel_timeout("telemetry_tail");
    if (stage == Stage::CLASS2) {
      ESP_LOGW(TAG, "No valid class 0x02 telemetry reply in 5 seconds");
    } else if (stage == Stage::MEASURED) {
      ESP_LOGW(TAG, "No valid class 0x0E reply (%u/3)", unsigned(extended_failures_ + 1));
      if (++extended_failures_ >= 3) {
        extended_ok_ = false;
        extended_retry_at_ = millis() + 60000;
        ESP_LOGW(TAG, "High precision telemetry unavailable; using class 0x02 values, retrying in 60 s");
      }
    } else {
      ESP_LOGW(TAG, "No valid class 0x0F reply (%u/3)", unsigned(config_failures_ + 1));
      config_failures_++;
    }
  });
  send_paced_(std::move(frame), 0);
}
void Magna3::finish_stage_(Stage stage) {
  telemetry_pending_ = false;
  telemetry_stage_ = Stage::NONE;
  cancel_timeout("telemetry_timeout");
  cancel_timeout("telemetry_tail");
  const Stage next = next_stage_(stage);
  if (next != Stage::NONE) request_stage_(next);
}
// Values that the current group does not provide are NaN and are skipped. While the class 14 group answers, it
// replaces the coarser class 2 values of the same quantities.
void Magna3::publish_values_(const protocol::SensorValues &values, bool extended) {
  for (size_t index = 0; index < values.size(); index++) {
    if (!telemetry_sensors_[index] || std::isnan(values[index])) continue;
    if (!extended && extended_ok_ && protocol::extended_overrides(index)) continue;
    telemetry_sensors_[index]->publish_state(values[index]);
  }
}
bool Magna3::handle_telemetry_reply_(const uint8_t *frame, size_t length) {
  const Stage stage = telemetry_stage_;
  if (stage == Stage::CLASS2) {
    protocol::Telemetry telemetry;
    const auto *model = get_model(pump_model_name_);
    if (!protocol::read_telemetry(frame, length, telemetry, pump_address_, flow_min_, flow_max_,
                                  model->current_per_count, model->power_per_count)) return false;
    const auto &values = telemetry.values;
    publish_control_mode_(static_cast<uint8_t>(values[protocol::slot::CONTROL_MODE_RAW]));
    publish_operating_mode_(telemetry.operating_mode_raw);
    ESP_LOGD(TAG, "MAGNA3 head raw=%.0f -> %.1f m", values[protocol::slot::HEAD_RAW], values[protocol::slot::HEAD]);
    ESP_LOGD(TAG, "MAGNA3 starts=%.0f", values[protocol::slot::NUMBER_OF_STARTS]);
    publish_values_(values, false);
    if (controlled_by_text_)
      controlled_by_text_->publish_state(
          protocol::control_source_name(static_cast<uint8_t>(values[protocol::slot::CONTROL_SOURCE_RAW])));
  } else if (stage == Stage::MEASURED) {
    protocol::ExtendedMeasured measured;
    if (!protocol::read_extended_measured(frame, length, measured, pump_address_)) return false;
    extended_ok_ = true;
    extended_failures_ = 0;
    publish_values_(measured.values, true);
    if (pump_clock_text_ && measured.clock_valid) {
      std::array<char, ESPTime::STRFTIME_BUFFER_SIZE> clock;
      ESPTime::from_epoch_local(static_cast<time_t>(measured.clock_epoch))
          .strftime_to(clock, "%Y-%m-%d %H:%M:%S");
      pump_clock_text_->publish_state(clock.data());
    }
  } else if (stage == Stage::CONFIG) {
    protocol::SensorValues values;
    if (!protocol::read_extended_config(frame, length, values, pump_address_)) return false;
    config_failures_ = 0;
    publish_values_(values, true);
  } else {
    return false;
  }
  finish_stage_(stage);
  return true;
}
// Opt-in discovery: sweeps IDs 0..255 of several GENI classes and logs raw replies so unknown data items
// (strings, parameters, INFO scaling) can be decoded offline. Only GET/INFO requests are sent, never SET.
struct ProbeTarget { uint8_t data_class, os; const char *name; };
static constexpr ProbeTarget PROBE_TARGETS[] = {
    {0x02, 3, "measured INFO"}, {0x02, 0, "measured GET"}, {0x04, 0, "parameter GET"},
    {0x05, 0, "reference GET"}, {0x07, 0, "ASCII GET"}, {0x0C, 0, "class 0x0C GET"},
    {0x04, 3, "parameter INFO"}, {0x0C, 3, "class 0x0C INFO"},
    {0x0B, 0, "class 0x0B GET"}, {0x0B, 3, "class 0x0B INFO"},
    {0x0E, 0, "class 0x0E GET"}, {0x0E, 3, "class 0x0E INFO"},
    {0x0F, 0, "class 0x0F GET"}, {0x0F, 3, "class 0x0F INFO"}};
static constexpr size_t PROBE_CHUNKS = 32;  // 32 x 8 IDs
void Magna3::run_probe_() {
  if (!discovery_ || !ready_ || probe_waiting_ || pending_ || telemetry_pending_ ||
      mode_write_ != ModeWrite::IDLE || setpoint_write_ != SetpointWrite::IDLE) return;
  const uint32_t now = millis();
  if (now - probe_started_at_ < 20000 || now - probe_sent_at_ < 400) return;
  const size_t total = sizeof(PROBE_TARGETS) / sizeof(PROBE_TARGETS[0]) * PROBE_CHUNKS;
  if (probe_step_ >= total) {
    if (probe_step_ == total) ESP_LOGI(TAG, "PROBE finished");
    probe_step_ = total + 1;
    return;
  }
  const auto &target = PROBE_TARGETS[probe_step_ / PROBE_CHUNKS];
  const uint8_t first_id = (probe_step_ % PROBE_CHUNKS) * 8;
  auto frame = protocol::probe_request(pump_address_, target.data_class, target.os, first_id);
  probe_sent_at_ = now;
  probe_class_ = target.data_class;
  probe_waiting_ = true;
  if (!send_(frame.data(), frame.size())) { probe_waiting_ = false; return; }
  set_timeout("probe_timeout", 1500, [this, target, first_id]() {
    probe_waiting_ = false;
    probe_step_++;
    ESP_LOGI(TAG, "PROBE %s ids=0x%02X..0x%02X: no reply", target.name, first_id, first_id + 7);
  });
}
void Magna3::loop() {
  process_setpoint_();
  process_mode_write_();
  run_probe_();
  if (setpoint_context_.needs_read && mode_write_ == ModeWrite::IDLE) update();
  poll_telemetry_();
  if (!rx_.empty() && millis() - received_at_ > 2000) {
    ESP_LOGW(TAG, "Dropping incomplete GENI frame");
    rx_.clear();
  }
}
void Magna3::receive_(const uint8_t *data, size_t size) {
  char rx_buffer[format_hex_pretty_size(100)];
  format_hex_pretty_to(rx_buffer, data, std::min(size, (size_t)100));
  ESP_LOGD(TAG, "RX %s", rx_buffer);
  received_at_ = millis();
  // Feed bytes individually so large notifications cannot grow the buffer unbounded.
  for (size_t i = 0; i < size; i++) {
    if (rx_.empty() && data[i] != 0x24 && data[i] != 0x27) continue;
    rx_.push_back(data[i]);
    while (rx_.size() >= 2) {
      if ((rx_[0] != 0x24 && rx_[0] != 0x27) || rx_[1] < 4) {
        rx_.erase(rx_.begin());
        continue;
      }
      const size_t length = size_t(rx_[1]) + 4;
      if (rx_.size() < length) break;
      char frame_buffer[format_hex_pretty_size(100)];
      format_hex_pretty_to(frame_buffer, rx_.data(), std::min(length, (size_t)100));
      ESP_LOGD(TAG, "RX frame %s", frame_buffer);
      const auto expected = (uint16_t(rx_[length - 2]) << 8) | rx_[length - 1];
      if (protocol::crc(rx_.data() + 1, length - 3) != expected) {
        ESP_LOGW(TAG, "Invalid GENI CRC");
        rx_.erase(rx_.begin());
        continue;
      }
      const char *mode_ack = protocol::mode_ack(rx_.data(), length, pump_address_);
      uint16_t raw;
      if (probe_waiting_ && rx_[0] == 0x24 && rx_[4] == probe_class_) {
        const auto &target = PROBE_TARGETS[probe_step_ / PROBE_CHUNKS];
        const uint8_t first_id = (probe_step_ % PROBE_CHUNKS) * 8;
        char probe_buffer[format_hex_pretty_size(128)];
        format_hex_pretty_to(probe_buffer, rx_.data(), std::min(length, (size_t)128));
        ESP_LOGI(TAG, "PROBE %s ids=0x%02X..0x%02X: %s", target.name, first_id, first_id + 7, probe_buffer);
        cancel_timeout("probe_timeout");
        probe_waiting_ = false;
        probe_step_++;
      } else if (telemetry_pending_ && handle_telemetry_reply_(rx_.data(), length)) {
        // Published and, if more groups are due, the next request has been sent.
      } else if (awaiting_get_ && protocol::read_value(rx_.data(), length, raw, pump_address_, awaiting_get_)) {
        pending_ = awaiting_get_ = false;
        failures_ = 0;
        cancel_timeout("read_timeout");
        status_clear_warning();
        float value;
        const uint8_t mode = setpoint_context_.mode;
        const auto model = get_model(pump_model_name_);
        if (setpoint_context_.accept() && protocol::setpoint_from_raw(mode, raw, value, model)) {
          const auto cfg = protocol::setpoint_config(mode, model);
          ESP_LOGD(TAG, "Setpoint readback: mode=%s raw=0x%04X value=%.3f %s",
                   protocol::CONTROL_MODES[protocol::mode_index(mode)].name, raw, value, cfg.unit);
          // publish_state never invokes control(): only the matching number is updated.
          if (mode < numbers_.size() && numbers_[mode]) numbers_[mode]->publish_state(value);
          if (setpoint_write_ == SetpointWrite::WAIT_READBACK) {
            if (mode == pending_setpoint_mode_ && raw == pending_setpoint_raw_)
              ESP_LOGD(TAG, "Setpoint confirmed: mode=%s raw=%u value=%.3f %s",
                       protocol::CONTROL_MODES[protocol::mode_index(mode)].name, raw, value, cfg.unit);
            else ESP_LOGW(TAG, "Setpoint readback differs from request; publishing actual value");
            setpoint_write_ = SetpointWrite::IDLE;
          }
        } else {
          ESP_LOGD(TAG, "Setpoint raw=0x%04X not interpreted: automatic/unknown/changed mode 0x%02X", raw, mode);
        }
      } else if (rx_[0] == 0x24 && rx_[2] == 0xF8 && rx_[3] == pump_address_ && rx_[4] == 0x03 &&
                 (mode_write_ == ModeWrite::WAIT_ACK || mode_write_ == ModeWrite::READBACK)) {
        if (mode_ack && rx_[5] == 0) {
          if (operating_write_) ESP_LOGD(TAG, "RX operating mode class03 ACK: success");
          else {
            ESP_LOGD(TAG, "RX class03 ACK: success");
            mode_write_ = ModeWrite::READBACK;
          }
        } else {
          char ack_buffer[format_hex_pretty_size(100)];
          format_hex_pretty_to(ack_buffer, rx_.data(), std::min(length, (size_t)100));
          ESP_LOGW(TAG, "RX class03 ACK: unexpected response %s (%s)",
                   ack_buffer, mode_ack ? mode_ack : "invalid ACK format");
          cancel_setpoint_("unexpected class03 ACK");
          ESP_LOGW(TAG, "%s mode change not confirmed", operating_write_ ? "Operating" : "Control");
          cancel_timeout("mode_readback");
          mode_write_ = ModeWrite::IDLE;
          requested_mode_ = -1;
        }
      } else if (length == 8 && rx_[0] == 0x24 && rx_[2] == 0xF8 && rx_[3] == pump_address_ &&
                 rx_[4] == 0x0C && rx_[5] == 0 && pending_ && !awaiting_get_) {
        ESP_LOGD(TAG, "SET acknowledged; awaiting GET readback");
      } else {
        char unrec_buffer[format_hex_pretty_size(100)];
        format_hex_pretty_to(unrec_buffer, rx_.data(), std::min(length, (size_t)100));
        ESP_LOGW(TAG, "Unrecognized reply/ACK (not published): %s",
                 unrec_buffer);
      }
      rx_.erase(rx_.begin(), rx_.begin() + length);
    }
  }
}
void Magna3::gap_event_handler(esp_gap_ble_cb_event_t event, esp_ble_gap_cb_param_t *param) {
  if (event != ESP_GAP_BLE_AUTH_CMPL_EVT ||
      !parent()->check_addr(param->ble_security.auth_cmpl.bd_addr)) return;
  const auto &auth = param->ble_security.auth_cmpl;
  ESP_LOGI(TAG, "BLE authentication: success=%d reason=0x%02X", auth.success, auth.fail_reason);
  if (!authenticating_) return;
  authenticating_ = false;
  if (!auth.success) { reconnect_("BLE authentication failed"); return; }
  if (handle_ && parent()->register_for_notify(handle_) != ESP_OK)
    reconnect_("Notification registration after authentication failed");
}
void Magna3::gattc_event_handler(esp_gattc_cb_event_t event, esp_gatt_if_t interface,
                                esp_ble_gattc_cb_param_t *param) {
  switch (event) {
    case ESP_GATTC_OPEN_EVT:
      if (param->open.status != ESP_GATT_OK && param->open.status != ESP_GATT_ALREADY_OPEN) break;
      reset_();
      ESP_LOGI(TAG, "Connected; discovering GENI characteristic");
      if (request_encryption_) {
        uint8_t auth = ESP_LE_AUTH_REQ_SC_BOND;
        const auto config_status = esp_ble_gap_set_security_param(ESP_BLE_SM_AUTHEN_REQ_MODE, &auth, sizeof(auth));
        if (config_status != ESP_OK) { reconnect_("BLE security configuration failed"); break; }
        authenticating_ = true;
        const auto result = esp_ble_set_encryption(parent()->get_remote_bda(), ESP_BLE_SEC_ENCRYPT);
        ESP_LOGI(TAG, "Requesting encrypted BLE connection, result=%d", result);
        if (result != ESP_OK) { reconnect_("Encryption request failed"); break; }
      }
      set_timeout("subscribe", 15000, [this]() { reconnect_("Notification setup timeout"); });
      break;
    case ESP_GATTC_SEARCH_RES_EVT:
      services_.push_back(esp32_ble_tracker::ESPBTUUID::from_uuid(param->search_res.srvc_id.uuid));
      break;
    case ESP_GATTC_SEARCH_CMPL_EVT: {
      const auto uuid = esp32_ble_tracker::ESPBTUUID::from_raw("859cffd1-036e-432a-aa28-1a0085b87ba9");
      for (auto service : services_) {
        auto *chr = parent()->get_characteristic(service, uuid);
        if (!chr) continue;
        if (!(chr->properties & ESP_GATT_CHAR_PROP_BIT_WRITE_NR) ||
            !(chr->properties & ESP_GATT_CHAR_PROP_BIT_NOTIFY)) continue;
        auto *descriptor = chr->get_descriptor(0x2902);
        if (!descriptor) continue;
        handle_ = chr->handle;
        cccd_ = descriptor->handle;
        break;
      }
      if (!handle_) { reconnect_("GENI characteristic or notification CCCD missing"); break; }
      if (!authenticating_ && parent()->register_for_notify(handle_) != ESP_OK)
        reconnect_("Notification registration failed");
      break;
    }
    case ESP_GATTC_REG_FOR_NOTIFY_EVT: {
      if (!handle_ || param->reg_for_notify.handle != handle_) break;
      if (param->reg_for_notify.status != ESP_GATT_OK) {
        reconnect_("Notification registration rejected"); break;
      }
      // BLEClientBase writes the CCCD after registration. Wait for its completion.
      break;
    }
    case ESP_GATTC_WRITE_DESCR_EVT:
      if (!cccd_ || param->write.handle != cccd_) break;
      if (param->write.status != ESP_GATT_OK) { reconnect_("CCCD rejected"); break; }
      cancel_timeout("subscribe");
      node_state = esp32_ble_tracker::ClientState::ESTABLISHED;
      ready_ = true;
      ESP_LOGI(TAG, "Notifications enabled; reading 0xCA");
      update();
      break;
    case ESP_GATTC_NOTIFY_EVT:
      if (ready_ && param->notify.conn_id == parent()->get_conn_id() && param->notify.handle == handle_)
        receive_(param->notify.value, param->notify.value_len);
      break;
    case ESP_GATTC_DISCONNECT_EVT:
      ESP_LOGW(TAG, "Disconnected, reason=0x%02X; BLE client will reconnect", param->disconnect.reason);
      reset_();
      status_set_warning();
      break;
    default: break;
  }
}
}  // namespace esphome::grundfos_magna3
