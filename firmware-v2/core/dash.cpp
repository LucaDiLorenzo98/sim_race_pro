#include "dash.h"

#include <cstdio>
#include <cstring>

#include "dash_layout.h"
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

using namespace layout;

constexpr int TEXT_COUNT = sizeof(TEXTS) / sizeof(TEXTS[0]);
constexpr int BAR_COUNT = sizeof(BARS) / sizeof(BARS[0]);
constexpr uint32_t POPUP_MS = 1500;
// A full-screen picture keeps the display busy, and its input buffer is only 1 KB.
constexpr uint32_t PAGE_DRAW_MS = 300;

struct Look {
  char text[24] = "";
  Ink ink = Ink::White;
  void set(Ink color, const char* words) { set(color, "%s", words); }
  template <typename... A>
  void set(Ink color, const char* format, A... args) {
    ink = color;
    std::snprintf(text, sizeof(text), format, args...);
  }
  void number(int32_t v, Ink color = Ink::White) { set(color, "%ld", static_cast<long>(v)); }
  void tenths(int32_t v, Ink color = Ink::White) {
    const long a = v < 0 ? -v : v;
    set(color, "%s%ld.%ld", v < 0 ? "-" : "", a / 10, a % 10);
  }
  void missing() { set(Ink::Dim, "-"); }
};

int32_t rounded(float v) { return static_cast<int32_t>(v + (v < 0 ? -0.5f : 0.5f)); }

void lap_time(Look& l, uint32_t ms, Ink ink, bool running) {
  if (ms == 0) return l.set(Ink::Dim, "-:--.---");
  const unsigned long m = ms / 60000, s = ms / 1000 % 60, rest = ms % 1000;
  if (m > 99) return l.missing();
  if (running) return l.set(ink, "%lu:%02lu.%lu", m, s, rest / 100);
  l.set(ink, "%lu:%02lu.%03lu", m, s, rest);
}

void tyre(Look& l, uint8_t c) {
  if (c == 0) return l.missing();
  l.number(c, c < 75 ? Ink::OnBlue : c <= 105 ? Ink::OnGreen : Ink::OnRed);
}

void mode(Look& l, const Telemetry& t, const DashStatus& s, bool gain_popup) {
  if (s.faults) return l.set(Ink::OnRed, "ERRORE");
  if (gain_popup) return l.set(Ink::OnYellow, "FFB %d%%", s.gain_pct);
  if (!s.live) return l.set(Ink::Dim, "ATTESA");
  if (t.flags & TEL_PAUSED) return l.set(Ink::Dim, "PAUSA");
  if (t.flags & TEL_PIT_LIMITER) return l.set(Ink::OnYellow, "PIT");
  if (s.state != State::Active) return l.set(Ink::Yellow, "FFB OFF");
  if (t.flags & TEL_BOOST) return l.set(Ink::OnGreen, "BOOST");
  l.set(Ink::White, "RACE");
}

void state(Look& l, State s) {
  switch (s) {
    case State::Boot: return l.set(Ink::Dim, "AVVIO");
    case State::Disabled: return l.set(Ink::Yellow, "SPENTO");
    case State::Calibrating: return l.set(Ink::OnYellow, "CALIBRA");
    case State::Aligning: return l.set(Ink::OnYellow, "ALLINEA");
    case State::Active: return l.set(Ink::OnGreen, "ATTIVO");
    case State::Fault: return l.set(Ink::OnRed, "ERRORE");
  }
}

void fault(Look& l, uint32_t faults) {
  static const char* const NAMES[] = {"24V BASSI", "24V ALTI",  "CORRENTE",  "DRIVER",
                                      "CALDO",     "ENCODER",   "VELOCITA",  "BLOCCATO",
                                      "CALIBRAZ.", "RITARDO",   "MEMORIA"};
  if (!faults) return l.set(Ink::Green, "OK");
  for (unsigned n = 0; n < sizeof(NAMES) / sizeof(NAMES[0]); ++n)
    if (faults & (1u << n)) return l.set(Ink::OnRed, "%s", NAMES[n]);
  l.set(Ink::OnRed, "ERRORE");
}

void compound(Look& l, Compound c) {
  switch (c) {
    case Compound::Soft: return l.set(Ink::Red, "S");
    case Compound::Medium: return l.set(Ink::Yellow, "M");
    case Compound::Hard: return l.set(Ink::White, "H");
    case Compound::Intermediate: return l.set(Ink::Green, "I");
    case Compound::Wet: return l.set(Ink::OnBlue, "W");
    default: return l.missing();
  }
}

// Driver aid: the set level if the game gives one; filled while it intervenes.
void aid(Look& l, bool working, uint8_t level) {
  if (level) return l.number(level, working ? Ink::OnGreen : Ink::White);
  working ? l.set(Ink::OnGreen, "ON") : l.missing();
}

void gear(Look& l, const Telemetry& t, bool live) {
  if (!live) return l.missing();
  if (t.gear < 0) return l.set(Ink::White, "R");
  if (t.gear == 0) return l.set(Ink::White, "N");
  l.number(t.gear);
}

void signed_hundredths(Look& l, int32_t v, Ink ink) {
  const long a = v < 0 ? -v : v;
  l.set(ink, "%c%ld.%02ld", v < 0 ? '-' : '+', a / 100, a % 100);
}

void describe(TextId id, const Telemetry& t, const DashStatus& s, bool popup, Look& l) {
  const bool ers = t.flags & TEL_ERS;
  auto percent = [&](int axis) { l.number(s.axis[axis] * 100 / 65535); };
  auto optional = [&](int32_t v) { v ? l.number(v) : l.missing(); };
  auto optional_tenths = [&](int32_t v) { v ? l.tenths(v) : l.missing(); };
  switch (id) {
    case TextId::LapTime: return lap_time(l, t.lap_ms, Ink::Green, true);
    case TextId::Last: return lap_time(l, t.last_ms, Ink::White, false);
    case TextId::Best: return lap_time(l, t.best_ms, Ink::Purple, false);
    case TextId::Laps:
      if (!t.lap) return l.missing();
      if (!t.laps) return l.number(t.lap, Ink::Green);
      return l.set(Ink::Green, "%d : %d", t.lap, t.laps);
    case TextId::Delta:
      if (!t.delta_ms) return l.set(Ink::Dim, "-.--");
      return signed_hundredths(l, t.delta_ms / 10, t.delta_ms < 0 ? Ink::Green : Ink::Yellow);
    case TextId::Speed: return s.live ? l.number((t.speed_dkmh + 5) / 10) : l.missing();
    case TextId::Rpm: return s.live ? l.number(t.rpm / 10 * 10) : l.missing();
    case TextId::BrakeBias: return optional_tenths(t.brake_bias_d);
    case TextId::Soc: return ers ? l.number(t.battery_pct) : l.missing();
    case TextId::Position: return optional(t.position);
    case TextId::TyreFL: return tyre(l, t.tyre_c[0]);
    case TextId::TyreFR: return tyre(l, t.tyre_c[1]);
    case TextId::TyreRL: return tyre(l, t.tyre_c[2]);
    case TextId::TyreRR: return tyre(l, t.tyre_c[3]);
    case TextId::Gear:
    case TextId::GearSmall: return gear(l, t, s.live);
    case TextId::Mode: return mode(l, t, s, popup);
    case TextId::Compound: return compound(l, t.compound);
    case TextId::Drs:
      return t.flags & TEL_DRS ? l.set(Ink::OnGreen, "OPEN") : l.missing();
    case TextId::Fuel: return optional_tenths(t.fuel_dl);
    case TextId::FuelLaps: return optional_tenths(t.fuel_laps_d);
    case TextId::Gain: return l.number(s.gain_pct);
    case TextId::Torque:
    case TextId::TorqueHuge: return l.tenths(rounded(std::fabs(s.torque_nm) * 10.0f));
    case TextId::Tc: return aid(l, t.flags & TEL_TC, t.tc_level);
    case TextId::Abs: return aid(l, t.flags & TEL_ABS, t.abs_level);
    case TextId::LatG: return s.live ? signed_hundredths(l, t.lat_g_cg, Ink::White) : l.missing();
    case TextId::Throttle: return percent(0);
    case TextId::Brake: return percent(1);
    case TextId::Clutch: return percent(2);
    case TextId::Angle: return l.number(rounded(s.angle_deg));
    case TextId::State: return state(l, s.state);
    case TextId::Fault: return fault(l, s.faults);
    case TextId::Limit: return l.tenths(rounded(s.limit_nm * 10.0f));
    case TextId::Range: return l.number(rounded(s.range_deg));
  }
}

// Bit n set = segment n lit.
uint64_t first_segments(float fraction, int segments) {
  const int n = iclamp(static_cast<int>(fraction * static_cast<float>(segments) + 0.5f), 0, segments);
  return n >= 64 ? ~0ull : (1ull << n) - 1;
}

uint64_t from_middle(float value, int segments) {  // value -1..1
  const uint64_t half = first_segments(0.5f, segments);
  const uint64_t up_to = first_segments(0.5f + clampf(value, -1.0f, 1.0f) * 0.5f, segments);
  return up_to ^ half;
}

uint64_t segments(BarId id, int count, const Telemetry& t, const DashStatus& s) {
  const bool ers = t.flags & TEL_ERS;
  auto axis = [&](int n) { return first_segments(static_cast<float>(s.axis[n]) / 65535.0f, count); };
  switch (id) {
    case BarId::Battery: return ers ? first_segments(static_cast<float>(t.battery_pct) / 100.0f, count) : 0;
    case BarId::Mguk: return ers ? from_middle(static_cast<float>(t.mguk_pct) / 100.0f, count) : 0;
    case BarId::Revs:
      return t.rpm_max ? first_segments(static_cast<float>(t.rpm) / static_cast<float>(t.rpm_max), count) : 0;
    case BarId::Throttle: return axis(0);
    case BarId::Brake: return axis(1);
    case BarId::Clutch: return axis(2);
    case BarId::Steer: return s.range_deg > 0 ? from_middle(s.angle_deg / (s.range_deg * 0.5f), count) : 0;
    case BarId::Torque: return s.limit_nm > 0 ? from_middle(s.torque_nm / s.limit_nm, count) : 0;
  }
  return 0;
}

const Glyph& glyph(const Font& font, Ink ink, char c) {
  const char* at = std::strchr(font.chars, c);
  if (!at || !c) at = std::strchr(font.chars, '-');  // every font has it
  const int8_t row = font.ink_row[static_cast<int>(ink)];
  const auto length = static_cast<int>(std::strlen(font.chars));
  return GLYPHS[font.first + (row < 0 ? 0 : row) * length + (at - font.chars)];
}

int width(const Font& font, Ink ink, const char* text) {
  int w = 0;
  for (; *text; ++text) w += glyph(font, ink, *text).w;
  return w;
}

}  // namespace

void Display::invalidate() {
  static_assert(TEXT_COUNT <= TEXT_MAX && BAR_COUNT <= BAR_MAX);
  page_ = brightness_ = -1;
}

size_t Display::update(const Telemetry& t, bool fresh, const DashStatus& s, const Params& p,
                       char* out, size_t max) {
  static const Telemetry EMPTY = {};
  const Telemetry& shown = fresh ? t : EMPTY;
  size_t used = 0;
  // Appends one command, or nothing if there is no room left.
  auto send = [&](const char* format, auto... args) {
    if (max - used < 4) return false;
    const int len = std::snprintf(out + used, max - used, format, args...);
    if (len <= 0 || used + static_cast<size_t>(len) + 3 > max) return false;
    used += static_cast<size_t>(len);
    for (int n = 0; n < 3; ++n) out[used++] = '\xFF';  // end of command
    return true;
  };

  if (gain_ != s.gain_pct) {
    gain_popup_ = gain_ >= 0;  // not at power-on
    gain_ = s.gain_pct;
    gain_changed_ms_ = s.now_ms;
  }
  if (s.now_ms - gain_changed_ms_ >= POPUP_MS) gain_popup_ = false;

  if (brightness_ != p.i(P_display_brightness) &&
      send("dim=%ld", static_cast<long>(p.i(P_display_brightness))))
    brightness_ = p.i(P_display_brightness);
  if (page_ != p.i(P_display_page)) {
    const size_t before = used;
    if (!send("%s", "bkcmd=0") || !send("pic 0,0,%ld", static_cast<long>(p.i(P_display_page)) * 2)) {
      used = before;
      return used;
    }
    page_ = p.i(P_display_page);
    std::memset(shown_, 0, sizeof(shown_));
    std::memset(lit_, 0, sizeof(lit_));
    next_ = 0;
    page_ms_ = s.now_ms;
    return used;
  }
  if (s.now_ms - page_ms_ < PAGE_DRAW_MS) return used;

  for (int n = 0; n < BAR_COUNT; ++n) {
    const Bar& b = BARS[n];
    if (b.page != page_) continue;
    const uint64_t want = segments(b.id, b.segments, shown, s);
    uint64_t change = want ^ lit_[n];
    for (int from = 0; change && from < b.segments; ++from) {
      if (!(change >> from & 1)) continue;
      const bool on = want >> from & 1;
      int to = from;
      while (to < b.segments && (change >> to & 1) && (want >> to & 1) == on) ++to;
      const int length = b.vertical ? b.h : b.w;
      const int a = from * length / b.segments, z = to * length / b.segments;
      const bool ok = b.vertical ? send("picq %d,%d,%d,%d,%d", b.x, b.y + b.h - z, b.w, z - a, page_ * 2 + on)
                                 : send("picq %d,%d,%d,%d,%d", b.x + a, b.y, z - a, b.h, page_ * 2 + on);
      if (!ok) return used;
      for (int k = from; k < to; ++k) {
        lit_[n] ^= 1ull << k;
        change &= ~(1ull << k);
      }
    }
  }

  // Round robin, so that a fast-changing field cannot starve the others.
  for (int k = 0; k < TEXT_COUNT; ++k) {
    const int n = (next_ + k) % TEXT_COUNT;
    const Text& box = TEXTS[n];
    if (box.page != page_) continue;
    Look look;
    describe(box.id, shown, s, gain_popup_, look);
    if (std::strlen(look.text) > TEXT_LENGTH || width(FONTS[box.font], look.ink, look.text) > box.w)
      look.missing();  // a nonsense value from the game
    Shown& old = shown_[n];
    const auto ink = static_cast<uint8_t>(look.ink);
    if (old.ink == ink && std::strcmp(old.text, look.text) == 0) continue;

    const Font& font = FONTS[box.font];
    const int w = width(font, look.ink, look.text);
    // Same widths in the same places: only the changed characters are drawn.
    bool same_places = old.text[0] && std::strlen(old.text) == std::strlen(look.text) &&
                       INK_FILL[old.ink] == INK_FILL[ink];
    for (int c = 0; same_places && look.text[c]; ++c)
      same_places = glyph(font, look.ink, old.text[c]).w == glyph(font, look.ink, look.text[c]).w;

    const size_t before = used;
    bool ok = true;
    if (!same_places && (old.text[0] || INK_FILL[ink])) {
      ok = INK_FILL[ink] ? send("fill %d,%d,%d,%d,%d", box.x, box.y, box.w, box.h, INK_FILL[ink])
                         : send("picq %d,%d,%d,%d,%d", box.x, box.y, box.w, box.h, page_ * 2);
    }
    int x = box.x + (box.w - w) / 2;
    const int y = box.y + (box.h - font.height) / 2;
    for (int c = 0; ok && look.text[c]; ++c) {
      const Glyph& g = glyph(font, look.ink, look.text[c]);
      if (!(same_places && old.ink == ink && old.text[c] == look.text[c]) && look.text[c] != ' ')
        ok = send("xpic %d,%d,%d,%d,%d,%d,%d", x, y, g.w, font.height, g.x, g.y, g.picture);
      x += g.w;
    }
    if (!ok) {  // finish it next time, from the start
      used = before;
      next_ = n;
      break;
    }
    std::strcpy(old.text, look.text);
    old.ink = ink;
  }
  return used;
}

}  // namespace srp
