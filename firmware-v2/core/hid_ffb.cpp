#include "hid_ffb.h"

#include <cmath>
#include <cstring>

#include "util.h"

namespace srp {

namespace {

constexpr float FULL_SCALE = 10000.0f;

// PID leaves open what speed or acceleration counts as 100%. These are round
// numbers near the fastest a driver moves a wheel; ffb.gain_* scales them.
constexpr float SPEED_FULL = 720.0f;     // deg/s
constexpr float ACCEL_FULL = 10000.0f;   // deg/s^2
constexpr float FRICTION_KNEE = 15.0f;   // deg/s over which friction changes sign

// The descriptor allows 32767 at most, but some hosts send 0xFFFF or 0.
bool infinite(uint16_t duration) { return duration == 0 || duration >= 32767; }

template <typename T>
bool read(T& out, const uint8_t* data, size_t len) {
  if (len < sizeof(T)) return false;
  std::memcpy(&out, data, sizeof(T));
  return true;
}

}  // namespace

EffectEngine::Effect* EffectEngine::find(uint8_t block) {
  if (block < 1 || block > MAX_EFFECTS) return nullptr;
  Effect* e = &effects_[block - 1];
  return e->type == EffectType::None ? nullptr : e;
}

void EffectEngine::reset() {
  std::memset(effects_, 0, sizeof(effects_));
  device_gain_ = 255;
  actuators_ = true;
  paused_ = false;
}

void EffectEngine::on_feature(uint8_t report_id, const uint8_t* data, size_t len) {
  if (report_id != RID_CREATE_EFFECT || len < 1) return;
  const uint8_t type = data[0];
  block_load_ = {0, 3, 0};
  if (type < 1 || type > static_cast<uint8_t>(EffectType::Friction)) return;
  int free_count = 0, chosen = -1;
  for (int n = MAX_EFFECTS - 1; n >= 0; --n) {
    if (effects_[n].type == EffectType::None) {
      ++free_count;
      chosen = n;
    }
  }
  if (chosen < 0) {
    block_load_.status = 2;  // pool full
    return;
  }
  Effect& e = effects_[chosen];
  std::memset(&e, 0, sizeof(e));
  e.type = static_cast<EffectType>(type);
  e.gain = 255;
  e.axis_on = true;
  e.direction = -1.0f;
  e.pos_sat = e.neg_sat = static_cast<uint16_t>(FULL_SCALE);
  block_load_ = {static_cast<uint8_t>(chosen + 1), 1,
                 static_cast<uint16_t>((free_count - 1) * sizeof(Effect))};
}

size_t EffectEngine::get_feature(uint8_t report_id, uint8_t* out, size_t max) {
  if (report_id == RID_BLOCK_LOAD && max >= sizeof(BlockLoadReport)) {
    std::memcpy(out, &block_load_, sizeof(BlockLoadReport));
    return sizeof(BlockLoadReport);
  }
  if (report_id == RID_POOL && max >= sizeof(PoolReport)) {
    const PoolReport pool = {static_cast<uint16_t>(MAX_EFFECTS * sizeof(Effect)), MAX_EFFECTS,
                             0x01};  // the device manages the memory
    std::memcpy(out, &pool, sizeof(pool));
    return sizeof(pool);
  }
  return 0;
}

void EffectEngine::on_output(uint8_t report_id, const uint8_t* data, size_t len,
                             uint32_t now_ms) {
  last_report_ms_ = now_ms;
  switch (report_id) {
    case RID_SET_EFFECT: {
      SetEffectReport r;
      if (!read(r, data, len)) return;
      Effect* e = find(r.block);
      if (!e) return;
      if (r.type >= 1 && r.type <= static_cast<uint8_t>(EffectType::Friction))
        e->type = static_cast<EffectType>(r.type);
      e->duration_ms = r.duration_ms;
      e->delay_ms = r.delay_ms;
      e->gain = r.gain;
      e->axis_on = (r.enable & 0x03) != 0;
      // Direction is where the force comes from, clockwise from north: 90 deg
      // is a push from the right, which turns the wheel left. A wheel has one
      // axis, so a direction with no sideways part means "not specified".
      const float s = std::sin(r.direction_cdeg * (PI_F / 18000.0f));
      e->direction = std::fabs(s) < 0.02f ? -1.0f : -s;
      break;
    }
    case RID_SET_ENVELOPE: {
      SetEnvelopeReport r;
      if (!read(r, data, len)) return;
      if (Effect* e = find(r.block)) {
        e->has_envelope = r.attack_ms != 0 || r.fade_ms != 0;
        e->attack_level = r.attack_level;
        e->fade_level = r.fade_level;
        e->attack_ms = r.attack_ms;
        e->fade_ms = r.fade_ms;
      }
      break;
    }
    case RID_SET_CONDITION: {
      SetConditionReport r;
      if (!read(r, data, len)) return;
      if ((r.axis & 0x0F) != 0) return;  // second axis of a joystick effect
      if (Effect* e = find(r.block)) {
        e->center = r.center;
        e->pos_coeff = r.pos_coeff;
        e->neg_coeff = r.neg_coeff;
        e->pos_sat = r.pos_sat;
        e->neg_sat = r.neg_sat;
        e->deadband = r.deadband;
      }
      break;
    }
    case RID_SET_PERIODIC: {
      SetPeriodicReport r;
      if (!read(r, data, len)) return;
      if (Effect* e = find(r.block)) {
        e->magnitude = static_cast<int16_t>(iclamp(r.magnitude, 0, 10000));
        e->offset = r.offset;
        e->phase_cdeg = r.phase_cdeg;
        e->period_ms = r.period_ms;
      }
      break;
    }
    case RID_SET_CONSTANT: {
      SetConstantReport r;
      if (!read(r, data, len)) return;
      if (Effect* e = find(r.block)) e->magnitude = r.magnitude;
      break;
    }
    case RID_SET_RAMP: {
      SetRampReport r;
      if (!read(r, data, len)) return;
      if (Effect* e = find(r.block)) {
        e->magnitude = r.start;
        e->ramp_end = r.end;
      }
      break;
    }
    case RID_EFFECT_OPERATION: {
      EffectOperationReport r;
      if (!read(r, data, len)) return;
      Effect* e = find(r.block);
      if (!e) return;
      if (r.operation == 3) {
        e->playing = false;
        return;
      }
      if (r.operation == 2)
        for (Effect& other : effects_) other.playing = false;
      e->playing = true;
      e->loops = r.loops;
      e->started_ms = paused_ ? paused_at_ms_ : now_ms;
      break;
    }
    case RID_BLOCK_FREE:
      if (len < 1) return;
      if (Effect* e = find(data[0])) std::memset(e, 0, sizeof(*e));
      break;
    case RID_DEVICE_CONTROL:
      if (len < 1) return;
      switch (data[0]) {
        case 1: actuators_ = true; break;
        case 2: actuators_ = false; break;
        case 3:
          for (Effect& e : effects_) e.playing = false;
          break;
        case 4: reset(); break;
        case 5:
          if (!paused_) paused_at_ms_ = now_ms;
          paused_ = true;
          break;
        case 6:
          // Shift the start times so that effects go on where they stopped.
          if (paused_)
            for (Effect& e : effects_) e.started_ms += now_ms - paused_at_ms_;
          paused_ = false;
          break;
        default: break;
      }
      break;
    case RID_DEVICE_GAIN:
      if (len >= 1) device_gain_ = data[0];
      break;
    default: break;
  }
}

PidStateReport EffectEngine::state() const {
  PidStateReport r = {0, 0};
  if (paused_) r.flags |= 1u << 0;
  if (actuators_) r.flags |= 1u << 1;
  r.flags |= (1u << 2) | (1u << 4);  // safety switch closed, actuators powered
  for (int n = 0; n < MAX_EFFECTS; ++n) {
    if (effects_[n].playing) {
      r.block = static_cast<uint8_t>(((n + 1) << 1) | 1);
      break;
    }
  }
  return r;
}

bool EffectEngine::active() const {
  if (!actuators_ || paused_) return false;
  for (const Effect& e : effects_)
    if (e.playing) return true;
  return false;
}

float EffectEngine::envelope(const Effect& e, float magnitude, uint32_t t) {
  if (!e.has_envelope) return magnitude;
  const float level = std::fabs(magnitude);
  float out = level;
  if (e.attack_ms && t < e.attack_ms) {
    out = e.attack_level + (level - e.attack_level) * (float(t) / e.attack_ms);
  } else if (e.fade_ms && !infinite(e.duration_ms) && t + e.fade_ms > e.duration_ms) {
    const float left = t < e.duration_ms ? float(e.duration_ms - t) / e.fade_ms : 0.0f;
    out = e.fade_level + (level - e.fade_level) * left;
  }
  return signf(magnitude) * out;
}

float EffectEngine::condition(const Effect& e, float metric) {
  // All in units of FULL_SCALE. Positive metric, positive coefficient: pushes back.
  const float d = metric - e.center;
  float force = 0.0f;
  if (d > e.deadband) {
    force = (d - e.deadband) * e.pos_coeff / FULL_SCALE;
  } else if (d < -static_cast<float>(e.deadband)) {
    force = (d + e.deadband) * e.neg_coeff / FULL_SCALE;
  }
  // Hosts that leave the saturation field out send 0, meaning no limit.
  const float pos = e.pos_sat ? e.pos_sat : FULL_SCALE;
  const float neg = e.neg_sat ? e.neg_sat : FULL_SCALE;
  return -clampf(force, -neg, pos);
}

GameForce EffectEngine::compute(uint32_t now_ms, const WheelMotion& wheel, const GameGains& g,
                                uint32_t silence_limit_ms) const {
  GameForce total;
  if (!actuators_ || paused_) return total;
  const bool silent = silence_limit_ms != 0 && now_ms - last_report_ms_ > silence_limit_ms;

  for (const Effect& e : effects_) {
    if (!e.playing || !e.axis_on) continue;
    uint32_t t = now_ms - e.started_ms;
    if (t < e.delay_ms) continue;
    t -= e.delay_ms;
    if (!infinite(e.duration_ms)) {
      const uint32_t loops = e.loops == 0 ? 1 : e.loops;
      if (e.loops != 255 && t >= loops * e.duration_ms) continue;
      t %= e.duration_ms;
    }

    const float gain = e.gain / 255.0f;
    float force = 0.0f;
    float cond = 0.0f;
    switch (e.type) {
      case EffectType::Constant:
        if (!silent) force = envelope(e, e.magnitude, t) * g.constant;
        break;
      case EffectType::Ramp: {
        const float x = infinite(e.duration_ms) ? 0.0f : float(t) / e.duration_ms;
        force = envelope(e, e.magnitude + (e.ramp_end - e.magnitude) * x, t) * g.constant;
        break;
      }
      case EffectType::Square:
      case EffectType::Sine:
      case EffectType::Triangle:
      case EffectType::SawUp:
      case EffectType::SawDown: {
        const uint32_t period = e.period_ms ? e.period_ms : 1;
        float x = float(t % period) / period + e.phase_cdeg / 36000.0f;
        x -= std::floor(x);
        float w = 0.0f;
        if (e.type == EffectType::Square) w = x < 0.5f ? 1.0f : -1.0f;
        if (e.type == EffectType::Sine) w = std::sin(TWO_PI_F * x);
        if (e.type == EffectType::Triangle) w = 1.0f - 4.0f * std::fabs(x - 0.5f);
        if (e.type == EffectType::SawUp) w = 2.0f * x - 1.0f;
        if (e.type == EffectType::SawDown) w = 1.0f - 2.0f * x;
        force = (e.offset + w * envelope(e, e.magnitude, t)) * g.periodic;
        break;
      }
      case EffectType::Spring:
        cond = condition(e, wheel.position * FULL_SCALE) * g.spring;
        break;
      case EffectType::Damper:
        cond = condition(e, clampf(wheel.speed / SPEED_FULL, -1, 1) * FULL_SCALE) * g.damper;
        break;
      case EffectType::Inertia:
        cond = condition(e, clampf(wheel.accel / ACCEL_FULL, -1, 1) * FULL_SCALE) * g.inertia;
        break;
      case EffectType::Friction:
        cond = condition(e, clampf(wheel.speed / FRICTION_KNEE, -1, 1) * FULL_SCALE) * g.friction;
        break;
      case EffectType::None: break;
    }
    total.force += force * e.direction * gain / FULL_SCALE;
    total.condition += cond * gain / FULL_SCALE;
  }
  const float device = device_gain_ / 255.0f;
  total.force = clampf(total.force * device, -1.0f, 1.0f);
  total.condition = clampf(total.condition * device, -1.0f, 1.0f);
  return total;
}

}  // namespace srp
