// The whole device without its hardware. The board calls:
//   motor_step()    20 kHz interrupt, highest priority
//   control_step()  1 kHz interrupt
//   everything else from the main loop
// Main-loop calls that touch data used by control_step() take a Lock.
#pragma once
#include "controls.h"
#include "dash.h"
#include "hid_ffb.h"
#include "motor.h"
#include "params.h"
#include "torque.h"

namespace srp {

constexpr uint8_t FW_MAJOR = 2, FW_MINOR = 0, FW_PATCH = 0;

// Provided by the board (or by the tests).
class Platform {
 public:
  virtual ~Platform() = default;
  // Keep the 1 kHz interrupt out. The 20 kHz one must go on. Not nested.
  virtual void lock() = 0;
  virtual void unlock() = 0;
  virtual uint32_t millis() = 0;
  virtual bool store(const Params& params) = 0;        // motor is off; may take seconds
  virtual bool load(Params& params) = 0;               // false = nothing valid stored
  virtual void unique_id(uint8_t out[12]) = 0;
  virtual void reboot(bool dfu) = 0;                   // may return, happens a little later
};

struct ControlInput {
  uint16_t axis_raw[4];
  float temp_c;
  bool usb_ready;          // configured and not suspended
  bool power_ready;        // gate driver set up and without faults
  uint32_t last_step_us;   // time the previous control step took
};

class Device {
 public:
  explicit Device(Platform& platform) : platform_(platform) {}
  void begin();

  MotorOutput motor_step(const MotorInput& in) { return motor_.step(in); }
  void control_step(uint32_t now_ms, const ControlInput& in);

  // ---- Main loop ----
  // Result of one read of the wheel's expanders; ok = false when they did not answer.
  void wheel_sample(bool ok, uint32_t raw);
  // Configurator frame. True if reply holds an answer to send.
  bool on_config_frame(const Frame& request, Frame& reply);
  // True when a Live frame is due.
  bool poll_live(Frame& out);
  void on_game_output(uint8_t report_id, const uint8_t* data, size_t len);
  void on_game_feature(uint8_t report_id, const uint8_t* data, size_t len);
  size_t get_game_feature(uint8_t report_id, uint8_t* out, size_t max);
  void on_usb_reset();                                  // game effects and streaming stop
  JoystickReport joystick();
  PidStateReport pid_state();
  void rev_lights(float out[LED_COUNT]);
  size_t display(char* out, size_t max);

  float vibration(int motor) const { return vibration_[motor]; }  // 0..1
  float torque_nm() const { return torque_; }
  float angle_deg() const { return angle_; }
  State state() const { return state_; }
  uint32_t faults() const { return faults_ | motor_.faults(); }
  bool wheel_attached() const { return wheel_attached_; }
  Params& params() { return params_; }
  Motor& motor() { return motor_; }

 private:
  struct Lock {
    explicit Lock(Platform& p) : p_(p) { p_.lock(); }
    ~Lock() { p_.unlock(); }
    Platform& p_;
  };

  void configure_motor();
  void update_angle();
  void update_state(const ControlInput& in);
  void update_vibration(uint32_t now_ms);
  void set_center(int32_t count);
  MotorCalibration stored_calibration() const;
  Status action(ActionId id, uint8_t arg);
  Status param_set(const Frame& in, Frame& out);
  bool telemetry_fresh(uint32_t now_ms) const;
  bool stop_motor();                // true once the power stage is off
  void release_motor();
  Status save();
  Status replace_params(bool from_flash);

  Platform& platform_;
  Params params_;
  Motor motor_;
  EffectEngine effects_;
  TorqueLaw torque_law_;
  Pedal pedals_[AXIS_COUNT];
  WheelInputs inputs_;
  Display display_;

  // Written by control_step()
  uint32_t now_ms_ = 0;
  State state_ = State::Boot;
  uint32_t faults_ = 0;             // motor faults are kept in motor_
  float angle_ = 0, speed_ = 0, accel_ = 0, torque_ = 0;
  LowPass accel_filter_;
  uint16_t axis_raw_[4] = {}, axis_out_[4] = {};
  InputResult input_;
  float vibration_[2] = {};
  float temp_c_ = 0;
  uint32_t hot_ms_ = 0, fast_ms_ = 0;
  uint32_t control_max_us_ = 0;
  int late_steps_ = 0;
  int32_t zero_count_ = 0;          // count that reads as angle 0 (before the index: power-on)
  bool zero_set_ = false, zero_from_index_ = false;
  bool was_calibrating_ = false;
  bool restore_calibration_ = false;
  int32_t calibration_start_ = 0;
  bool motor_active_ = false;

  // Written by the main loop under Lock
  bool wheel_attached_ = false;
  int wheel_misses_ = 0, wheel_hits_ = 0;
  uint32_t display_refresh_ms_ = 0;
  int display_refreshes_ = 0;
  bool user_stop_ = false;
  bool hold_off_ = false;           // flash is being written
  bool calibrate_ = false;
  Telemetry telemetry_ = {};
  bool telemetry_seen_ = false;
  uint32_t telemetry_ms_ = 0;
  uint32_t vibration_test_until_[2] = {};
  uint32_t stream_period_ = 0, stream_last_ = 0;
  uint8_t stream_seq_ = 0;
  bool usb_ready_ = false, power_ready_ = false;
};

}  // namespace srp
