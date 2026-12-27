#include "controls.h"

namespace srp {

uint16_t Pedal::step(uint16_t raw, const Params& p, int axis, float dt) {
  const int base = P_throttle_raw_min + axis * PEDAL_STRIDE;
  auto f = [&](int throttle_index) { return p.f(base + throttle_index - P_throttle_raw_min); };

  if (!started_) {
    started_ = true;
    filter_.y = raw;
  }
  const float x = filter_.step(raw, f(P_throttle_filter_hz), dt);

  const float lo = f(P_throttle_raw_min);
  const bool force = p.i(base + P_throttle_mode - P_throttle_raw_min) == 1;
  const float hi = force ? lo + f(P_throttle_max_force_kg) * f(P_throttle_counts_per_kg)
                         : f(P_throttle_raw_max);
  if (std::fabs(hi - lo) < 1.0f) return 0;  // not calibrated: better no throttle than full
  float t = (x - lo) / (hi - lo);

  const float low = f(P_throttle_deadzone_low), high = f(P_throttle_deadzone_high);
  t = clampf((t - low) / std::fmax(1.0f - low - high, 0.01f), 0.0f, 1.0f);

  const float pos = t * 4.0f;
  const int seg = iclamp(static_cast<int32_t>(pos), 0, 3);
  const float a = f(P_throttle_curve_0 + seg), b = f(P_throttle_curve_0 + seg + 1);
  const float y = a + (b - a) * (pos - seg);
  return static_cast<uint16_t>(clampf(y, 0.0f, 1.0f) * 65535.0f + 0.5f);
}

namespace {

constexpr uint8_t ENC_A[WHEEL_ENCODERS] = {RAW_ENC1_A, RAW_ENC2_A, RAW_ENC3_A, RAW_ENC4_A};
constexpr uint8_t ENC_PUSH[WHEEL_ENCODERS] = {RAW_ENC1_PUSH, RAW_ENC2_PUSH, RAW_ENC3_PUSH,
                                              RAW_ENC4_PUSH};

bool is_quadrature(int n) {
  return (n >= RAW_ENC1_A && n <= RAW_ENC3_B) || n == RAW_ENC4_A || n == RAW_ENC4_B;
}

}  // namespace

void WheelInputs::clear() {
  stable_ = 0;
  have_sample_ = false;
  for (int e = 0; e < WHEEL_ENCODERS; ++e) {
    edges_[e] = 0;
    for (int d = 0; d < 2; ++d) {
      pending_[e][d] = 0;
      pulse_[e][d] = Pulse::Idle;
    }
  }
}

void WheelInputs::turn(int encoder, int direction) {
  detents_[encoder] = static_cast<int16_t>(detents_[encoder] + direction);
  uint8_t& queue = pending_[encoder][direction > 0 ? 0 : 1];
  pending_[encoder][direction > 0 ? 1 : 0] = 0;  // turning back cancels what is queued
  if (queue < 8) ++queue;
}

void WheelInputs::sample(uint32_t raw, uint32_t now_ms, const Params& p) {
  auto quad = [raw](int e) { return static_cast<uint8_t>((raw >> ENC_A[e]) & 3); };
  if (!have_sample_) {
    // Take the first reading as it is, without triggering commands or detents.
    have_sample_ = true;
    stable_ = raw;
    last_physical_ = raw & 0x3FFFu;
    for (int e = 0; e < WHEEL_ENCODERS; ++e)
      if (raw & (1u << ENC_PUSH[e])) last_physical_ |= 1u << (IN_ENC1_PUSH + 3 * e);
    for (int e = 0; e < WHEEL_ENCODERS; ++e) quad_[e] = quad(e);
    return;
  }

  // A switch reacts at once and then ignores its own bounce.
  const auto debounce = static_cast<uint32_t>(p.i(P_input_debounce_ms));
  for (int n = 0; n < RAW_COUNT; ++n) {
    if (is_quadrature(n)) continue;
    const uint32_t bit = 1u << n;
    if (((raw ^ stable_) & bit) && now_ms - changed_ms_[n] >= debounce) {
      stable_ ^= bit;
      changed_ms_[n] = now_ms;
    }
  }

  // Quadrature needs no debouncing: bounce goes one step and back.
  static const int8_t STEP[16] = {0, 1, -1, 0, -1, 0, 0, 1, 1, 0, 0, -1, 0, -1, 1, 0};
  const int per_detent = p.i(P_input_encoder_edges);
  for (int e = 0; e < WHEEL_ENCODERS; ++e) {
    const uint8_t now = quad(e);
    edges_[e] = static_cast<int8_t>(edges_[e] + STEP[(quad_[e] << 2) | now]);
    quad_[e] = now;
    if (edges_[e] >= per_detent) {
      edges_[e] = static_cast<int8_t>(edges_[e] - per_detent);
      turn(e, 1);
    } else if (edges_[e] <= -per_detent) {
      edges_[e] = static_cast<int8_t>(edges_[e] + per_detent);
      turn(e, -1);
    }
    // Both contacts open is the rest position of a 4-edge encoder: drop leftovers.
    if (per_detent == 4 && now == 0) edges_[e] = 0;
  }
}

InputResult WheelInputs::step(uint32_t now_ms, const Params& p) {
  InputResult out;
  out.physical = stable_ & 0x3FFFu;  // buttons and paddles keep their position

  const auto pulse_ms = static_cast<uint32_t>(p.i(P_input_encoder_pulse_ms));
  for (int e = 0; e < WHEEL_ENCODERS; ++e) {
    for (int d = 0; d < 2; ++d) {
      Pulse& state = pulse_[e][d];
      if (state == Pulse::On && now_ms - pulse_ms_[e][d] >= pulse_ms) {
        state = Pulse::Gap;
        pulse_ms_[e][d] = now_ms;
      }
      if (state == Pulse::Gap && now_ms - pulse_ms_[e][d] >= pulse_ms) state = Pulse::Idle;
      if (state == Pulse::Idle && pending_[e][d] > 0) {
        --pending_[e][d];
        state = Pulse::On;
        pulse_ms_[e][d] = now_ms;
      }
      if (state == Pulse::On) out.physical |= 1u << (IN_ENC1_CW + 3 * e + d);
    }
    if (stable_ & (1u << ENC_PUSH[e])) out.physical |= 1u << (IN_ENC1_PUSH + 3 * e);
  }

  const uint32_t pressed = out.physical & ~last_physical_;
  last_physical_ = out.physical;

  int x = 0, y = 0;
  for (int n = 0; n < IN_COUNT; ++n) {
    if (!(out.physical & (1u << n))) continue;
    const int action = p.i(P_input_btn1 + n);
    if (action >= ACT_BUTTON_1 && action <= ACT_BUTTON_32) out.buttons |= 1u << (action - 1);
    if (action == ACT_HAT_UP) ++y;
    if (action == ACT_HAT_DOWN) --y;
    if (action == ACT_HAT_RIGHT) ++x;
    if (action == ACT_HAT_LEFT) --x;
    if (action >= ACT_CENTER && action <= ACT_TORQUE_TOGGLE && (pressed & (1u << n)))
      out.events |= 1u << (action - ACT_CENTER);
  }
  x = iclamp(x, -1, 1);
  y = iclamp(y, -1, 1);
  static const uint8_t HAT[3][3] = {{6, 5, 4}, {7, 0, 3}, {8, 1, 2}};  // [y+1][x+1]
  out.hat = HAT[y + 1][x + 1];
  return out;
}

}  // namespace srp
