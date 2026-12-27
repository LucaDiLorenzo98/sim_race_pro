// Pedals and steering wheel inputs: raw readings in, game values out.
#pragma once
#include "params.h"
#include "util.h"

namespace srp {

class Pedal {
 public:
  // Returns 0..65535 after filter, calibration, dead zones and curve.
  uint16_t step(uint16_t raw, const Params& p, int axis, float dt);
  // Position before the curve, for tests and calibration.
  float filtered() const { return filter_.y; }

 private:
  LowPass filter_;
  bool started_ = false;
};

// Raw wiring of the wheel, one bit per switch, 1 = closed. The board driver
// fills it from the two MCP23017 expanders (docs/HARDWARE.md).
enum WheelRaw : uint8_t {
  RAW_BTN1 = 0,            // 11 buttons and a spare, then the paddles
  RAW_PADDLE_LEFT = 12,
  RAW_PADDLE_RIGHT = 13,
  RAW_ENC1_A = 14, RAW_ENC1_B,
  RAW_ENC2_A, RAW_ENC2_B,
  RAW_ENC3_A, RAW_ENC3_B,
  RAW_ENC1_PUSH = 20, RAW_ENC2_PUSH, RAW_ENC3_PUSH,
  RAW_ENC4_A = 23, RAW_ENC4_B, RAW_ENC4_PUSH,
  RAW_COUNT,
};

constexpr int WHEEL_ENCODERS = 4;

struct InputResult {
  uint32_t physical = 0;   // bit = Input
  uint32_t buttons = 0;    // HID buttons
  uint8_t hat = 0;         // 0 = centred, 1..8 clockwise from up
  uint32_t events = 0;     // bit n = internal action ACT_CENTER + n triggered now
};

class WheelInputs {
 public:
  // One new reading from the wheel, at about 1 kHz.
  void sample(uint32_t raw, uint32_t now_ms, const Params& p);
  // Wheel removed: releases everything.
  void clear();
  InputResult step(uint32_t now_ms, const Params& p);
  int16_t detents(int encoder) const { return detents_[encoder]; }

 private:
  void turn(int encoder, int direction);

  uint32_t stable_ = 0;
  uint32_t changed_ms_[RAW_COUNT] = {};
  bool have_sample_ = false;
  uint8_t quad_[WHEEL_ENCODERS] = {};
  int8_t edges_[WHEEL_ENCODERS] = {};
  int16_t detents_[WHEEL_ENCODERS] = {};
  uint8_t pending_[WHEEL_ENCODERS][2] = {};      // detents waiting to become a pulse
  uint32_t pulse_ms_[WHEEL_ENCODERS][2] = {};    // start of the running pulse
  enum class Pulse : uint8_t { Idle, On, Gap } pulse_[WHEEL_ENCODERS][2] = {};
  uint32_t last_physical_ = 0;
};

}  // namespace srp
