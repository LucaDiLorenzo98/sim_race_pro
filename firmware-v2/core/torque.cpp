#include "torque.h"

namespace srp {

namespace {
constexpr float FADE_IN_S = 1.5f;
constexpr float FRICTION_KNEE_DPS = 15.0f;
}  // namespace

float TorqueLaw::step(const GameForce& game, bool game_active, float angle, float speed,
                      float accel, float rumble, const Params& p, float dt) {
  const float limit = p.f(P_ffb_torque_limit_nm);

  // ---- Forces from the game, as a fraction of the limit ----
  float force = clampf(game.force * p.f(P_ffb_gain), -1.0f, 1.0f);
  const float exponent = p.f(P_ffb_linearity);
  if (exponent != 1.0f) force = signf(force) * std::pow(std::fabs(force), exponent);
  force = game_filter_.step(force, p.f(P_ffb_filter_hz), dt);
  const float minimum = p.f(P_ffb_min_force);
  if (minimum > 0.0f) {
    // Fades in over the first 1% so that zero stays zero and nothing chatters.
    const float ramp = clampf(std::fabs(force) / 0.01f, 0.0f, 1.0f);
    force = signf(force) * (minimum * ramp + std::fabs(force) * (1.0f - minimum));
  }
  // Conditions depend on motion: filtering them would add lag and make them oscillate.
  float from_game = force + clampf(game.condition * p.f(P_ffb_gain), -1.0f, 1.0f) + rumble;
  if (p.i(P_ffb_invert)) from_game = -(force + rumble) + (from_game - force - rumble);

  // ---- The wheel's own feel ----
  float own = -p.f(P_ffb_damper) * speed / 360.0f;
  own -= p.f(P_ffb_friction) * clampf(speed / FRICTION_KNEE_DPS, -1.0f, 1.0f);
  own -= p.f(P_ffb_inertia) * accel / 10000.0f;
  if (!game_active || p.i(P_ffb_spring_always))
    own -= p.f(P_ffb_spring) * clampf(angle / 90.0f, -1.0f, 1.0f);

  // ---- End of the steering range ----
  const float over = std::fabs(angle) - 0.5f * p.f(P_steer_range_deg);
  float stop = 0.0f;
  if (over > 0.0f) {
    const float side = signf(angle);
    // The game must not push further out, whatever it asks for.
    if (from_game * side > 0.0f) from_game *= clampf(1.0f - over / 3.0f, 0.0f, 1.0f);
    stop = -side * over * p.f(P_ffb_bumpstop_nm_deg);
    stop -= limit * p.f(P_ffb_bumpstop_damper) * speed / 360.0f;
  }

  float torque = clampf(from_game, -1.0f, 1.0f) * limit + own * limit + stop;
  torque = clampf(torque, -limit, limit);

  soft_ = std::fmin(1.0f, soft_ + dt / FADE_IN_S);
  torque *= soft_;
  const float step_max = p.f(P_ffb_slew_nm_s) * dt;
  slewed_ += clampf(torque - slewed_, -step_max, step_max);
  // Lowering the limit acts at once, also on the slew memory.
  slewed_ = clampf(slewed_, -limit, limit);
  return slewed_;
}

}  // namespace srp
