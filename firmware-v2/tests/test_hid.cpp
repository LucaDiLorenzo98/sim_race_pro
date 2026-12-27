#include <map>
#include <set>
#include <string>

#include "check.h"
#include "hid_ffb.h"

using namespace srp;

namespace {

// Minimal HID report descriptor parser.
struct Parsed {
  std::map<std::pair<char, int>, int> bits;                      // {I/O/F, report id} -> size
  std::map<std::pair<char, int>, std::set<uint32_t>> usages;     // usages and collections seen
  std::map<std::pair<char, int>, uint32_t> top;                  // collection right below the application
  bool balanced = false, ranges_ok = true;
};

Parsed parse(const uint8_t* d, size_t n) {
  Parsed p;
  uint32_t page = 0, size = 0, count = 0, id = 0;
  int64_t lo = 0, hi = 0;
  std::vector<uint32_t> usage, stack;
  size_t k = 0;
  while (k < n) {
    const uint8_t head = d[k++];
    const int len = (head & 3) == 3 ? 4 : head & 3;
    uint32_t v = 0;
    for (int b = 0; b < len; ++b) v |= uint32_t(d[k++]) << (8 * b);
    const int32_t sv = len == 1 ? int8_t(v) : len == 2 ? int16_t(v) : int32_t(v);
    switch (head & 0xFC) {
      case 0x04: page = v; break;
      case 0x14: lo = sv; break;
      case 0x24: hi = sv; break;
      case 0x74: size = v; break;
      case 0x94: count = v; break;
      case 0x84: id = v; break;
      case 0x08: usage.push_back(len == 4 ? v : (page << 16) | v); break;
      case 0x18: case 0x28: break;
      case 0xA0: stack.push_back(usage.empty() ? 0 : usage.back()); usage.clear(); break;
      case 0xC0: stack.pop_back(); usage.clear(); break;
      case 0x80: case 0x90: case 0xB0: {
        const char kind = (head & 0xFC) == 0x80 ? 'I' : (head & 0xFC) == 0x90 ? 'O' : 'F';
        const auto key = std::make_pair(kind, int(id));
        p.bits[key] += int(size * count);
        for (uint32_t u : usage) p.usages[key].insert(u);
        for (uint32_t u : stack) p.usages[key].insert(u);
        if (stack.size() > 1) p.top[key] = stack[1];
        if (!(v & 1) && size < 32 && (lo > hi || hi >= (int64_t(1) << size))) p.ranges_ok = false;
        usage.clear();
        break;
      }
      default: break;
    }
  }
  p.balanced = stack.empty() && k == n;
  return p;
}

template <typename T>
void out(EffectEngine& e, uint8_t id, const T& r, uint32_t now = 0) {
  e.on_output(id, reinterpret_cast<const uint8_t*>(&r), sizeof(T), now);
}

uint8_t create(EffectEngine& e, EffectType type, uint16_t duration = 0xFFFF, uint16_t direction = 27000) {
  const CreateEffectReport c{uint8_t(type), 0};
  e.on_feature(RID_CREATE_EFFECT, reinterpret_cast<const uint8_t*>(&c), sizeof(c));
  BlockLoadReport load{};
  e.get_feature(RID_BLOCK_LOAD, reinterpret_cast<uint8_t*>(&load), sizeof(load));
  if (load.status != 1) return 0;
  SetEffectReport s{};
  s.block = load.block;
  s.type = uint8_t(type);
  s.duration_ms = duration;
  s.gain = 255;
  s.enable = 3;
  s.direction_cdeg = direction;
  out(e, RID_SET_EFFECT, s);
  return load.block;
}
void start(EffectEngine& e, uint8_t block, uint32_t now = 0, uint8_t loops = 1) {
  out(e, RID_EFFECT_OPERATION, EffectOperationReport{block, 1, loops}, now);
}

const WheelMotion STILL{0, 0, 0};

}  // namespace

TEST(descriptor_matches_structs) {
  const Parsed p = parse(GAME_REPORT_DESCRIPTOR, GAME_REPORT_DESCRIPTOR_SIZE);
  CHECK(p.balanced);
  CHECK(p.ranges_ok);
  auto bytes = [&](char kind, int id) {
    const auto it = p.bits.find({kind, id});
    return it == p.bits.end() ? -1 : it->second % 8 ? -2 : it->second / 8;
  };
  CHECK(bytes('I', RID_JOYSTICK) == sizeof(JoystickReport));
  CHECK(bytes('I', RID_PID_STATE) == sizeof(PidStateReport));
  CHECK(bytes('O', RID_SET_EFFECT) == sizeof(SetEffectReport));
  CHECK(bytes('O', RID_SET_ENVELOPE) == sizeof(SetEnvelopeReport));
  CHECK(bytes('O', RID_SET_CONDITION) == sizeof(SetConditionReport));
  CHECK(bytes('O', RID_SET_PERIODIC) == sizeof(SetPeriodicReport));
  CHECK(bytes('O', RID_SET_CONSTANT) == sizeof(SetConstantReport));
  CHECK(bytes('O', RID_SET_RAMP) == sizeof(SetRampReport));
  CHECK(bytes('O', RID_EFFECT_OPERATION) == sizeof(EffectOperationReport));
  CHECK(bytes('O', RID_BLOCK_FREE) == 1);
  CHECK(bytes('O', RID_DEVICE_CONTROL) == 1);
  CHECK(bytes('O', RID_DEVICE_GAIN) == 1);
  CHECK(bytes('F', RID_CREATE_EFFECT) == sizeof(CreateEffectReport));
  CHECK(bytes('F', RID_BLOCK_LOAD) == sizeof(BlockLoadReport));
  CHECK(bytes('F', RID_POOL) == sizeof(PoolReport));

  const Parsed c = parse(CONFIG_REPORT_DESCRIPTOR, CONFIG_REPORT_DESCRIPTOR_SIZE);
  CHECK(c.balanced);
  CHECK(c.bits.at({'I', 0}) == 512);
  CHECK(c.bits.at({'O', 0}) == 512);
}

TEST(descriptor_has_what_hosts_look_for) {
  // The reports and fields that the Linux driver (hid-pidff.c) refuses to work
  // without. Windows documents no list, but uses the same PID 1.0 usages.
  const Parsed p = parse(GAME_REPORT_DESCRIPTOR, GAME_REPORT_DESCRIPTOR_SIZE);
  struct Need { char kind; int id; uint32_t report; std::vector<uint32_t> fields; };
  const std::vector<Need> needs = {
      {'O', RID_SET_EFFECT, 0x21, {0x22, 0x25, 0x50, 0x52, 0x53, 0x54, 0x55, 0x56, 0x57, 0xA7}},
      {'O', RID_EFFECT_OPERATION, 0x77, {0x22, 0x78, 0x79, 0x7B, 0x7C}},
      {'O', RID_DEVICE_GAIN, 0x7D, {0x7E}},
      {'F', RID_POOL, 0x7F, {0x80, 0x83, 0xA9}},
      {'F', RID_BLOCK_LOAD, 0x89, {0x22, 0x8B, 0x8C, 0x8D, 0x8E, 0xAC}},
      {'O', RID_BLOCK_FREE, 0x90, {0x22}},
      {'O', RID_DEVICE_CONTROL, 0x95, {0x96, 0x97, 0x98, 0x99, 0x9A, 0x9B, 0x9C}},
      {'F', RID_CREATE_EFFECT, 0xAB, {0x25}},
      {'O', RID_SET_ENVELOPE, 0x5A, {0x22, 0x5B, 0x5C, 0x5D, 0x5E}},
      {'O', RID_SET_CONDITION, 0x5F, {0x22, 0x23, 0x60, 0x61, 0x62, 0x63, 0x64, 0x65}},
      {'O', RID_SET_PERIODIC, 0x6E, {0x22, 0x6F, 0x70, 0x71, 0x72}},
      {'O', RID_SET_CONSTANT, 0x73, {0x22, 0x70}},
      {'O', RID_SET_RAMP, 0x74, {0x22, 0x75, 0x76}},
  };
  for (const Need& n : needs) {
    const auto key = std::make_pair(n.kind, n.id);
    CHECK(p.top.count(key) && p.top.at(key) == (0x000F0000u | n.report));
    for (uint32_t f : n.fields) CHECK(p.usages.count(key) && p.usages.at(key).count(0x000F0000u | f));
  }
}

TEST(constant_force_direction_and_gain) {
  EffectEngine e;
  const uint8_t b = create(e, EffectType::Constant, 0xFFFF, 27000);
  CHECK(b != 0);
  out(e, RID_SET_CONSTANT, SetConstantReport{b, 5000});
  CHECK(e.compute(0, STILL, {}, 0).force == 0.0f);  // not started
  start(e, b);
  CHECK_NEAR(e.compute(1, STILL, {}, 0).force, 0.5, 1e-3);  // from the left pushes right
  const uint8_t b2 = create(e, EffectType::Constant, 0xFFFF, 9000);
  out(e, RID_SET_CONSTANT, SetConstantReport{b2, 5000});
  start(e, b2);
  CHECK_NEAR(e.compute(1, STILL, {}, 0).force, 0.0, 1e-3);  // opposite effects cancel
  out(e, RID_BLOCK_FREE, b2);
  const uint8_t gain = 128;
  out(e, RID_DEVICE_GAIN, gain);
  CHECK_NEAR(e.compute(1, STILL, {}, 0).force, 0.25, 2e-3);
  const uint8_t stop_all = 3;
  out(e, RID_DEVICE_CONTROL, stop_all);
  CHECK(!e.active());
}

TEST(silent_game_loses_constant_force) {
  EffectEngine e;
  const uint8_t b = create(e, EffectType::Constant);
  out(e, RID_SET_CONSTANT, SetConstantReport{b, 10000}, 100);
  start(e, b, 100);
  CHECK(e.compute(5000, STILL, {}, 5000).force == 1.0f);
  CHECK(e.compute(5200, STILL, {}, 5000).force == 0.0f);
  out(e, RID_SET_CONSTANT, SetConstantReport{b, 10000}, 5300);
  CHECK(e.compute(5301, STILL, {}, 5000).force == 1.0f);
}

TEST(timing_loops_and_pause) {
  EffectEngine e;
  const uint8_t b = create(e, EffectType::Constant, 100);
  out(e, RID_SET_CONSTANT, SetConstantReport{b, 10000});
  start(e, b, 1000, 2);
  CHECK(e.compute(1199, STILL, {}, 0).force == 1.0f);
  CHECK(e.compute(1200, STILL, {}, 0).force == 0.0f);
  start(e, b, 2000, 1);
  const uint8_t pause = 5, go_on = 6;
  out(e, RID_DEVICE_CONTROL, pause, 2050);
  CHECK(e.compute(2060, STILL, {}, 0).force == 0.0f);
  out(e, RID_DEVICE_CONTROL, go_on, 3050);
  CHECK(e.compute(3090, STILL, {}, 0).force == 1.0f);
  CHECK(e.compute(3101, STILL, {}, 0).force == 0.0f);
}

TEST(envelope_ramp_and_periodic) {
  EffectEngine e;
  uint8_t b = create(e, EffectType::Constant, 1000);
  out(e, RID_SET_CONSTANT, SetConstantReport{b, 10000});
  out(e, RID_SET_ENVELOPE, SetEnvelopeReport{b, 0, 0, 200, 200});
  start(e, b);
  CHECK_NEAR(e.compute(100, STILL, {}, 0).force, 0.5, 1e-3);
  CHECK_NEAR(e.compute(500, STILL, {}, 0).force, 1.0, 1e-3);
  CHECK_NEAR(e.compute(900, STILL, {}, 0).force, 0.5, 1e-3);
  e.reset();

  b = create(e, EffectType::Ramp, 1000);
  out(e, RID_SET_RAMP, SetRampReport{b, -10000, 10000});
  start(e, b);
  CHECK_NEAR(e.compute(250, STILL, {}, 0).force, -0.5, 1e-3);
  e.reset();

  b = create(e, EffectType::Sine);
  out(e, RID_SET_PERIODIC, SetPeriodicReport{b, 8000, 0, 0, 100});
  start(e, b);
  CHECK_NEAR(e.compute(25, STILL, {}, 0).force, 0.8, 1e-3);
  CHECK_NEAR(e.compute(75, STILL, {}, 0).force, -0.8, 1e-3);
}

TEST(conditions_push_back) {
  EffectEngine e;
  const uint8_t b = create(e, EffectType::Spring);
  SetConditionReport c{b, 0, 0, 10000, 10000, 4000, 4000, 1000};
  out(e, RID_SET_CONDITION, c);
  start(e, b);
  CHECK(e.compute(1, {0.05f, 0, 0}, {}, 0).condition == 0.0f);           // dead band
  CHECK_NEAR(e.compute(1, {0.30f, 0, 0}, {}, 0).condition, -0.2, 1e-3);  // right of centre: left
  CHECK_NEAR(e.compute(1, {-0.30f, 0, 0}, {}, 0).condition, 0.2, 1e-3);
  CHECK_NEAR(e.compute(1, {1.0f, 0, 0}, {}, 0).condition, -0.4, 1e-3);   // saturation
  e.reset();
  const uint8_t d = create(e, EffectType::Damper);
  out(e, RID_SET_CONDITION, SetConditionReport{d, 0, 0, 10000, 10000, 10000, 10000, 0});
  start(e, d);
  CHECK(e.compute(1, {0, 360, 0}, {}, 0).condition < -0.4f);
  CHECK(e.compute(1, {0, -360, 0}, {}, 0).condition > 0.4f);
}

TEST(pool_fills_and_survives_garbage) {
  EffectEngine e;
  for (int n = 0; n < MAX_EFFECTS; ++n) CHECK(create(e, EffectType::Sine) == n + 1);
  CHECK(create(e, EffectType::Sine) == 0);
  BlockLoadReport load{};
  e.get_feature(RID_BLOCK_LOAD, reinterpret_cast<uint8_t*>(&load), sizeof(load));
  CHECK(load.status == 2);
  // Any bytes a host might send must be harmless.
  uint32_t seed = 1;
  auto rnd = [&] { return seed = seed * 1664525u + 1013904223u, uint8_t(seed >> 24); };
  for (int n = 0; n < 20000; ++n) {
    uint8_t data[64];
    for (uint8_t& x : data) x = rnd();
    data[0] = uint8_t(rnd() % 26);
    const size_t len = rnd() % 65;
    if (n % 5 == 0) e.on_feature(uint8_t(rnd() % 20), data, len);
    else e.on_output(uint8_t(rnd() % 15), data, len, uint32_t(n));
    const GameForce f = e.compute(uint32_t(n), {0.3f, 100, 500}, {}, 5000);
    if (!(std::fabs(f.force) <= 1.0f && std::fabs(f.condition) <= 1.0f)) {
      CHECK(!"force out of range");
      break;
    }
  }
}
