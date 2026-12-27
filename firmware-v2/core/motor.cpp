#include "motor.h"

#include <cmath>

#include "util.h"

namespace srp {

namespace {

constexpr float SQRT3 = 1.7320508f;
// Share of the linear SVPWM range in use. It keeps the low-side switches on for
// at least 5% of each period, which is when the shunts are sampled.
constexpr float MODULATION_MAX = 0.90f;

constexpr uint32_t ms(float x) { return static_cast<uint32_t>(x * PWM_HZ / 1000.0f); }

// Amplifiers settle after the driver chip is configured, then average.
constexpr uint32_t OFFSET_SETTLE = ms(20);
constexpr uint32_t OFFSET_SAMPLES = 4096;
constexpr float OFFSET_LIMIT_A = 5.0f;

constexpr float CURRENT_SENSE_RANGE_A = 35.0f;

// Alignment: hold at 0, sweep 90 electrical degrees, hold.
constexpr uint32_t ALIGN_RAMP = ms(300);
constexpr uint32_t ALIGN_HOLD = ms(300);
constexpr uint32_t ALIGN_SWEEP = ms(400);
constexpr uint32_t ALIGN_END = ALIGN_RAMP + ALIGN_HOLD + ALIGN_SWEEP + ALIGN_HOLD;
constexpr int ALIGN_TRIES = 3;
constexpr uint32_t ALIGN_PAUSE = ms(1000);

constexpr uint32_t CAL_R_STEP = ms(1500);
constexpr uint32_t CAL_R_AVERAGE = ms(300);
constexpr uint32_t CAL_L_TICKS = ms(400);
constexpr uint32_t CAL_L_HALF = 8;               // periods at each polarity
constexpr float CAL_L_VOLTS = 3.0f;
constexpr float SCAN_REV_PER_S = 2.0f;           // electrical
constexpr uint32_t SCAN_RAMP = ms(500);

// Observer for the encoder speed. 300 rad/s smooths single counts and still
// follows the wheel well above what a driver can do.
constexpr float PLL_BW = 300.0f;

}  // namespace

void Motor::set_calibration(const MotorCalibration& cal) {
  cal_ = cal;
  aligned_ = false;
}

void Motor::clear_faults() {
  if (faults_ & (FAULT_ENCODER | FAULT_ALIGNMENT)) {
    aligned_ = false;
    index_found_ = false;
  }
  align_tries_ = 0;
  index_misses_ = 0;
  faults_ = 0;
}

void Motor::enter(Phase phase) {
  phase_ = phase;
  ticks_ = 0;
  id_int_ = iq_int_ = 0.0f;
}

void Motor::fail(uint32_t fault) {
  faults_ = faults_ | fault;
  enter(Phase::Idle);
}

float Motor::elec_angle(int32_t count) const {
  // Reduce to one mechanical turn in integers first: a float cannot hold a
  // large count times the pole pairs without losing the angle.
  const int32_t within = count % cfg_.encoder_cpr;
  return wrap_pi(cal_.direction * TWO_PI_F * cfg_.pole_pairs * within / cfg_.encoder_cpr +
                 offset_);
}

void Motor::track_encoder(const MotorInput& in) {
  count_ = in.count;
  if (!pll_started_) {
    pll_started_ = true;
    pll_count_ = in.count;
  }
  pll_frac_ += pll_speed_ * PWM_DT;
  const float error = static_cast<float>(in.count - pll_count_) - pll_frac_;
  pll_frac_ += error * (2.0f * PLL_BW * PWM_DT);
  pll_speed_ = pll_speed_ + error * (PLL_BW * PLL_BW * PWM_DT);
  const auto whole = static_cast<int32_t>(pll_frac_);
  pll_count_ += whole;
  pll_frac_ -= static_cast<float>(whole);

  if (in.index_event) on_index(in.index_count);
}

void Motor::on_index(int32_t at) {
  if (!index_found_) {
    index_found_ = true;
    index_ref_ = at;
    index_misses_ = 0;
    if (aligned_ && cal_.valid) {
      // The calibrated offset beats the start-up alignment, which friction and
      // cogging can pull off by several degrees.
      const float from_alignment = offset_;
      offset_ = 0.0f;
      offset_ = wrap_pi(cal_.elec_offset - elec_angle(at));
      if (std::fabs(wrap_pi(offset_ - from_alignment)) > PI_F / 3.0f) fail(FAULT_ENCODER);
    }
    return;
  }
  // Every later passage must fall on a whole number of turns. One stray pulse
  // is noise; two in a row mean counts were lost.
  int32_t rest = (at - index_ref_) % cfg_.encoder_cpr;
  if (rest > cfg_.encoder_cpr / 2) rest -= cfg_.encoder_cpr;
  if (rest < -cfg_.encoder_cpr / 2) rest += cfg_.encoder_cpr;
  const int32_t tolerance = cfg_.encoder_cpr / 256 + 1;
  if (rest > tolerance || rest < -tolerance) {
    if (++index_misses_ >= 2) fail(FAULT_ENCODER);
  } else {
    index_misses_ = 0;
  }
}

void Motor::apply_voltage(float theta, float vd, float vq, MotorOutput& out) {
  const float s = std::sin(theta), c = std::cos(theta);
  const float va = (vd * c - vq * s) / vbus_;
  const float vbeta = (vd * s + vq * c) / vbus_;
  const float a = va;
  const float b = -0.5f * va + 0.5f * SQRT3 * vbeta;
  const float d = -0.5f * va - 0.5f * SQRT3 * vbeta;
  const float hi = std::fmax(a, std::fmax(b, d));
  const float lo = std::fmin(a, std::fmin(b, d));
  const float shift = 0.5f - 0.5f * (hi + lo);
  out.enable = true;
  out.duty[0] = clampf(a + shift, 0.0f, 0.95f);
  out.duty[1] = clampf(b + shift, 0.0f, 0.95f);
  out.duty[2] = clampf(d + shift, 0.0f, 0.95f);
}

void Motor::current_loop(float theta, float id_ref, float iq_ref, MotorOutput& out) {
  const float s = std::sin(theta), c = std::cos(theta);
  const float id = c * i_alpha_ + s * i_beta_;
  const float iq = -s * i_alpha_ + c * i_beta_;
  iq_filtered_ += (iq - iq_filtered_) * 0.02f;

  const float kp = cfg_.bandwidth * cal_.inductance;
  const float ki = cfg_.bandwidth * cal_.resistance * PWM_DT;
  const float ed = id_ref - id, eq = iq_ref - iq;
  float vd = kp * ed + id_int_, vq = kp * eq + iq_int_;
  const float limit = MODULATION_MAX * vbus_ / SQRT3;
  const float mag = std::sqrt(vd * vd + vq * vq);
  if (mag > limit) {
    // Saturated: scale the vector and bleed the integrators so they do not wind up.
    vd *= limit / mag;
    vq *= limit / mag;
    id_int_ *= 0.99f;
    iq_int_ *= 0.99f;
  } else {
    id_int_ += ki * ed;
    iq_int_ += ki * eq;
  }
  apply_voltage(theta, vd, vq, out);
}

MotorOutput Motor::step(const MotorInput& in) {
  MotorOutput out{false, {0.5f, 0.5f, 0.5f}, 0.0f};

  track_encoder(in);

  vbus_ = in.vbus;
  vbus_filtered_ = vbus_filtered_ + (in.vbus - vbus_filtered_) * 0.01f;
  out.brake_duty = clampf(
      (in.vbus - cfg_.brake_from_v) / std::fmax(cfg_.brake_full_v - cfg_.brake_from_v, 0.1f),
      0.0f, 0.95f);

  const float ib = in.ib - ib_offset_, ic = in.ic - ic_offset_;
  const float ia = -ib - ic;
  i_alpha_ = ia;
  i_beta_ = (ib - ic) / SQRT3;

  if (in.vbus > cfg_.vbus_max) fail(FAULT_OVERVOLTAGE);
  // A few ms of tolerance: load steps dip the supply for an instant.
  undervoltage_ticks_ = in.vbus < cfg_.vbus_min ? undervoltage_ticks_ + 1 : 0;
  if (undervoltage_ticks_ > ms(5)) {
    undervoltage_ticks_ = ms(5);
    fail(FAULT_UNDERVOLTAGE);
  } else if (undervoltage_ticks_ == 0) {
    faults_ = faults_ & ~static_cast<uint32_t>(FAULT_UNDERVOLTAGE);
  }
  // The driver also complains when its supply goes away: call that by its name.
  if (in.driver_fault && phase_ != Phase::Idle)
    fail(in.vbus < cfg_.vbus_min ? FAULT_UNDERVOLTAGE : FAULT_DRIVER);

  const bool switching = phase_ != Phase::Idle && phase_ != Phase::Offsets;
  if (switching) {
    const float trip =
        std::fmin(1.5f * std::fmax(cfg_.current_limit, cfg_.cal_current) + 3.0f,
                  CURRENT_SENSE_RANGE_A);
    const bool over = std::fabs(ia) > trip || std::fabs(ib) > trip || std::fabs(ic) > trip;
    overcurrent_ticks_ = over ? overcurrent_ticks_ + 1 : 0;
    if (overcurrent_ticks_ >= 2) fail(FAULT_OVERCURRENT);
  }

  if (faults_ != 0) {
    if (mode_ == Mode::Calibrate) mode_ = Mode::Off;
    return out;
  }
  if (mode_ == Mode::Off && phase_ != Phase::Idle) enter(Phase::Idle);
  if (mode_ == Mode::Run && phase_ > Phase::Run) enter(Phase::Idle);
  if (mode_ == Mode::Calibrate && (phase_ == Phase::Run || phase_ == Phase::Align))
    enter(Phase::Idle);

  switch (phase_) {
    case Phase::Idle:
      iq_filtered_ = 0.0f;
      if (mode_ == Mode::Run && !cal_.valid) break;
      if (mode_ != Mode::Off) {
        cal_done_ = false;
        progress_ = 0.0f;
        cal_sum_ = cal_acc_ = 0.0f;
        enter(Phase::Offsets);
      }
      break;

    case Phase::Offsets:
      // The switches are still off here, so the true current is zero.
      if (ticks_ >= OFFSET_SETTLE) {
        cal_sum_ += in.ib;
        cal_acc_ += in.ic;
      }
      if (++ticks_ >= OFFSET_SETTLE + OFFSET_SAMPLES) {
        ib_offset_ = cal_sum_ / OFFSET_SAMPLES;
        ic_offset_ = cal_acc_ / OFFSET_SAMPLES;
        if (std::fabs(ib_offset_) > OFFSET_LIMIT_A || std::fabs(ic_offset_) > OFFSET_LIMIT_A) {
          fail(FAULT_DRIVER);
          break;
        }
        if (mode_ == Mode::Calibrate) {
          cal_v_ = cal_v_half_ = cal_acc_ = 0.0f;
          cal_n_ = 0;
          aligned_ = false;
          index_found_ = false;
          enter(Phase::CalR);
        } else {
          enter(aligned_ ? Phase::Run : Phase::Align);
        }
      }
      break;

    case Phase::Align: step_align(out); break;
    case Phase::Run: step_run(out); break;
    case Phase::CalR: step_cal_r(out); break;
    case Phase::CalL: step_cal_l(out); break;
    case Phase::CalForward:
    case Phase::CalBackward: step_cal_scan(out); break;
  }
  return out;
}

void Motor::step_run(MotorOutput& out) {
  // Until the index confirms the angle, run at half current.
  const float limit = index_found_ ? cfg_.current_limit : 0.5f * cfg_.current_limit;
  const float iq = clampf(iq_ref_, -limit, limit);
  // Positive current must push towards positive counts whatever the wiring.
  current_loop(elec_angle(count_), 0.0f, cal_.direction * iq, out);
}

void Motor::step_align(MotorOutput& out) {
  const uint32_t t = ticks_++;
  if (t < ALIGN_END) {
    const float current = cfg_.cal_current * std::fmin(1.0f, float(t) / ALIGN_RAMP);
    float theta = 0.0f;
    if (t == ALIGN_RAMP + ALIGN_HOLD) align_start_ = count_;
    if (t > ALIGN_RAMP + ALIGN_HOLD)
      theta = 0.5f * PI_F * std::fmin(1.0f, float(t - ALIGN_RAMP - ALIGN_HOLD) / ALIGN_SWEEP);
    current_loop(theta, current, 0.0f, out);
    return;
  }
  if (t == ALIGN_END) {
    // The rotor must have followed the sweep. If somebody holds the wheel it
    // has not, and a wrong angle here could make the torque act backwards.
    const float expected =
        cal_.direction * cfg_.encoder_cpr / (4.0f * cfg_.pole_pairs);
    const float ratio = static_cast<float>(count_ - align_start_) / expected;
    if (ratio > 0.65f && ratio < 1.35f) {
      offset_ = 0.0f;
      offset_ = wrap_pi(0.5f * PI_F - elec_angle(count_));
      aligned_ = true;
      align_tries_ = 0;
      const bool had_index = index_found_;
      index_found_ = false;
      if (had_index) on_index(index_ref_);
      if (faults_ == 0) enter(Phase::Run);
      return;
    }
    if (++align_tries_ >= ALIGN_TRIES) fail(FAULT_ALIGNMENT);
    return;
  }
  // Failed: rest with the switches off, then try again.
  if (t > ALIGN_END + ALIGN_PAUSE) enter(Phase::Align);
}

void Motor::step_cal_r(MotorOutput& out) {
  // Two current levels, so that the dead time of the bridge (a constant
  // voltage error) cancels out of R = dV / dI.
  const bool second = ticks_ >= CAL_R_STEP;
  const float target = second ? cfg_.cal_current : 0.5f * cfg_.cal_current;
  cal_v_ += (target - i_alpha_) * (4.0f * PWM_DT);
  const float limit = 0.25f * vbus_;
  if (cal_v_ > limit || cal_v_ < -0.5f) {
    fail(FAULT_CALIBRATION);  // open phase, or current sensed with the wrong sign
    return;
  }
  const uint32_t within = second ? ticks_ - CAL_R_STEP : ticks_;
  if (within == CAL_R_STEP - CAL_R_AVERAGE) cal_acc_ = cal_sum_ = 0.0f;
  if (within >= CAL_R_STEP - CAL_R_AVERAGE) {
    cal_acc_ += cal_v_ / CAL_R_AVERAGE;
    cal_sum_ += i_alpha_ / CAL_R_AVERAGE;
  }
  apply_voltage(0.0f, cal_v_, 0.0f, out);
  ++ticks_;
  progress_ = 0.1f * ticks_ / (2.0f * CAL_R_STEP);
  if (ticks_ == CAL_R_STEP) {
    cal_v_half_ = cal_acc_;
    cal_prev_ = cal_sum_;
  } else if (ticks_ == 2 * CAL_R_STEP) {
    const float di = cal_sum_ - cal_prev_;
    const float r = (cal_acc_ - cal_v_half_) / di;
    if (!(std::fabs(di - 0.5f * cfg_.cal_current) < 0.15f * cfg_.cal_current) ||
        !(r > 0.01f && r < 5.0f)) {
      fail(FAULT_CALIBRATION);
      return;
    }
    cal_.resistance = r;
    cal_acc_ = 0.0f;
    cal_n_ = 0;
    enter(Phase::CalL);
  }
}

void Motor::step_cal_l(MotorOutput& out) {
  // Square wave; the slope is read away from the edges, where the one-period
  // delay between computing a voltage and seeing its effect does not matter.
  const uint32_t pos = ticks_ % (2 * CAL_L_HALF);
  const bool positive = pos < CAL_L_HALF;
  const uint32_t within = pos % CAL_L_HALF;
  if (within >= 4) {
    cal_acc_ += (positive ? 1.0f : -1.0f) * (i_alpha_ - cal_prev_);
    ++cal_n_;
  }
  cal_prev_ = i_alpha_;
  apply_voltage(0.0f, positive ? CAL_L_VOLTS : -CAL_L_VOLTS, 0.0f, out);
  progress_ = 0.1f;
  if (++ticks_ >= CAL_L_TICKS) {
    const float l = CAL_L_VOLTS * PWM_DT * cal_n_ / cal_acc_;
    if (!(l > 10e-6f && l < 20e-3f)) {
      fail(FAULT_CALIBRATION);
      return;
    }
    cal_.inductance = l;
    cal_sin_ = cal_cos_ = 0.0f;
    enter(Phase::CalForward);
  }
}

void Motor::step_cal_scan(MotorOutput& out) {
  // Drag the rotor one electrical turn of lead-in plus one full mechanical
  // turn, then the same way back. Averaging both directions cancels friction;
  // a full turn cancels cogging and encoder eccentricity.
  const bool forward = phase_ == Phase::CalForward;
  const float turns_total = static_cast<float>(cfg_.pole_pairs + 1);
  const auto scan_ticks = static_cast<uint32_t>(turns_total / SCAN_REV_PER_S * PWM_HZ);
  const uint32_t ramp = forward ? SCAN_RAMP : 0;
  const uint32_t t = ticks_++;

  const float current = cfg_.cal_current * (forward ? std::fmin(1.0f, float(t) / SCAN_RAMP) : 1.0f);
  const float turns = t < ramp ? 0.0f : SCAN_REV_PER_S * (t - ramp) * PWM_DT;
  const float swept = turns - std::floor(turns);  // whole turns do not change the angle
  const float theta = wrap_pi((forward ? swept : -swept) * TWO_PI_F);
  current_loop(theta, current, 0.0f, out);
  progress_ = (forward ? 0.1f : 0.55f) + 0.45f * std::fmin(1.0f, turns / turns_total);

  const auto lead_ticks = static_cast<uint32_t>(PWM_HZ / SCAN_REV_PER_S);
  if (t == ramp + lead_ticks) {
    if (forward) cal_.direction = count_ >= scan_start_ ? 1.0f : -1.0f;
    scan_start_ = count_;
  }
  if (t == 0 && forward) scan_start_ = count_;
  if (t > ramp + lead_ticks) {
    offset_ = 0.0f;
    const float diff = theta - elec_angle(count_);
    cal_sin_ += std::sin(diff) * 1e-3f;
    cal_cos_ += std::cos(diff) * 1e-3f;
  }
  if (t < ramp + scan_ticks) return;

  // One mechanical turn after the lead-in must be exactly encoder_cpr counts.
  const float expected = (forward ? 1.0f : -1.0f) * cal_.direction * cfg_.encoder_cpr;
  const float ratio = static_cast<float>(count_ - scan_start_) / expected;
  if (!(ratio > 0.97f && ratio < 1.03f)) {
    fail(FAULT_CALIBRATION);  // wrong pole pairs, wrong encoder resolution, or blocked
    return;
  }
  if (forward) {
    enter(Phase::CalBackward);
    return;
  }
  if (!index_found_) {
    fail(FAULT_CALIBRATION);  // a whole turn without an index pulse
    return;
  }
  offset_ = std::atan2(cal_sin_, cal_cos_);
  cal_.elec_offset = elec_angle(index_ref_);
  cal_.valid = true;
  aligned_ = true;
  progress_ = 1.0f;
  cal_done_ = true;
  mode_ = Mode::Off;
  enter(Phase::Idle);
}

}  // namespace srp
