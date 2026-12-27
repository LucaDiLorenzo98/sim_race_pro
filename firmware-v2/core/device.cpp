#include "device.h"

#include <cstring>

namespace srp {

namespace {

constexpr float CONTROL_DT = 0.001f;
constexpr int WHEEL_LOST_AFTER = 20;     // failed reads in a row, at 1 kHz
constexpr int WHEEL_BACK_AFTER = 100;    // good reads in a row
constexpr float CENTER_MAX_SPEED = 30.0f;
constexpr uint32_t MOTOR_STOP_MS = 20;

template <typename T>
bool payload(const Frame& f, T& out) {
  // Longer payloads are fine: a newer configurator may know more fields.
  if (f.len < sizeof(T) || f.len > PAYLOAD_SIZE) return false;
  std::memcpy(&out, f.payload, sizeof(T));
  return true;
}

template <typename T>
void answer(Frame& f, const T& data) {
  static_assert(sizeof(T) <= PAYLOAD_SIZE);
  std::memcpy(f.payload, &data, sizeof(T));
  f.len = sizeof(T);
}

int16_t to_i16(float x) { return static_cast<int16_t>(clampf(x, -32767.0f, 32767.0f)); }

}  // namespace

void Device::begin() {
  if (!platform_.load(params_)) {
    params_.set_defaults(false);
    faults_ |= FAULT_FLASH;
  }
  configure_motor();
  motor_.set_calibration(stored_calibration());
}

MotorCalibration Device::stored_calibration() const {
  MotorCalibration cal;
  cal.valid = params_.f(P_cal_valid) > 0.5f;
  cal.direction = params_.f(P_cal_direction) < 0.0f ? -1.0f : 1.0f;
  cal.elec_offset = params_.f(P_cal_elec_offset);
  cal.resistance = params_.f(P_cal_resistance);
  cal.inductance = params_.f(P_cal_inductance);
  return cal;
}

void Device::configure_motor() {
  MotorConfig c;
  c.pole_pairs = params_.i(P_motor_pole_pairs);
  c.encoder_cpr = params_.i(P_motor_encoder_cpr);
  c.current_limit = params_.f(P_motor_current_limit);
  c.cal_current = params_.f(P_motor_cal_current);
  c.bandwidth = params_.f(P_motor_bandwidth);
  c.vbus_min = params_.f(P_motor_vbus_min);
  c.vbus_max = params_.f(P_motor_vbus_max);
  c.brake_from_v = params_.f(P_motor_brake_from_v);
  c.brake_full_v = params_.f(P_motor_brake_full_v);
  motor_.configure(c);
}

// ---------------------------------------------------------------------------
// 1 kHz
// ---------------------------------------------------------------------------

void Device::update_angle() {
  const auto cpr = static_cast<float>(params_.i(P_motor_encoder_cpr));
  const float side = params_.i(P_steer_invert) ? -1.0f : 1.0f;
  const int32_t count = motor_.count();
  if (!zero_set_) {
    zero_set_ = true;
    zero_count_ = count;
  }
  if (motor_.index_found() && !zero_from_index_) {
    // Now the position within the turn is known. Of all the possible centres,
    // one turn apart, take the one nearest to the wheel at power-on.
    zero_from_index_ = true;
    const auto turn = params_.i(P_motor_encoder_cpr);
    const auto from_index = static_cast<int32_t>(side * params_.f(P_cal_center_deg) / 360.0f * cpr);
    int32_t zero = motor_.index_count() + from_index;
    while (zero - zero_count_ > turn / 2) zero -= turn;
    while (zero - zero_count_ < -turn / 2) zero += turn;
    zero_count_ = zero;
    torque_law_.restart();  // the angle may jump: fade the forces in again
  }
  if (!motor_.index_found()) zero_from_index_ = false;

  angle_ = side * static_cast<float>(count - zero_count_) * 360.0f / cpr;
  const float speed = side * motor_.counts_per_s() * 360.0f / cpr;
  accel_ = accel_filter_.step((speed - speed_) / CONTROL_DT, 30.0f, CONTROL_DT);
  speed_ = speed;
}

void Device::set_center(int32_t count) {
  zero_count_ = count;
  if (motor_.index_found()) {
    const auto cpr = static_cast<float>(params_.i(P_motor_encoder_cpr));
    const float side = params_.i(P_steer_invert) ? -1.0f : 1.0f;
    const float deg = side * static_cast<float>(count - motor_.index_count()) * 360.0f / cpr;
    params_.put_f(P_cal_center_deg, 180.0f / PI_F * wrap_pi(deg * PI_F / 180.0f));
    zero_from_index_ = true;
  }
  torque_law_.restart();
}

void Device::update_state(const ControlInput& in) {
  temp_c_ += (in.temp_c - temp_c_) * 0.01f;
  hot_ms_ = temp_c_ > params_.f(P_motor_temp_max) ? hot_ms_ + 1 : 0;
  if (hot_ms_ > 200) faults_ |= FAULT_OVERTEMP;
  // 20 ms above the limit: long enough to ignore a knock, short enough for a runaway.
  fast_ms_ = motor_active_ && std::fabs(speed_) > params_.f(P_motor_overspeed_dps) ? fast_ms_ + 1 : 0;
  if (fast_ms_ > 20) faults_ |= FAULT_OVERSPEED;
  control_max_us_ = in.last_step_us > control_max_us_ ? in.last_step_us : control_max_us_;
  late_steps_ = in.last_step_us > 900 ? late_steps_ + 1 : 0;
  if (late_steps_ > 5) faults_ |= FAULT_CONTROL_LATE;

  // Losing the settings is reported, but does not by itself stop anything:
  // the defaults have the motor disabled.
  const uint32_t blocking = (faults_ & ~static_cast<uint32_t>(FAULT_FLASH)) | motor_.faults();

  // A supply that disappears under a running motor is the emergency stop.
  // Releasing the button must not start the motor again by itself.
  if ((motor_.faults() & FAULT_UNDERVOLTAGE) &&
      (state_ == State::Active || state_ == State::Aligning || state_ == State::Calibrating))
    user_stop_ = true;

  if (calibrate_ && was_calibrating_ && motor_.calibration_done()) {
    const MotorCalibration& c = motor_.calibration();
    params_.put_f(P_cal_direction, c.direction);
    params_.put_f(P_cal_elec_offset, c.elec_offset);
    params_.put_f(P_cal_resistance, c.resistance);
    params_.put_f(P_cal_inductance, c.inductance);
    params_.put_f(P_cal_valid, 1.0f);
    set_center(calibration_start_);  // the user started with the wheel straight
    calibrate_ = false;
  } else if (calibrate_ && (blocking || user_stop_ || hold_off_ || !in.usb_ready)) {
    calibrate_ = false;
    motor_.request(Motor::Mode::Off);
    restore_calibration_ = true;
  }
  if (restore_calibration_ && motor_.phase() == Motor::Phase::Idle) {
    restore_calibration_ = false;
    motor_.set_calibration(stored_calibration());
  }
  was_calibrating_ = calibrate_;

  const bool wheel_ok = wheel_attached_ || !params_.i(P_motor_require_wheel);
  const bool may_run = params_.i(P_motor_enable) && motor_.calibration().valid && !user_stop_ &&
                       !hold_off_ && !calibrate_ && !restore_calibration_ && wheel_ok && in.usb_ready && in.power_ready && !blocking;

  if (calibrate_) {
    motor_.request(Motor::Mode::Calibrate);
    state_ = State::Calibrating;
  } else if (may_run) {
    motor_.request(Motor::Mode::Run);
    state_ = motor_.running() ? State::Active : State::Aligning;
  } else {
    motor_.request(Motor::Mode::Off);
    state_ = blocking ? State::Fault : State::Disabled;
  }
}

bool Device::telemetry_fresh(uint32_t now_ms) const {
  return telemetry_seen_ && now_ms - telemetry_ms_ <= TELEMETRY_TIMEOUT_MS;
}

void Device::update_vibration(uint32_t now_ms) {
  float a = 0.0f, b = 0.0f;
  if (telemetry_fresh(now_ms) && !(telemetry_.flags & TEL_PAUSED)) {
    a = telemetry_.vib_throttle / 255.0f;
    b = telemetry_.vib_brake / 255.0f;
    if (telemetry_.flags & TEL_TC) a = 1.0f;
    // ABS pulses the pedal at 12.5 Hz, like the real thing.
    if (telemetry_.flags & TEL_ABS) b = (now_ms / 40) % 2 ? 1.0f : 0.0f;
  }
  vibration_[0] = a * params_.f(P_throttle_vibration);
  vibration_[1] = b * params_.f(P_brake_vibration);
  for (int m = 0; m < 2; ++m)
    if (static_cast<int32_t>(vibration_test_until_[m] - now_ms) > 0) vibration_[m] = 1.0f;
}

void Device::control_step(uint32_t now_ms, const ControlInput& in) {
  now_ms_ = now_ms;
  usb_ready_ = in.usb_ready;
  power_ready_ = in.power_ready;
  configure_motor();
  update_angle();
  update_state(in);

  for (int a = 0; a < AXIS_COUNT; ++a) {
    axis_raw_[a] = in.axis_raw[a];
    axis_out_[a] = pedals_[a].step(in.axis_raw[a], params_, a, CONTROL_DT);
  }

  input_ = inputs_.step(now_ms, params_);
  auto event = [&](Action a) { return (input_.events >> (a - ACT_CENTER)) & 1u; };
  if (event(ACT_CENTER)) action(ActionId::Center, 0);
  if (event(ACT_FORCE_UP)) params_.put_f(P_ffb_gain, params_.f(P_ffb_gain) + 0.05f);
  if (event(ACT_FORCE_DOWN)) params_.put_f(P_ffb_gain, params_.f(P_ffb_gain) - 0.05f);
  if (event(ACT_PAGE_NEXT)) params_.put_i(P_display_page, (params_.i(P_display_page) + 1) % PAGE_COUNT);
  if (event(ACT_PAGE_PREV)) params_.put_i(P_display_page, (params_.i(P_display_page) + PAGE_COUNT - 1) % PAGE_COUNT);
  if (event(ACT_TORQUE_TOGGLE)) action(user_stop_ ? ActionId::TorqueOn : ActionId::TorqueOff, 0);

  update_vibration(now_ms);

  const bool active = motor_.running() && state_ == State::Active;
  if (active && !motor_active_) torque_law_.restart();
  motor_active_ = active;
  if (!active) {
    torque_ = 0.0f;
    motor_.set_current(0.0f);
    return;
  }

  GameGains gains;
  gains.constant = params_.f(P_ffb_gain_constant);
  gains.periodic = params_.f(P_ffb_gain_periodic);
  gains.spring = params_.f(P_ffb_gain_spring);
  gains.damper = params_.f(P_ffb_gain_damper);
  gains.friction = params_.f(P_ffb_gain_friction);
  gains.inertia = params_.f(P_ffb_gain_inertia);
  const WheelMotion motion = {
      clampf(angle_ / (0.5f * params_.f(P_steer_range_deg)), -1.0f, 1.0f), speed_, accel_};
  const GameForce game = effects_.compute(
      now_ms, motion, gains, static_cast<uint32_t>(params_.i(P_ffb_game_timeout_ms)));

  float rumble = 0.0f;
  if (telemetry_fresh(now_ms) && telemetry_.rumble && !(telemetry_.flags & TEL_PAUSED)) {
    const float hz = telemetry_.rumble_hz ? telemetry_.rumble_hz : 40.0f;
    const float phase = std::fmod(hz * static_cast<float>(now_ms % 1000) / 1000.0f, 1.0f);
    rumble = 0.1f * telemetry_.rumble / 255.0f * std::sin(TWO_PI_F * phase);
  }

  torque_ = torque_law_.step(game, effects_.active(), angle_, speed_, accel_, rumble, params_,
                             CONTROL_DT);
  const float side = params_.i(P_steer_invert) ? -1.0f : 1.0f;
  motor_.set_current(side * torque_ / params_.f(P_motor_torque_constant));
}

// ---------------------------------------------------------------------------
// Main loop: wheel, games
// ---------------------------------------------------------------------------

void Device::wheel_sample(bool ok, uint32_t raw) {
  Lock lock(platform_);
  if (ok) {
    wheel_misses_ = 0;
    if (!wheel_attached_ && ++wheel_hits_ >= WHEEL_BACK_AFTER) {
      wheel_attached_ = true;
      inputs_.clear();
      display_.invalidate();
      display_refreshes_ = 2;
      display_refresh_ms_ = now_ms_ + 1500;
    }
    if (wheel_attached_) inputs_.sample(raw, now_ms_, params_);
  } else {
    wheel_hits_ = 0;
    if (wheel_attached_ && ++wheel_misses_ >= WHEEL_LOST_AFTER) {
      wheel_attached_ = false;
      inputs_.clear();
    }
  }
}

void Device::on_game_output(uint8_t report_id, const uint8_t* data, size_t len) {
  Lock lock(platform_);
  effects_.on_output(report_id, data, len, now_ms_);
}

void Device::on_game_feature(uint8_t report_id, const uint8_t* data, size_t len) {
  Lock lock(platform_);
  effects_.on_feature(report_id, data, len);
}

size_t Device::get_game_feature(uint8_t report_id, uint8_t* out, size_t max) {
  return effects_.get_feature(report_id, out, max);
}

void Device::on_usb_reset() {
  Lock lock(platform_);
  effects_.reset();
  stream_period_ = 0;
  telemetry_seen_ = false;
}

JoystickReport Device::joystick() {
  Lock lock(platform_);
  JoystickReport r = {};
  float x = clampf(angle_ / (0.5f * params_.f(P_steer_range_deg)), -1.0f, 1.0f);
  const float exponent = params_.f(P_steer_linearity);
  if (exponent != 1.0f) x = signf(x) * std::pow(std::fabs(x), exponent);
  r.steering = to_i16(x * 32767.0f);
  r.throttle = axis_out_[0];
  r.brake = axis_out_[1];
  r.clutch = axis_out_[2];
  r.handbrake = axis_out_[3];
  r.buttons = input_.buttons;
  r.hat = input_.hat;
  return r;
}

PidStateReport Device::pid_state() {
  Lock lock(platform_);
  PidStateReport s = effects_.state();
  if (!motor_active_) s.flags &= static_cast<uint8_t>(~(1u << 4));  // actuator power
  return s;
}

void Device::rev_lights(float out[LED_COUNT]) {
  srp::rev_lights(telemetry_, telemetry_fresh(now_ms_), params_, now_ms_, out);
}

size_t Device::display(char* out, size_t max) {
  // The display starts more slowly than the buttons and drops what it gets in
  // the meantime, so everything is sent again after 1.5 and 5 seconds.
  if (display_refreshes_ > 0 && static_cast<int32_t>(now_ms_ - display_refresh_ms_) >= 0) {
    display_.invalidate();
    display_refresh_ms_ += 3500;
    --display_refreshes_;
  }
  DashStatus s;
  s.angle_deg = angle_;
  s.torque_nm = torque_;
  s.gain_pct = static_cast<int>(params_.f(P_ffb_gain) * 100.0f + 0.5f);
  s.limit_nm = params_.f(P_ffb_torque_limit_nm);
  s.range_deg = params_.f(P_steer_range_deg);
  s.live = telemetry_fresh(now_ms_);
  s.now_ms = now_ms_;
  std::memcpy(s.axis, axis_out_, sizeof(s.axis));
  s.state = state_;
  s.faults = faults();
  return display_.update(telemetry_, telemetry_fresh(now_ms_), s, params_, out, max);
}

// ---------------------------------------------------------------------------
// Configurator
// ---------------------------------------------------------------------------

Status Device::action(ActionId id, uint8_t arg) {
  switch (id) {
    case ActionId::Center:
      if (std::fabs(speed_) > CENTER_MAX_SPEED) return Status::NotAllowedNow;
      set_center(motor_.count());
      return Status::Ok;
    case ActionId::TorqueOff: user_stop_ = true; return Status::Ok;
    case ActionId::TorqueOn: user_stop_ = false; return Status::Ok;
    case ActionId::ClearFaults:
      faults_ = 0;
      late_steps_ = 0;
      control_max_us_ = 0;
      motor_.clear_faults();
      return Status::Ok;
    case ActionId::CalibrateMotor:
      if (state_ == State::Fault || state_ == State::Calibrating || user_stop_ || !usb_ready_ ||
          !power_ready_)
        return Status::NotAllowedNow;
      calibrate_ = true;
      was_calibrating_ = false;
      calibration_start_ = motor_.count();
      motor_.request(Motor::Mode::Off);
      return Status::Ok;
    case ActionId::AbortCalibration:
      // Torque stays off afterwards: an aborted calibration must not end with
      // the motor starting again.
      if (calibrate_) user_stop_ = true;
      return Status::Ok;
    case ActionId::PedalRestStore:
    case ActionId::PedalFullStore: {
      if (arg >= AXIS_COUNT) return Status::OutOfRange;
      const int base = P_throttle_raw_min + arg * PEDAL_STRIDE;
      params_.put_f(base + (id == ActionId::PedalFullStore ? 1 : 0), pedals_[arg].filtered());
      return Status::Ok;
    }
    case ActionId::TestVibration:
      if (arg > 1) return Status::OutOfRange;
      vibration_test_until_[arg] = now_ms_ + 1000;
      return Status::Ok;
    case ActionId::Reboot:
    case ActionId::RebootDfu:
      hold_off_ = true;
      platform_.reboot(id == ActionId::RebootDfu);
      return Status::Ok;
  }
  return Status::OutOfRange;
}

Status Device::param_set(const Frame& in, Frame& out) {
  const size_t n = in.len / sizeof(ParamEntry);
  if (n == 0 || in.len % sizeof(ParamEntry) != 0) return Status::BadLength;
  ParamEntry entries[PARAM_VALUES_PER_FRAME];
  std::memcpy(entries, in.payload, in.len);
  int index[PARAM_VALUES_PER_FRAME];
  for (size_t k = 0; k < n; ++k) {
    index[k] = Params::find(entries[k].id);
    const Status s =
        index[k] < 0 ? Status::UnknownParam : Params::check(index[k], entries[k].value);
    if (s != Status::Ok) {
      answer(out, ParamError{entries[k].id});
      return s;
    }
    // These change what a calibration means, so not while the motor is moving.
    const bool motor_shape = index[k] == P_motor_pole_pairs || index[k] == P_motor_encoder_cpr;
    if (motor_shape && motor_.phase() != Motor::Phase::Idle) {
      answer(out, ParamError{entries[k].id});
      return Status::NotAllowedNow;
    }
  }
  Lock lock(platform_);
  for (size_t k = 0; k < n; ++k) {
    const bool changed = params_.raw(index[k]).i != entries[k].value.i;
    if (!changed) continue;
    params_.put(index[k], entries[k].value);
    if (index[k] == P_motor_pole_pairs || index[k] == P_motor_encoder_cpr) {
      params_.put_f(P_cal_valid, 0.0f);
      motor_.set_calibration(MotorCalibration{});
    }
    if (index[k] == P_steer_invert) zero_from_index_ = false;
  }
  return Status::Ok;
}

bool Device::stop_motor() {
  {
    Lock lock(platform_);
    hold_off_ = true;
  }
  // Two control steps are enough for the motor to be off; wait for proof.
  const uint32_t start = platform_.millis();
  while (motor_.phase() != Motor::Phase::Idle && platform_.millis() - start < MOTOR_STOP_MS) {
  }
  return motor_.phase() == Motor::Phase::Idle;
}

void Device::release_motor() {
  Lock lock(platform_);
  hold_off_ = false;
}

Status Device::save() {
  Status result = Status::NotAllowedNow;
  if (stop_motor()) {
    result = platform_.store(params_) ? Status::Ok : Status::FlashError;
    if (result == Status::Ok) params_.mark_saved();
  }
  release_motor();
  return result;
}

Status Device::replace_params(bool from_flash) {
  Params fresh = params_;
  if (!from_flash) {
    fresh.set_defaults(true);
  } else if (!platform_.load(fresh)) {
    return Status::FlashError;
  }
  const bool stopped = stop_motor();
  if (stopped) {
    Lock lock(platform_);
    const bool other_motor = fresh.i(P_motor_pole_pairs) != params_.i(P_motor_pole_pairs) ||
                             fresh.i(P_motor_encoder_cpr) != params_.i(P_motor_encoder_cpr);
    // Defaults keep the calibration, unless it was made for another encoder or motor.
    if (!from_flash && other_motor) fresh.put_f(P_cal_valid, 0.0f);
    params_ = fresh;
    configure_motor();
    motor_.set_calibration(stored_calibration());
    zero_from_index_ = false;
  }
  release_motor();
  return stopped ? Status::Ok : Status::NotAllowedNow;
}

bool Device::on_config_frame(const Frame& in, Frame& out) {
  std::memset(&out, 0, sizeof(out));
  out.cmd = in.cmd | REPLY;
  out.seq = in.seq;
  auto done = [&](Status s) {
    out.status = static_cast<uint8_t>(s);
    return true;
  };
  if (in.len > PAYLOAD_SIZE) return done(Status::BadLength);

  switch (static_cast<Cmd>(in.cmd)) {
    case Cmd::Hello: {
      HelloReply r = {};
      r.protocol_major = PROTOCOL_MAJOR;
      r.protocol_minor = PROTOCOL_MINOR;
      r.fw_major = FW_MAJOR;
      r.fw_minor = FW_MINOR;
      r.fw_patch = FW_PATCH;
      r.board = 1;
      r.param_count = PARAM_COUNT;
      platform_.unique_id(r.uid);
      r.input_count = IN_COUNT;
      r.axis_count = AXIS_COUNT;
      r.led_count = LED_COUNT;
      r.page_count = PAGE_COUNT;
      std::strncpy(r.name, "SIM Race PRO 2", sizeof(r.name) - 1);
      answer(out, r);
      return done(Status::Ok);
    }
    case Cmd::ParamGet: {
      ParamGetRequest r;
      if (!payload(in, r) || r.count == 0 || r.count > PARAM_VALUES_PER_FRAME)
        return done(Status::BadLength);
      ParamEntry entries[PARAM_VALUES_PER_FRAME];
      size_t n = 0;
      for (int k = Params::lower_bound(r.id); k < PARAM_COUNT && n < r.count; ++k)
        entries[n++] = {PARAM_TABLE[k].id, params_.raw(k)};
      std::memcpy(out.payload, entries, n * sizeof(ParamEntry));
      out.len = static_cast<uint8_t>(n * sizeof(ParamEntry));
      return done(Status::Ok);
    }
    case Cmd::ParamSet: return done(param_set(in, out));
    case Cmd::ParamInfo: {
      ParamInfoRequest r;
      if (!payload(in, r)) return done(Status::BadLength);
      if (r.index >= PARAM_COUNT) return done(Status::UnknownParam);
      const ParamDef& d = PARAM_TABLE[r.index];
      ParamInfoReply info = {};
      info.index = r.index;
      info.id = d.id;
      info.type = d.type;
      info.read_only = d.read_only;
      info.min = d.min;
      info.max = d.max;
      info.def = d.def;
      std::strncpy(info.name, d.name, sizeof(info.name) - 1);
      answer(out, info);
      return done(Status::Ok);
    }
    case Cmd::Save:
      if (state_ == State::Calibrating) return done(Status::NotAllowedNow);
      return done(save());
    case Cmd::Reload:
    case Cmd::Defaults:
      if (state_ == State::Calibrating) return done(Status::NotAllowedNow);
      return done(replace_params(static_cast<Cmd>(in.cmd) == Cmd::Reload));
    case Cmd::Stream: {
      StreamRequest r;
      if (!payload(in, r)) return done(Status::BadLength);
      if (r.period_ms != 0 && (r.period_ms < 5 || r.period_ms > 1000))
        return done(Status::OutOfRange);
      stream_period_ = r.period_ms;
      stream_last_ = platform_.millis();
      return done(Status::Ok);
    }
    case Cmd::Telemetry: {
      Telemetry t = {};
      if (in.len < TELEMETRY_SIZE_1_0 || in.len > PAYLOAD_SIZE) return false;
      std::memcpy(&t, in.payload, in.len < sizeof(t) ? in.len : sizeof(t));
      Lock lock(platform_);
      telemetry_ = t;
      telemetry_seen_ = true;
      telemetry_ms_ = now_ms_;
      return false;
    }
    case Cmd::Action: {
      ActionRequest r;
      if (!payload(in, r)) return done(Status::BadLength);
      Lock lock(platform_);
      return done(action(r.action, r.arg));
    }
    case Cmd::Live: break;
  }
  return done(Status::UnknownCommand);
}

bool Device::poll_live(Frame& out) {
  if (stream_period_ == 0) return false;
  const uint32_t now = platform_.millis();
  if (now - stream_last_ < stream_period_) return false;
  stream_last_ += stream_period_;
  if (now - stream_last_ > 1000) stream_last_ = now;  // was blocked for long: do not catch up

  Live l = {};
  {
    Lock lock(platform_);
    l.time_ms = now;
    l.angle_cdeg = static_cast<int32_t>(angle_ * 100.0f);
    l.speed_dps = to_i16(speed_);
    l.torque_mnm = to_i16(torque_ * 1000.0f);
    const float side = params_.i(P_steer_invert) ? -1.0f : 1.0f;
    const float current = side * motor_.iq();
    l.torque_meas_mnm = to_i16(current * params_.f(P_motor_torque_constant) * 1000.0f);
    l.current_ca = to_i16(current * 100.0f);
    l.vbus_cv = static_cast<uint16_t>(clampf(motor_.vbus() * 100.0f, 0.0f, 65535.0f));
    l.temp_c = static_cast<int8_t>(clampf(temp_c_, -127.0f, 127.0f));
    l.state = state_;
    l.faults = faults();
    std::memcpy(l.axis_raw, axis_raw_, sizeof(l.axis_raw));
    std::memcpy(l.axis_out, axis_out_, sizeof(l.axis_out));
    l.inputs = input_.physical;
    l.buttons = input_.buttons;
    for (int e = 0; e < 3; ++e) l.encoder[e] = inputs_.detents(e);
    l.flags = static_cast<uint8_t>(
        (wheel_attached_ ? LIVE_WHEEL_ATTACHED : 0) | (motor_active_ ? LIVE_MOTOR_ACTIVE : 0) |
        (motor_.index_found() ? LIVE_INDEX_FOUND : 0) | (effects_.active() ? LIVE_GAME_FORCES : 0) |
        (params_.dirty() ? LIVE_UNSAVED : 0) | (user_stop_ ? LIVE_USER_STOP : 0));
    l.page = static_cast<uint8_t>(params_.i(P_display_page));
    l.cal_progress = static_cast<uint8_t>(state_ == State::Calibrating ? motor_.progress() * 100.0f : 0.0f);
    l.gain_pct = static_cast<uint8_t>(params_.f(P_ffb_gain) * 100.0f + 0.5f);
    l.control_max_us = static_cast<uint16_t>(control_max_us_ > 65535 ? 65535 : control_max_us_);
  }
  std::memset(&out, 0, sizeof(out));
  out.cmd = static_cast<uint8_t>(Cmd::Live) | REPLY;
  out.seq = stream_seq_++;
  answer(out, l);
  return true;
}

}  // namespace srp
