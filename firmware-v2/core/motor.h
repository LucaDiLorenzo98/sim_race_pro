// Motor control, called once per PWM period (20 kHz) with the measured phase
// currents. Knows nothing about registers: the board feeds MotorInput and
// applies MotorOutput, and the host tests do the same with a simulated motor.
#pragma once
#include "protocol.h"

namespace srp {

constexpr float PWM_HZ = 20000.0f;
constexpr float PWM_DT = 1.0f / PWM_HZ;

struct MotorConfig {
  int pole_pairs = 15;
  int encoder_cpr = 4096;
  float current_limit = 8.0f;
  float cal_current = 4.0f;
  float bandwidth = 1000.0f;
  float vbus_min = 18.0f, vbus_max = 30.0f;
  float brake_from_v = 26.0f, brake_full_v = 28.0f;
};

struct MotorCalibration {
  bool valid = false;
  float direction = 1.0f;    // sign of encoder counts against electrical angle
  float elec_offset = 0.0f;  // electrical angle at the encoder index
  float resistance = 0.0f;
  float inductance = 0.0f;
};

struct MotorInput {
  float ib, ic;          // A, before offset removal
  float vbus;            // V
  int32_t count;         // encoder, free running
  bool index_event;      // the index passed since the last call
  int32_t index_count;   // count latched at that moment
  bool driver_fault;
};

struct MotorOutput {
  bool enable;           // false = all six switches off
  float duty[3];         // high-side on time, 0..1
  float brake_duty;      // brake resistor, 0..0.95
};

class Motor {
 public:
  enum class Mode : uint8_t { Off, Run, Calibrate };
  enum class Phase : uint8_t { Idle, Offsets, Align, Run, CalR, CalL, CalForward, CalBackward };

  // Only while phase() is Idle or Run; single floats, safe against the fast interrupt.
  void configure(const MotorConfig& cfg) { cfg_ = cfg; }
  void set_calibration(const MotorCalibration& cal);

  void request(Mode mode) { mode_ = mode; }
  void set_current(float iq) { iq_ref_ = iq; }
  void clear_faults();

  MotorOutput step(const MotorInput& in);

  Mode mode() const { return mode_; }
  Phase phase() const { return phase_; }
  bool running() const { return phase_ == Phase::Run; }
  uint32_t faults() const { return faults_; }
  float iq() const { return cal_.direction * iq_filtered_; }  // + pushes towards + counts
  float vbus() const { return vbus_filtered_; }
  bool aligned() const { return aligned_; }

  // Position in encoder counts and speed in counts/s, signs as the encoder gives them.
  int32_t count() const { return count_; }
  float counts_per_s() const { return pll_speed_; }
  bool index_found() const { return index_found_; }
  int32_t index_count() const { return index_ref_; }

  float progress() const { return progress_; }                // calibration, 0..1
  bool calibration_done() const { return cal_done_; }
  const MotorCalibration& calibration() const { return cal_; }

 private:
  void track_encoder(const MotorInput& in);
  void enter(Phase phase);
  void fail(uint32_t fault);
  float elec_angle(int32_t count) const;
  void current_loop(float theta, float id_ref, float iq_ref, MotorOutput& out);
  void apply_voltage(float theta, float vd, float vq, MotorOutput& out);
  void step_align(MotorOutput& out);
  void step_run(MotorOutput& out);
  void step_cal_r(MotorOutput& out);
  void step_cal_l(MotorOutput& out);
  void step_cal_scan(MotorOutput& out);
  void on_index(int32_t at);

  MotorConfig cfg_;
  MotorCalibration cal_;
  volatile Mode mode_ = Mode::Off;
  volatile Phase phase_ = Phase::Idle;
  volatile float iq_ref_ = 0.0f;
  volatile uint32_t faults_ = 0;
  volatile bool cal_done_ = false;

  uint32_t ticks_ = 0;          // since the phase was entered
  float ib_offset_ = 0.0f, ic_offset_ = 0.0f;
  float i_alpha_ = 0.0f, i_beta_ = 0.0f;
  float id_int_ = 0.0f, iq_int_ = 0.0f;
  float vbus_ = 0.0f, vbus_filtered_ = 0.0f, iq_filtered_ = 0.0f;
  uint32_t undervoltage_ticks_ = 0;
  int overcurrent_ticks_ = 0;

  int32_t count_ = 0;
  bool pll_started_ = false;
  int32_t pll_count_ = 0;
  float pll_frac_ = 0.0f;
  volatile float pll_speed_ = 0.0f;

  bool aligned_ = false;
  int align_tries_ = 0;
  int32_t align_start_ = 0;
  float offset_ = 0.0f;         // electrical angle at count 0
  bool index_found_ = false;
  int32_t index_ref_ = 0;
  int index_misses_ = 0;

  float cal_v_ = 0.0f, cal_v_half_ = 0.0f;
  float cal_acc_ = 0.0f, cal_prev_ = 0.0f;
  float cal_sum_ = 0.0f;
  uint32_t cal_n_ = 0;
  float cal_sin_ = 0.0f, cal_cos_ = 0.0f;
  int32_t scan_start_ = 0;
  float progress_ = 0.0f;
};

}  // namespace srp
