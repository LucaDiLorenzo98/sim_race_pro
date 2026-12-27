#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "check.h"
#include "dash_layout.h"
#include "scenes.h"

using namespace srp;

namespace {

// A display that remembers for every pixel which picture and place it came from.
struct Screen {
  static constexpr int W = 800, H = 480;
  std::vector<uint32_t> pixels = std::vector<uint32_t>(W * H);
  bool valid = true;
  int page = -1;

  static uint32_t source(int picture, int x, int y) { return uint32_t(picture * W * H + y * W + x); }

  void put(int x, int y, int w, int h, int sx, int sy, int picture, int color = -1) {
    if (x < 0 || y < 0 || w <= 0 || h <= 0 || x + w > W || y + h > H || sx + w > W || sy + h > H) {
      valid = false;
      return;
    }
    for (int r = 0; r < h; ++r)
      for (int c = 0; c < w; ++c)
        pixels[size_t((y + r) * W + x + c)] =
            color >= 0 ? 0xFFFF0000u + uint32_t(color) : source(picture, sx + c, sy + r);
  }

  bool inside_a_text(int x, int y, int w, int h) const {
    for (const auto& b : layout::TEXTS)
      if (b.page == page && x >= b.x && y >= b.y && x + w <= b.x + b.w && y + h <= b.y + b.h) return true;
    return false;
  }

  void run(const std::string& stream) {
    size_t at = 0;
    while (at < stream.size()) {
      const size_t end = stream.find("\xFF\xFF\xFF", at);
      if (end == std::string::npos) { valid = false; return; }
      const std::string line = stream.substr(at, end - at);
      at = end + 3;
      int a, b, c, d, e, f, g;
      if (std::sscanf(line.c_str(), "xpic %d,%d,%d,%d,%d,%d,%d", &a, &b, &c, &d, &e, &f, &g) == 7) {
        valid = valid && inside_a_text(a, b, c, d);
        put(a, b, c, d, e, f, g);
      } else if (std::sscanf(line.c_str(), "picq %d,%d,%d,%d,%d", &a, &b, &c, &d, &e) == 5) {
        put(a, b, c, d, a, b, e);
      } else if (std::sscanf(line.c_str(), "fill %d,%d,%d,%d,%d", &a, &b, &c, &d, &e) == 5) {
        put(a, b, c, d, 0, 0, 0, e);
      } else if (std::sscanf(line.c_str(), "pic %d,%d,%d", &a, &b, &c) == 3) {
        page = c / 2;
        put(a, b, W, H, 0, 0, c);
      } else if (line.rfind("dim=", 0) != 0 && line != "bkcmd=0") {
        valid = false;
      }
    }
  }
};

struct Rig {
  Params p;
  Display d;
  Screen screen;
  uint32_t now = 1000;

  // Runs until there is nothing left to send; returns the bytes sent.
  size_t settle(const Telemetry& t, DashStatus s, int page, size_t room = 640) {
    p.put_i(P_display_page, page);
    std::vector<char> buf(room);
    size_t total = 0;
    for (int n = 0; n < 200; ++n) {
      s.now_ms = now += 20;
      const size_t len = d.update(t, true, s, p, buf.data(), room);
      CHECK(len <= room);
      screen.run(std::string(buf.data(), len));
      total += len;
    }
    return total;
  }
};

}  // namespace

TEST(display_shows_the_same_however_it_got_there) {
  std::srand(1);
  auto random = [](int from, int to) { return from + std::rand() % (to - from + 1); };
  for (int page = 0; page < PAGE_COUNT; ++page) {
    Rig used;
    for (int n = 0; n < 25; ++n) {
      Telemetry t = race_telemetry();
      DashStatus s = race_status();
      if (n % 5 == 4) t = Telemetry{};
      else {
        t.gear = int8_t(random(-1, 8));
        t.speed_dkmh = uint16_t(random(0, 3600));
        t.rpm = uint16_t(random(0, 13000));
        t.lap_ms = uint32_t(random(0, 6000000));
        t.last_ms = uint32_t(random(0, 6000000));
        t.delta_ms = random(-99999, 99999);
        t.flags = uint8_t(random(0, 255));
        t.battery_pct = uint8_t(random(0, 255));
        t.mguk_pct = int8_t(random(-128, 127));
        t.compound = Compound(random(0, 7));
        t.tyre_c[0] = uint8_t(random(0, 255));
        t.lap = uint16_t(random(0, 65535));
        t.laps = uint16_t(random(0, 65535));
        t.fuel_dl = uint16_t(random(0, 1500));
      }
      s.angle_deg = float(random(-900, 900));
      s.torque_nm = float(random(-250, 250)) / 10;
      s.limit_nm = 25;
      s.state = State(random(0, 5));
      s.faults = n % 3 ? 0 : 1u << random(0, 10);
      s.live = n % 5 != 4;
      s.axis[0] = uint16_t(random(0, 65535));
      s.axis[1] = 65535;
      s.gain_pct = 100;
      used.settle(t, s, page);
      Rig fresh;
      fresh.settle(t, s, page, 4096);
      CHECK(used.screen.valid && fresh.screen.valid);
      CHECK(used.screen.pixels == fresh.screen.pixels);
      CHECK(used.settle(t, s, page) == 0);  // nothing changed, nothing sent
    }
  }
}

TEST(display_sends_only_what_changed) {
  Rig r;
  Telemetry t = race_telemetry();
  const DashStatus s = race_status();
  r.settle(t, s, 0);
  t.lap_ms += 100;  // one digit
  CHECK(r.settle(t, s, 0) < 45);
  t.gear = 8;
  CHECK(r.settle(t, s, 0) < 45);
}

TEST(display_shows_a_changed_gain_for_a_moment) {
  Rig r;
  const Telemetry t = race_telemetry();
  DashStatus s = race_status();
  r.settle(t, s, 0);
  const Screen before = r.screen;
  s.gain_pct = 70;
  r.p.put_i(P_display_page, 0);
  s.now_ms = r.now += 20;
  char buf[2048];
  const std::string sent(buf, r.d.update(t, true, s, r.p, buf, sizeof(buf)));
  CHECK(sent.find("fill ") != std::string::npos);
  r.screen.run(sent);
  s.gain_pct = 65;
  r.settle(t, s, 0);  // 4 seconds
  CHECK(r.screen.pixels == before.pixels);
}
