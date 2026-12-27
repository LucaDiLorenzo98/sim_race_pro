// Simulated rig: permanent magnet motor, bridge with dead time, noisy current
// sensing, incremental encoder with index, and a wheel somebody may hold.
#pragma once
#include <cmath>
#include <cstring>
#include <random>

#include "device.h"

struct MotorSim {
  // Close to a hoverboard motor.
  double R = 0.30, L = 0.0004, pole_pairs = 15, kt = 0.80;
  double inertia = 0.03, viscous = 0.02, coulomb = 0.08, cogging = 0.15;
  int cpr = 4096;
  int wiring = 1;            // -1 = two phases swapped
  double index_at = 1.0;     // rad, mechanical
  double vbus = 24.0;
  double dead_time_v = 0.12; // voltage lost to dead time
  double offset_b = 0.4, offset_c = -0.3, noise = 0.05;  // A
  bool open_phase = false;
  double hand_torque = 0.0;  // N*m from the driver
  bool held = false;         // wheel cannot move
  double end_stop = 0.0;     // rad, 0 = none

  double angle = 0.4, speed = 0.0;
  double ia = 0, ib = 0, ic = 0;
  double torque = 0;         // of the motor, latest
  int32_t lost_counts = 0;   // injected encoder fault
  std::mt19937 rng{1};

  int32_t count() const { return int32_t(std::floor(angle / (2 * M_PI) * cpr)) + lost_counts; }

  srp::MotorOutput pending{false, {0.5f, 0.5f, 0.5f}, 0.0f};

  void step(srp::Device& device) { step([&](const srp::MotorInput& in) { return device.motor_step(in); }); }

  template <typename F>
  void step(F controller) {
    const double angle_before = angle;
    // The bridge applies what was computed one period ago.
    const int sub = 4;
    const double dt = srp::PWM_DT / sub;
    for (int n = 0; n < sub; ++n) electrical(dt);
    mechanical(srp::PWM_DT);

    srp::MotorInput in{};
    std::normal_distribution<double> gauss(0.0, noise);
    in.ib = float((wiring > 0 ? ib : ic) + offset_b + gauss(rng));
    in.ic = float((wiring > 0 ? ic : ib) + offset_c + gauss(rng));
    in.vbus = float(vbus);
    in.count = count();
    const double turn = 2 * M_PI;
    if (std::floor((angle_before - index_at) / turn) != std::floor((angle - index_at) / turn)) {
      const double k = std::round((angle - index_at) / turn);
      in.index_event = true;
      in.index_count = int32_t(std::floor((index_at + k * turn) / turn * cpr)) + lost_counts;
    }
    pending = controller(in);
  }

 private:
  void electrical(double dt) {
    const double theta = angle * pole_pairs;
    const double lambda = kt / (1.5 * pole_pairs);
    const double we = speed * pole_pairs;
    const double shift = 2 * M_PI / 3;
    const double ea = -lambda * we * std::sin(theta);
    const double eb = -lambda * we * std::sin(theta - shift);
    const double ec = -lambda * we * std::sin(theta + shift);
    if (!pending.enable) {
      ia = ib = ic = 0;  // freewheeling through the diodes is over within a few periods
    } else {
      auto leg = [&](double duty, double i) {
        return duty * vbus - dead_time_v * std::tanh(i / 0.05);
      };
      double va = leg(pending.duty[0], ia);
      double vb = leg(wiring > 0 ? pending.duty[1] : pending.duty[2], ib);
      double vc = leg(wiring > 0 ? pending.duty[2] : pending.duty[1], ic);
      if (open_phase) {
        ia = 0;
        const double i = ib + dt * ((vb - vc) - (eb - ec) - 2 * R * ib) / (2 * L);
        ib = i;
        ic = -i;
      } else {
        const double vn = (va + vb + vc - ea - eb - ec) / 3;
        ia += dt * (va - vn - ea - R * ia) / L;
        ib += dt * (vb - vn - eb - R * ib) / L;
        ic = -ia - ib;
      }
    }
    torque = -pole_pairs * lambda *
             (ia * std::sin(theta) + ib * std::sin(theta - shift) + ic * std::sin(theta + shift));
  }

  void mechanical(double dt) {
    if (held) {
      speed = 0;
      return;
    }
    double t = torque + hand_torque - viscous * speed + cogging * std::sin(30 * angle);
    if (end_stop > 0 && std::fabs(angle) > end_stop)
      t -= 200.0 * (angle - std::copysign(end_stop, angle)) + 2.0 * speed;
    if (std::fabs(speed) < 1e-3 && std::fabs(t) < coulomb) {
      speed = 0;
      return;
    }
    t -= std::copysign(coulomb, std::fabs(speed) > 1e-3 ? speed : t);
    speed += t / inertia * dt;
    angle += speed * dt;
  }
};

// Device plus simulated hardware, stepped in milliseconds.
struct Rig : srp::Platform {
  MotorSim motor;
  srp::Device device{*this};
  srp::ParamImage flash{};
  bool flash_ok = true;
  int stores = 0;
  uint32_t now = 0;
  srp::ControlInput control{{0, 0, 0, 0}, 25.0f, true, true, 100};
  bool wheel = true;
  uint32_t wheel_raw = 0;
  bool locked = false;
  bool motor_was_on_during_store = false;
  int reboots = 0;

  void lock() override { locked = true; }
  void unlock() override { locked = false; }
  // Time passes while the main loop waits, as on the board.
  uint32_t millis() override {
    if (!locked) interrupts();
    return now;
  }
  bool store(const srp::Params& p) override {
    if (motor.pending.enable) motor_was_on_during_store = true;
    ++stores;
    if (!flash_ok) return false;
    p.write_image(flash, uint32_t(stores));
    return true;
  }
  bool load(srp::Params& p) override { return p.read_image(flash); }
  void unique_id(uint8_t out[12]) override { std::memset(out, 0xAB, 12); }
  void reboot(bool) override { ++reboots; }

  void interrupts() {
    for (int n = 0; n < 20; ++n) motor.step(device);
    ++now;
    device.control_step(now, control);
  }
  void run_ms(int ms) {
    for (int n = 0; n < ms; ++n) {
      interrupts();
      device.wheel_sample(wheel, wheel_raw);
    }
  }

  srp::Frame send(srp::Cmd cmd, const void* data = nullptr, size_t len = 0) {
    srp::Frame in{}, out{};
    in.cmd = uint8_t(cmd);
    in.seq = 7;
    in.len = uint8_t(len);
    if (len) std::memcpy(in.payload, data, len);
    if (!device.on_config_frame(in, out)) out.cmd = 0;
    return out;
  }
  template <typename T>
  srp::Frame send(srp::Cmd cmd, const T& data) { return send(cmd, &data, sizeof(T)); }

  srp::Status set(uint16_t id, float v) {
    return srp::Status(send(srp::Cmd::ParamSet, srp::ParamEntry{id, srp::ParamValue(v)}).status);
  }
  srp::Status set_int(uint16_t id, int32_t v) {
    return srp::Status(send(srp::Cmd::ParamSet, srp::ParamEntry{id, srp::ParamValue(v)}).status);
  }
  srp::Status act(srp::ActionId a, uint8_t arg = 0) {
    return srp::Status(send(srp::Cmd::Action, srp::ActionRequest{a, arg}).status);
  }

  // Factory-new board to a calibrated, enabled motor.
  bool bring_up() {
    device.begin();
    run_ms(200);
    set(0x0601, float(motor.kt));
    if (act(srp::ActionId::CalibrateMotor) != srp::Status::Ok) return false;
    run_ms(100);
    for (int n = 0; n < 40 && device.state() == srp::State::Calibrating; ++n) run_ms(1000);
    if (device.faults() & ~uint32_t(srp::FAULT_FLASH)) return false;
    set_int(0x0600, 1);
    run_ms(4000);
    return device.state() == srp::State::Active;
  }

  void constant_force(int16_t magnitude) {
    using namespace srp;
    const CreateEffectReport create{uint8_t(EffectType::Constant), 0};
    device.on_game_feature(RID_CREATE_EFFECT, reinterpret_cast<const uint8_t*>(&create), sizeof(create));
    BlockLoadReport load{};
    device.get_game_feature(RID_BLOCK_LOAD, reinterpret_cast<uint8_t*>(&load), sizeof(load));
    block = load.block;
    SetEffectReport e{};
    e.block = block;
    e.type = uint8_t(EffectType::Constant);
    e.duration_ms = 0xFFFF;
    e.gain = 255;
    e.enable = 3;
    e.direction_cdeg = 27000;  // from the left: turns the wheel right
    output(RID_SET_EFFECT, e);
    output(RID_SET_CONSTANT, SetConstantReport{block, magnitude});
    output(RID_EFFECT_OPERATION, EffectOperationReport{block, 1, 1});
  }
  template <typename T>
  void output(uint8_t id, const T& data) {
    device.on_game_output(id, reinterpret_cast<const uint8_t*>(&data), sizeof(T));
  }
  uint8_t block = 0;
};
