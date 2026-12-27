// The game-facing HID interface: report descriptor, wire structs and the
// USB PID (force feedback) effect engine.
#pragma once
#include "protocol.h"

namespace srp {

constexpr int MAX_EFFECTS = 24;

enum ReportId : uint8_t {
  // input
  RID_JOYSTICK = 1,
  RID_PID_STATE = 2,
  // output
  RID_SET_EFFECT = 1,
  RID_SET_ENVELOPE = 2,
  RID_SET_CONDITION = 3,
  RID_SET_PERIODIC = 4,
  RID_SET_CONSTANT = 5,
  RID_SET_RAMP = 6,
  RID_EFFECT_OPERATION = 10,
  RID_BLOCK_FREE = 11,
  RID_DEVICE_CONTROL = 12,
  RID_DEVICE_GAIN = 13,
  // feature
  RID_CREATE_EFFECT = 17,
  RID_BLOCK_LOAD = 18,
  RID_POOL = 19,
};

enum class EffectType : uint8_t {  // order of the usages in the descriptor
  None = 0, Constant, Ramp, Square, Sine, Triangle, SawUp, SawDown,
  Spring, Damper, Inertia, Friction,
};

extern const uint8_t GAME_REPORT_DESCRIPTOR[];
extern const uint16_t GAME_REPORT_DESCRIPTOR_SIZE;
extern const uint8_t CONFIG_REPORT_DESCRIPTOR[];
extern const uint16_t CONFIG_REPORT_DESCRIPTOR_SIZE;

#pragma pack(push, 1)
// Report bodies, without the leading report id.
struct JoystickReport {
  int16_t steering;                           // X
  uint16_t throttle, brake, clutch, handbrake;  // Y, Z, Rx, slider
  uint32_t buttons;
  uint8_t hat;                                // 0 = centred, 1..8 clockwise from up
};
struct PidStateReport { uint8_t flags; uint8_t block; };

struct SetEffectReport {
  uint8_t block, type;
  uint16_t duration_ms, repeat_ms, sample_ms, delay_ms;
  uint8_t gain, trigger;
  uint8_t enable;                             // bit 0 X axis, bit 1 direction
  uint16_t direction_cdeg;
};
struct SetEnvelopeReport {
  uint8_t block;
  uint16_t attack_level, fade_level;
  uint32_t attack_ms, fade_ms;
};
struct SetConditionReport {
  uint8_t block, axis;
  int16_t center, pos_coeff, neg_coeff;
  uint16_t pos_sat, neg_sat, deadband;
};
struct SetPeriodicReport {
  uint8_t block;
  uint16_t magnitude;
  int16_t offset;
  uint16_t phase_cdeg;
  uint32_t period_ms;
};
struct SetConstantReport { uint8_t block; int16_t magnitude; };
struct SetRampReport { uint8_t block; int16_t start, end; };
struct EffectOperationReport { uint8_t block, operation, loops; };
struct CreateEffectReport { uint8_t type; uint16_t byte_count; };
struct BlockLoadReport { uint8_t block, status; uint16_t free_bytes; };
struct PoolReport { uint16_t size; uint8_t simultaneous, flags; };
#pragma pack(pop)

struct WheelMotion {
  float position;  // -1..1 over the steering range, clockwise positive
  float speed;     // deg/s
  float accel;     // deg/s^2
};

struct GameGains {
  float constant = 1, periodic = 1, spring = 1, damper = 1, friction = 1, inertia = 1;
};

struct GameForce {
  float force = 0;      // constant, ramp and periodic, clockwise positive, 1 = full scale
  float condition = 0;  // spring, damper, friction, inertia
};

class EffectEngine {
 public:
  // Report bodies from the PC, without the report id. Short reports are ignored.
  void on_output(uint8_t report_id, const uint8_t* data, size_t len, uint32_t now_ms);
  void on_feature(uint8_t report_id, const uint8_t* data, size_t len);
  size_t get_feature(uint8_t report_id, uint8_t* out, size_t max);
  PidStateReport state() const;
  void reset();

  GameForce compute(uint32_t now_ms, const WheelMotion& wheel, const GameGains& gains,
                    uint32_t silence_limit_ms) const;
  bool active() const;  // at least one effect is playing

 private:
  struct Effect {
    EffectType type;
    bool playing, axis_on;
    uint8_t gain, loops;
    uint16_t duration_ms, delay_ms;
    float direction;     // -1..1, multiplies constant, ramp and periodic forces
    uint32_t started_ms;
    int16_t magnitude, ramp_end, offset;
    uint16_t phase_cdeg;
    uint32_t period_ms;
    bool has_envelope;
    uint16_t attack_level, fade_level;
    uint32_t attack_ms, fade_ms;
    int16_t center, pos_coeff, neg_coeff;
    uint16_t pos_sat, neg_sat, deadband;
  };
  Effect* find(uint8_t block);
  static float envelope(const Effect& e, float magnitude, uint32_t t);
  static float condition(const Effect& e, float metric);

  Effect effects_[MAX_EFFECTS] = {};
  uint8_t device_gain_ = 255;
  bool actuators_ = true, paused_ = false;
  uint32_t paused_at_ms_ = 0;
  uint32_t last_report_ms_ = 0;
  BlockLoadReport block_load_ = {0, 3, 0};
};

}  // namespace srp
