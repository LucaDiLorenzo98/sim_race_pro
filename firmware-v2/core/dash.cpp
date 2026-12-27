#include "dash.h"

#include <cstdio>
#include <cstring>

#include "util.h"

namespace srp {

void rev_lights(const Telemetry& t, bool fresh, const Params& p, uint32_t now_ms,
                float out[LED_COUNT]) {
  for (int n = 0; n < LED_COUNT; ++n) out[n] = 0.0f;
  if (!fresh || t.rpm_max == 0 || (t.flags & TEL_PAUSED)) return;
  const float level = p.f(P_leds_brightness);
  const float rev = float(t.rpm) / t.rpm_max;
  const bool blink_phase = (now_ms / 60) % 2 == 0;

  if (t.flags & TEL_PIT_LIMITER) {  // two halves alternating
    const bool left = (now_ms / 250) % 2 == 0;
    for (int n = 0; n < LED_COUNT; ++n) out[n] = (n < LED_COUNT / 2) == left ? level : 0.0f;
    return;
  }
  if ((t.flags & TEL_SHIFT_NOW) || rev >= p.f(P_leds_blink)) {
    for (int n = 0; n < LED_COUNT; ++n) out[n] = blink_phase ? level : 0.0f;
    return;
  }
  const float start = p.f(P_leds_start);
  const float span = std::fmax(p.f(P_leds_blink) - start, 0.01f);
  // The first LED lights at start, the last one a step before the blink point.
  const float lit = rev < start ? 0.0f : 1.0f + (rev - start) / span * LED_COUNT;
  for (int n = 0; n < LED_COUNT; ++n)
    if (lit >= n + 1) out[n] = level;
}

namespace {

enum class Kind : uint8_t { Number, Bar, Gear, LapTime, Signed, Tenths };

struct Field {
  uint8_t page;       // bit mask of pages
  const char* name;   // component name in the display project (docs/HARDWARE.md)
  Kind kind;
  bool optional;      // not sent while it has never been other than zero
  int32_t (*value)(const Telemetry&, const DashStatus&);
};

constexpr uint8_t RACE = 1, CAR = 2, PEDALS = 4, FORCE = 8;

constexpr Field FIELDS[] = {
    {RACE | CAR, "nLive", Kind::Number, false, [](const Telemetry&, const DashStatus& s) -> int32_t { return s.live; }},
    {RACE | CAR, "tGear", Kind::Gear, false, [](const Telemetry& t, const DashStatus&) -> int32_t { return t.gear; }},
    {RACE | CAR, "nSpeed", Kind::Number, false, [](const Telemetry& t, const DashStatus&) -> int32_t { return (t.speed_dkmh + 5) / 10; }},
    {RACE | CAR, "nRpm", Kind::Number, false, [](const Telemetry& t, const DashStatus&) -> int32_t { return t.rpm / 10 * 10; }},
    {RACE | CAR, "jRpm", Kind::Bar, false, [](const Telemetry& t, const DashStatus&) -> int32_t { return t.rpm_max ? iclamp(int32_t(t.rpm) * 100 / t.rpm_max, 0, 100) : 0; }},
    {RACE, "jThrottle", Kind::Bar, false, [](const Telemetry& t, const DashStatus&) -> int32_t { return t.throttle * 100 / 255; }},
    {RACE, "jBrake", Kind::Bar, false, [](const Telemetry& t, const DashStatus&) -> int32_t { return t.brake * 100 / 255; }},
    {RACE, "nAbs", Kind::Number, false, [](const Telemetry& t, const DashStatus&) -> int32_t { return (t.flags & TEL_ABS) ? 1 : 0; }},
    {RACE, "nTc", Kind::Number, false, [](const Telemetry& t, const DashStatus&) -> int32_t { return (t.flags & TEL_TC) ? 1 : 0; }},
    {CAR, "nRpmMax", Kind::Number, false, [](const Telemetry& t, const DashStatus&) -> int32_t { return t.rpm_max; }},
    {CAR, "tLatG", Kind::Signed, false, [](const Telemetry& t, const DashStatus&) -> int32_t { return t.lat_g_cg; }},
    {PEDALS, "jThrottle", Kind::Bar, false, [](const Telemetry&, const DashStatus& s) -> int32_t { return s.axis[0] * 100 / 65535; }},
    {PEDALS, "nThrottle", Kind::Number, false, [](const Telemetry&, const DashStatus& s) -> int32_t { return s.axis[0] * 100 / 65535; }},
    {PEDALS, "jBrake", Kind::Bar, false, [](const Telemetry&, const DashStatus& s) -> int32_t { return s.axis[1] * 100 / 65535; }},
    {PEDALS, "nBrake", Kind::Number, false, [](const Telemetry&, const DashStatus& s) -> int32_t { return s.axis[1] * 100 / 65535; }},
    {PEDALS, "jClutch", Kind::Bar, false, [](const Telemetry&, const DashStatus& s) -> int32_t { return s.axis[2] * 100 / 65535; }},
    {PEDALS, "nClutch", Kind::Number, false, [](const Telemetry&, const DashStatus& s) -> int32_t { return s.axis[2] * 100 / 65535; }},
    {FORCE, "tTorque", Kind::Tenths, false, [](const Telemetry&, const DashStatus& s) -> int32_t { return int32_t(s.torque_nm * 10.0f); }},
    {FORCE, "jTorque", Kind::Bar, false, [](const Telemetry&, const DashStatus& s) -> int32_t { return s.limit_nm > 0 ? iclamp(int32_t(50.0f + s.torque_nm / s.limit_nm * 50.0f), 0, 100) : 50; }},
    {FORCE, "nGain", Kind::Number, false, [](const Telemetry&, const DashStatus& s) -> int32_t { return s.gain_pct; }},
    {FORCE, "tLimit", Kind::Tenths, false, [](const Telemetry&, const DashStatus& s) -> int32_t { return int32_t(s.limit_nm * 10.0f + 0.5f); }},
    {FORCE, "nRange", Kind::Number, false, [](const Telemetry&, const DashStatus& s) -> int32_t { return int32_t(s.range_deg + 0.5f); }},
    {RACE | CAR | FORCE, "nAngle", Kind::Number, false, [](const Telemetry&, const DashStatus& s) -> int32_t { return int32_t(s.angle_deg + (s.angle_deg < 0 ? -0.5f : 0.5f)); }},
    {FORCE, "nState", Kind::Number, false, [](const Telemetry&, const DashStatus& s) -> int32_t { return int32_t(s.state); }},
    {RACE | CAR | PEDALS | FORCE, "nFault", Kind::Number, false, [](const Telemetry&, const DashStatus& s) -> int32_t { return int32_t(s.faults); }},
    // Sent only once the PC provides them.
    {RACE, "tDelta", Kind::Signed, true, [](const Telemetry& t, const DashStatus&) -> int32_t { return t.delta_ms / 10; }},
    {RACE, "tLap", Kind::LapTime, true, [](const Telemetry& t, const DashStatus&) -> int32_t { return int32_t(t.lap_ms / 100 * 100); }},
    {RACE, "nPos", Kind::Number, true, [](const Telemetry& t, const DashStatus&) -> int32_t { return t.position; }},
    {RACE, "nLapNo", Kind::Number, true, [](const Telemetry& t, const DashStatus&) -> int32_t { return t.lap; }},
    {CAR, "tLast", Kind::LapTime, true, [](const Telemetry& t, const DashStatus&) -> int32_t { return int32_t(t.last_ms); }},
    {CAR, "tBest", Kind::LapTime, true, [](const Telemetry& t, const DashStatus&) -> int32_t { return int32_t(t.best_ms); }},
    {CAR, "tFuel", Kind::Tenths, true, [](const Telemetry& t, const DashStatus&) -> int32_t { return t.fuel_dl; }},
    {CAR, "tFuelLaps", Kind::Tenths, true, [](const Telemetry& t, const DashStatus&) -> int32_t { return t.fuel_laps_d; }},
    {CAR, "tBias", Kind::Tenths, true, [](const Telemetry& t, const DashStatus&) -> int32_t { return t.brake_bias_d; }},
    {CAR, "nTyreFL", Kind::Number, true, [](const Telemetry& t, const DashStatus&) -> int32_t { return t.tyre_c[0]; }},
    {CAR, "nTyreFR", Kind::Number, true, [](const Telemetry& t, const DashStatus&) -> int32_t { return t.tyre_c[1]; }},
    {CAR, "nTyreRL", Kind::Number, true, [](const Telemetry& t, const DashStatus&) -> int32_t { return t.tyre_c[2]; }},
    {CAR, "nTyreRR", Kind::Number, true, [](const Telemetry& t, const DashStatus&) -> int32_t { return t.tyre_c[3]; }},
};
constexpr int FIELD_COUNT = sizeof(FIELDS) / sizeof(FIELDS[0]);
constexpr size_t COMMAND_MAX = 40;

int format(const Field& f, int32_t v, char* out) {
  const char* name = f.name;
  const auto u = static_cast<unsigned long>(v < 0 ? -v : v);
  const char* sign = v < 0 ? "-" : "";
  switch (f.kind) {
    case Kind::Number:
    case Kind::Bar:
      return std::snprintf(out, COMMAND_MAX, "%s.val=%ld", name, static_cast<long>(v));
    case Kind::Gear:
      if (v < 0) return std::snprintf(out, COMMAND_MAX, "%s.txt=\"R\"", name);
      if (v == 0) return std::snprintf(out, COMMAND_MAX, "%s.txt=\"N\"", name);
      return std::snprintf(out, COMMAND_MAX, "%s.txt=\"%lu\"", name, u);
    case Kind::LapTime:
      if (v <= 0) return std::snprintf(out, COMMAND_MAX, "%s.txt=\"-:--.---\"", name);
      return std::snprintf(out, COMMAND_MAX, "%s.txt=\"%lu:%02lu.%03lu\"", name, u / 60000,
                           u / 1000 % 60, u % 1000);
    case Kind::Signed:
      return std::snprintf(out, COMMAND_MAX, "%s.txt=\"%s%lu.%02lu\"", name, v < 0 ? "-" : "+",
                           u / 100, u % 100);
    case Kind::Tenths:
      return std::snprintf(out, COMMAND_MAX, "%s.txt=\"%s%lu.%lu\"", name, sign, u / 10, u % 10);
  }
  return 0;
}

}  // namespace

void Display::invalidate() {
  static_assert(FIELD_COUNT <= FIELD_MAX);
  std::memset(valid_, 0, sizeof(valid_));
  page_ = brightness_ = -1;
}

size_t Display::update(const Telemetry& t, bool fresh, const DashStatus& s, const Params& p,
                       char* out, size_t max) {
  static const Telemetry EMPTY = {};
  const Telemetry& shown = fresh ? t : EMPTY;
  size_t used = 0;
  auto send = [&](const char* text, int len) {
    if (len <= 0 || used + static_cast<size_t>(len) + 3 > max) return false;
    std::memcpy(out + used, text, static_cast<size_t>(len));
    used += static_cast<size_t>(len);
    for (int n = 0; n < 3; ++n) out[used++] = '\xFF';  // end of command
    return true;
  };

  char text[COMMAND_MAX];
  if (brightness_ != p.i(P_display_brightness)) {
    if (send(text, std::snprintf(text, sizeof(text), "dim=%ld",
                                 static_cast<long>(p.i(P_display_brightness)))))
      brightness_ = p.i(P_display_brightness);
  }
  if (page_ != p.i(P_display_page)) {
    if (send(text, std::snprintf(text, sizeof(text), "page %ld",
                                 static_cast<long>(p.i(P_display_page))))) {
      page_ = p.i(P_display_page);
      std::memset(valid_, 0, sizeof(valid_));  // components start from their defaults
      next_ = 0;
    }
  }
  // Round robin, so that a fast-changing field cannot starve the others.
  for (int k = 0; k < FIELD_COUNT; ++k) {
    const int n = (next_ + k) % FIELD_COUNT;
    if (!(FIELDS[n].page & (1u << page_))) continue;
    const int32_t v = FIELDS[n].value(shown, s);
    if (valid_[n] ? sent_[n] == v : FIELDS[n].optional && v == 0) continue;
    if (!send(text, format(FIELDS[n], v, text))) {
      next_ = n;
      break;
    }
    sent_[n] = v;
    valid_[n] = true;
  }
  return used;
}

}  // namespace srp
