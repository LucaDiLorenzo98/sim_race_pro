// Turns game effects and the wheel's own feel into one torque command.
#pragma once
#include "hid_ffb.h"
#include "params.h"
#include "util.h"

namespace srp {

class TorqueLaw {
 public:
  void restart() { slewed_ = 0.0f; soft_ = 0.0f; game_filter_.y = 0.0f; }

  // angle in degrees from centre, everything clockwise positive. Called at 1 kHz.
  // rumble is a ready-made torque fraction from the telemetry. Returns N*m.
  float step(const GameForce& game, bool game_active, float angle_deg, float speed_dps,
             float accel_dps2, float rumble, const Params& p, float dt);

 private:
  LowPass game_filter_;
  float slewed_ = 0.0f;
  float soft_ = 0.0f;   // 0..1 fade-in after every switch-on
};

}  // namespace srp
