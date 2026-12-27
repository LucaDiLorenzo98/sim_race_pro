#include <string>

#include "check.h"
#include "controls.h"
#include "dash.h"

using namespace srp;

namespace {
uint16_t settle(Pedal& pedal, uint16_t raw, const Params& p, int axis = 0) {
  uint16_t y = 0;
  for (int n = 0; n < 200; ++n) y = pedal.step(raw, p, axis, 0.001f);
  return y;
}
}  // namespace

TEST(pedal_calibration_deadzones_and_curve) {
  Params p;
  p.put_f(P_throttle_raw_min, 10000);
  p.put_f(P_throttle_raw_max, 50000);
  p.put_f(P_throttle_deadzone_low, 0.1f);
  p.put_f(P_throttle_deadzone_high, 0.1f);
  Pedal a;
  CHECK(settle(a, 5000, p) == 0);
  CHECK(settle(a, 13900, p) == 0);
  CHECK(settle(a, 46100, p) == 65535);
  CHECK_NEAR(settle(a, 30000, p), 32768, 40);
  p.put_f(P_throttle_curve_50, 0.25f);
  CHECK_NEAR(settle(a, 30000, p), 16384, 40);
  // Inverted sensor
  p.put_f(P_throttle_raw_min, 50000);
  p.put_f(P_throttle_raw_max, 10000);
  CHECK(settle(a, 50000, p) == 0);
  CHECK(settle(a, 10000, p) == 65535);
  // Not calibrated: never full throttle by accident
  p.put_f(P_throttle_raw_max, 50000);
  CHECK(settle(a, 60000, p) == 0);
}

TEST(brake_in_kilograms) {
  Params p;
  p.put_i(P_brake_mode, 1);
  p.put_f(P_brake_raw_min, 5000);
  p.put_f(P_brake_counts_per_kg, 500);
  p.put_f(P_brake_max_force_kg, 60);
  p.put_f(P_brake_deadzone_low, 0);
  p.put_f(P_brake_deadzone_high, 0);
  Pedal b;
  CHECK_NEAR(settle(b, 5000 + 500 * 30, p, 1), 32768, 40);
  CHECK(settle(b, 5000 + 500 * 60, p, 1) == 65535);
  p.put_f(P_brake_max_force_kg, 30);  // a softer brake, nothing else to change
  CHECK(settle(b, 5000 + 500 * 30, p, 1) == 65535);
}

TEST(button_reacts_at_once_and_ignores_bounce) {
  Params p;
  WheelInputs w;
  uint32_t t = 100;
  w.sample(0, t, p);
  w.sample(1u << 2, ++t, p);
  CHECK(w.step(t, p).buttons == 1u << 2);
  w.sample(0, ++t, p);  // bounce
  CHECK(w.step(t, p).buttons == 1u << 2);
  w.sample(1u << 2, ++t, p);
  for (int n = 0; n < 10; ++n) w.sample(1u << 2, ++t, p);
  w.sample(0, ++t, p);
  CHECK(w.step(t, p).buttons == 0);
}

TEST(encoder_detents_become_separate_pulses) {
  Params p;
  WheelInputs w;
  uint32_t t = 0;
  auto feed = [&](uint8_t ab) { w.sample(uint32_t(ab) << RAW_ENC1_A, ++t, p); };
  feed(0);
  for (int n = 0; n < 3; ++n)
    for (uint8_t ab : {1, 3, 2, 0}) feed(ab);
  CHECK(w.detents(0) == 3);
  int presses = 0;
  uint32_t last = 0;
  for (int n = 0; n < 400; ++n) {
    const uint32_t b = w.step(++t, p).buttons;
    if ((b & ~last) & (1u << 14)) ++presses;  // enc1_cw -> button 15
    last = b;
  }
  CHECK(presses == 3);
  for (uint8_t ab : {2, 3, 1, 0}) feed(ab);
  CHECK(w.detents(0) == 2);
}

TEST(actions_hat_and_internal_commands) {
  Params p;
  p.put_i(P_input_btn1, ACT_HAT_UP);
  p.put_i(P_input_btn2, ACT_HAT_RIGHT);
  p.put_i(P_input_btn3, ACT_CENTER);
  p.put_i(P_input_btn4, ACT_BUTTON_32);
  WheelInputs w;
  w.sample(0, 100, p);
  w.sample(0xF, 101, p);
  const InputResult r = w.step(101, p);
  CHECK(r.hat == 2);
  CHECK(r.buttons == 1u << 31);
  CHECK(r.events == 1);
  CHECK(w.step(102, p).events == 0);  // once per press
  w.clear();
  CHECK(w.step(103, p).buttons == 0);
}

TEST(every_encoder_has_its_own_inputs) {
  const uint8_t a[] = {RAW_ENC1_A, RAW_ENC2_A, RAW_ENC3_A, RAW_ENC4_A};
  const uint8_t push[] = {RAW_ENC1_PUSH, RAW_ENC2_PUSH, RAW_ENC3_PUSH, RAW_ENC4_PUSH};
  Params p;
  for (int e = 0; e < WHEEL_ENCODERS; ++e) {
    WheelInputs w;
    uint32_t t = 100;
    auto seen_while = [&](std::initializer_list<uint32_t> raws) {
      uint32_t seen = 0;
      for (uint32_t raw : raws) {
        w.sample(raw, t += 10, p);
        seen |= w.step(t, p).physical;
      }
      for (int n = 0; n < 100; ++n) seen |= w.step(++t, p).physical;
      return seen;
    };
    w.sample(0, t, p);
    auto ab = [&](uint32_t v) { return v << a[e]; };
    const uint32_t one = seen_while({ab(1), ab(3), ab(2), ab(0)});
    const uint32_t other = seen_while({ab(2), ab(3), ab(1), ab(0)});
    CHECK((one | other) == 3u << (IN_ENC1_CW + 3 * e) && one != other);
    CHECK(w.detents(e) == 0);
    CHECK(seen_while({1u << push[e], 0}) == 1u << (IN_ENC1_PUSH + 3 * e));
  }
}

TEST(rev_lights_fill_then_blink) {
  Params p;
  Telemetry t{};
  t.rpm_max = 8000;
  float led[LED_COUNT];
  auto lit = [&](uint16_t rpm, uint32_t now) {
    t.rpm = rpm;
    rev_lights(t, true, p, now, led);
    int n = 0;
    for (float x : led) n += x > 0;
    return n;
  };
  CHECK(lit(4000, 0) == 0);
  CHECK(lit(5700, 0) == 1);
  CHECK(lit(7750, 0) == LED_COUNT);
  CHECK(lit(7900, 0) == LED_COUNT);
  CHECK(lit(7900, 60) == 0);
  rev_lights(t, false, p, 0, led);
  CHECK(led[0] == 0.0f);
}
