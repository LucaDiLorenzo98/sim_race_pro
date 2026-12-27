#pragma once
#include <cmath>
#include <cstdint>

namespace srp {

constexpr float PI_F = 3.14159265358979f;
constexpr float TWO_PI_F = 2.0f * PI_F;

inline float clampf(float x, float lo, float hi) { return x < lo ? lo : (x > hi ? hi : x); }
inline float signf(float x) { return x < 0.0f ? -1.0f : 1.0f; }

// Wraps an angle to [-pi, pi).
inline float wrap_pi(float a) {
  a = std::fmod(a + PI_F, TWO_PI_F);
  return (a < 0.0f ? a + TWO_PI_F : a) - PI_F;
}

inline int32_t iclamp(int32_t x, int32_t lo, int32_t hi) { return x < lo ? lo : (x > hi ? hi : x); }

// First order low pass. The coefficient is recomputed from the cutoff at every
// step, so a setting can change while running.
struct LowPass {
  float y = 0.0f;
  float step(float x, float cutoff_hz, float dt) {
    const float w = TWO_PI_F * cutoff_hz * dt;
    y += (x - y) * (w / (1.0f + w));
    return y;
  }
};

}  // namespace srp
