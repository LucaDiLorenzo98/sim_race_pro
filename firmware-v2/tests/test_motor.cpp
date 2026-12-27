#include "check.h"
#include "sim.h"

using namespace srp;

namespace {

struct Bench {
  MotorSim sim;
  Motor motor;
  MotorConfig cfg;
  Bench() { motor.configure(cfg); }
  void run(double seconds) {
    for (long n = 0; n < long(seconds * PWM_HZ); ++n)
      sim.step([&](const MotorInput& in) { return motor.step(in); });
  }
  bool calibrate() {
    motor.request(Motor::Mode::Calibrate);
    run(0.1);
    for (int n = 0; n < 40 && motor.mode() == Motor::Mode::Calibrate; ++n) run(1.0);
    return motor.calibration_done() && motor.faults() == 0;
  }
};

}  // namespace

TEST(calibration_finds_the_motor) {
  for (int wiring : {1, -1}) {
    Bench b;
    b.sim.wiring = wiring;
    CHECK(b.calibrate());
    const MotorCalibration& c = b.motor.calibration();
    CHECK(c.direction == float(wiring));
    CHECK_NEAR(c.resistance, b.sim.R, 0.03);
    CHECK_NEAR(c.inductance, b.sim.L, 0.00006);
  }
}

TEST(torque_has_the_right_size_and_sign) {
  for (int wiring : {1, -1}) {
    Bench b;
    b.sim.wiring = wiring;
    CHECK(b.calibrate());
    b.sim.held = true;
    b.motor.request(Motor::Mode::Run);
    b.run(0.5);
    CHECK(b.motor.running());
    for (float amps : {-6.0f, -1.0f, 1.0f, 6.0f}) {
      b.motor.set_current(amps);
      b.run(0.05);
      // Positive current pushes towards positive counts for both wirings.
      CHECK_NEAR(b.sim.torque, amps * b.sim.kt, 0.05 + 0.03 * std::fabs(amps));
      CHECK_NEAR(b.motor.iq(), amps, 0.15);
    }
  }
}

TEST(current_loop_is_fast) {
  Bench b;
  b.cfg.bandwidth = 1000.0f;
  b.motor.configure(b.cfg);
  CHECK(b.calibrate());
  b.sim.held = true;
  b.motor.request(Motor::Mode::Run);
  b.run(0.5);
  b.motor.set_current(5.0f);
  b.run(0.003);
  CHECK(b.sim.torque > 0.85 * 5.0 * b.sim.kt);
  CHECK(b.sim.torque < 1.15 * 5.0 * b.sim.kt);
}

TEST(alignment_then_index_gives_exact_torque) {
  Bench first;
  CHECK(first.calibrate());
  Bench b;
  b.motor.set_calibration(first.motor.calibration());
  b.sim.angle = 0.3;
  b.motor.request(Motor::Mode::Run);
  b.run(2.0);
  CHECK(b.motor.running());
  b.sim.hand_torque = 1.0;  // the driver turns the wheel through the index
  for (int n = 0; n < 100 && !b.motor.index_found(); ++n) b.run(0.02);
  CHECK(b.motor.index_found());
  CHECK(b.motor.faults() == 0);
  b.sim.hand_torque = 0;
  b.sim.held = true;
  b.motor.set_current(5.0f);
  b.run(0.1);
  CHECK_NEAR(b.sim.torque, 5.0 * b.sim.kt, 0.15);
}

TEST(held_wheel_fails_alignment_instead_of_running) {
  Bench first;
  CHECK(first.calibrate());
  Bench b;
  b.motor.set_calibration(first.motor.calibration());
  b.sim.held = true;
  b.motor.request(Motor::Mode::Run);
  b.run(10.0);
  CHECK(!b.motor.running());
  CHECK(b.motor.faults() == FAULT_ALIGNMENT);
  CHECK(!b.sim.pending.enable);
  // Let go, clear, and it works.
  b.sim.held = false;
  b.motor.clear_faults();
  b.run(3.0);
  CHECK(b.motor.running());
}

TEST(calibration_rejects_bad_hardware) {
  {
    Bench b;
    b.sim.open_phase = true;
    CHECK(!b.calibrate());
    CHECK(b.motor.faults() & FAULT_CALIBRATION);
  }
  {
    Bench b;
    b.cfg.pole_pairs = 14;
    b.motor.configure(b.cfg);
    CHECK(!b.calibrate());
    CHECK(b.motor.faults() & FAULT_CALIBRATION);
  }
  {
    Bench b;
    b.cfg.encoder_cpr = 8192;
    b.motor.configure(b.cfg);
    CHECK(!b.calibrate());
  }
  {
    Bench b;
    b.sim.held = true;
    CHECK(!b.calibrate());
  }
}

TEST(protections_switch_off) {
  Bench b;
  CHECK(b.calibrate());
  b.motor.request(Motor::Mode::Run);
  b.run(0.5);
  CHECK(b.sim.pending.enable);

  b.sim.vbus = 31.0;
  b.run(0.0002);
  CHECK(!b.sim.pending.enable);
  CHECK(b.motor.faults() & FAULT_OVERVOLTAGE);
  CHECK(b.sim.pending.brake_duty > 0.9f);  // the resistor keeps working
  b.sim.vbus = 24.0;
  b.run(0.5);
  CHECK(!b.sim.pending.enable);  // latched
  b.motor.clear_faults();
  b.run(0.5);
  CHECK(b.motor.running());

  b.sim.vbus = 5.0;
  b.run(0.01);
  CHECK(!b.sim.pending.enable);
  CHECK(b.motor.faults() & FAULT_UNDERVOLTAGE);
  b.sim.vbus = 24.0;
  b.run(0.5);
  CHECK(b.motor.faults() == 0);

  b.sim.ib += 60.0;  // current far above anything commanded
  b.sim.offset_b += 60.0;
  b.run(0.0003);
  CHECK(b.motor.faults() & FAULT_OVERCURRENT);
  CHECK(!b.sim.pending.enable);
}

TEST(lost_encoder_counts_are_caught) {
  Bench b;
  CHECK(b.calibrate());
  b.motor.request(Motor::Mode::Run);
  b.run(0.5);
  b.sim.lost_counts = 60;
  b.sim.hand_torque = 1.5;
  b.run(6.0);
  CHECK(b.motor.faults() & FAULT_ENCODER);
  CHECK(!b.sim.pending.enable);
}

TEST(brake_resistor_ramp) {
  Bench b;
  b.sim.vbus = 25.9;
  b.run(0.001);
  CHECK(b.sim.pending.brake_duty == 0.0f);
  b.sim.vbus = 27.0;
  b.run(0.001);
  CHECK_NEAR(b.sim.pending.brake_duty, 0.5, 0.01);
}
