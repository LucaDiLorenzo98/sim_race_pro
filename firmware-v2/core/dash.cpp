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

enum class Kind : uint8_t { Number, Bar, Gear, LapTime, Delta, Tenths };

struct Field {
  uint8_t page;       // bit mask of pages
  const char* name;   // component name in the display project (docs/DISPLAY.md)
  Kind kind;
  int32_t (*value)(const Telemetry&, const DashStatus&);
};

constexpr uint8_t RACE = 1, TIMES = 2, CAR = 4, BASE = 8;

constexpr Field FIELDS[] = {
    {RACE | TIMES, "tGear", Kind::Gear, [](const Telemetry& t, const DashStatus&) -> int32_t { return t.gear; }},
    {RACE | TIMES, "nSpeed", Kind::Number, [](const Telemetry& t, const DashStatus&) -> int32_t { return (t.speed_dkmh + 5) / 10; }},
    {RACE | TIMES, "jRpm", Kind::Bar, [](const Telemetry& t, const DashStatus&) -> int32_t { return t.rpm_max ? iclamp(int32_t(t.rpm) * 100 / t.rpm_max, 0, 100) : 0; }},
    {RACE, "nRpm", Kind::Number, [](const Telemetry& t, const DashStatus&) -> int32_t { return t.rpm / 10 * 10; }},
    {RACE | TIMES, "tDelta", Kind::Delta, [](const Telemetry& t, const DashStatus&) -> int32_t { return t.delta_ms / 10; }},
    {RACE | TIMES, "tLap", Kind::LapTime, [](const Telemetry& t, const DashStatus&) -> int32_t { return int32_t(t.lap_ms / 100 * 100); }},
    {TIMES, "tLast", Kind::LapTime, [](const Telemetry& t, const DashStatus&) -> int32_t { return int32_t(t.last_ms); }},
    {TIMES, "tBest", Kind::LapTime, [](const Telemetry& t, const DashStatus&) -> int32_t { return int32_t(t.best_ms); }},
    {RACE | TIMES, "nPos", Kind::Number, [](const Telemetry& t, const DashStatus&) -> int32_t { return t.position; }},
    {TIMES, "nCars", Kind::Number, [](const Telemetry& t, const DashStatus&) -> int32_t { return t.cars; }},
    {RACE | TIMES, "nLapNo", Kind::Number, [](const Telemetry& t, const DashStatus&) -> int32_t { return t.lap; }},
    {TIMES, "nLaps", Kind::Number, [](const Telemetry& t, const DashStatus&) -> int32_t { return t.laps; }},
    {RACE | CAR, "tFuel", Kind::Tenths, [](const Telemetry& t, const DashStatus&) -> int32_t { return t.fuel_dl; }},
    {RACE | CAR, "tFuelLaps", Kind::Tenths, [](const Telemetry& t, const DashStatus&) -> int32_t { return t.fuel_laps_d; }},
    {RACE | CAR, "nTc", Kind::Number, [](const Telemetry& t, const DashStatus&) -> int32_t { return t.tc_level; }},
    {RACE | CAR, "nAbs", Kind::Number, [](const Telemetry& t, const DashStatus&) -> int32_t { return t.abs_level; }},
    {CAR, "tBias", Kind::Tenths, [](const Telemetry& t, const DashStatus&) -> int32_t { return t.brake_bias_d; }},
    {CAR, "nTyreFL", Kind::Number, [](const Telemetry& t, const DashStatus&) -> int32_t { return t.tyre_c[0]; }},
    {CAR, "nTyreFR", Kind::Number, [](const Telemetry& t, const DashStatus&) -> int32_t { return t.tyre_c[1]; }},
    {CAR, "nTyreRL", Kind::Number, [](const Telemetry& t, const DashStatus&) -> int32_t { return t.tyre_c[2]; }},
    {CAR, "nTyreRR", Kind::Number, [](const Telemetry& t, const DashStatus&) -> int32_t { return t.tyre_c[3]; }},
    {BASE, "nAngle", Kind::Number, [](const Telemetry&, const DashStatus& s) -> int32_t { return int32_t(s.angle_deg + (s.angle_deg < 0 ? -0.5f : 0.5f)); }},
    {BASE, "tTorque", Kind::Tenths, [](const Telemetry&, const DashStatus& s) -> int32_t { return int32_t(s.torque_nm * 10.0f); }},
    {RACE | BASE, "nGain", Kind::Number, [](const Telemetry&, const DashStatus& s) -> int32_t { return s.gain_pct; }},
    {BASE, "jThrottle", Kind::Bar, [](const Telemetry&, const DashStatus& s) -> int32_t { return s.axis[0] * 100 / 65535; }},
    {BASE, "jBrake", Kind::Bar, [](const Telemetry&, const DashStatus& s) -> int32_t { return s.axis[1] * 100 / 65535; }},
    {BASE, "jClutch", Kind::Bar, [](const Telemetry&, const DashStatus& s) -> int32_t { return s.axis[2] * 100 / 65535; }},
    {BASE, "nState", Kind::Number, [](const Telemetry&, const DashStatus& s) -> int32_t { return int32_t(s.state); }},
    {RACE | TIMES | CAR | BASE, "nFault", Kind::Number, [](const Telemetry&, const DashStatus& s) -> int32_t { return int32_t(s.faults); }},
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
    case Kind::Delta:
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
    if (valid_[n] && sent_[n] == v) continue;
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
