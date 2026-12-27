// Writes what the firmware sends to the display in a few situations, one file
// each, for display/preview.py.
#include <cstdio>
#include <string>

#include "scenes.h"

using namespace srp;

int main(int argc, char** argv) {
  if (argc != 2) return 1;
  const Telemetry race = race_telemetry();
  const DashStatus on = race_status();
  Telemetry boost = race;
  boost.flags |= TEL_BOOST | TEL_DRS;
  boost.gear = 8, boost.speed_dkmh = 3310, boost.mguk_pct = 100, boost.rpm = 12100, boost.battery_pct = 31;
  Telemetry braking = race;
  braking.flags |= TEL_ABS;
  braking.gear = 2, braking.speed_dkmh = 914, braking.mguk_pct = -90, braking.rpm = 8200, braking.delta_ms = 182;
  braking.tyre_c[0] = 71;
  Telemetry basic{};  // a game that gives only the essentials
  basic.rpm = 6400, basic.rpm_max = 8500, basic.gear = 4, basic.speed_dkmh = 1563, basic.lat_g_cg = 92;
  DashStatus idle = on;
  idle.live = false, idle.torque_nm = 0, idle.angle_deg = 0;
  const Scene scenes[] = {
      {"1_race", 0, race, on},   {"2_car", 1, race, on},        {"3_pedals", 2, race, on},
      {"4_force", 3, race, on},  {"race_boost", 0, boost, on},  {"race_braking", 0, braking, on},
      {"race_basic", 0, basic, on}, {"race_waiting", 0, Telemetry{}, idle},
  };
  for (const Scene& scene : scenes) {
    Params p;
    p.put_i(P_display_page, scene.page);
    Display d;
    DashStatus s = scene.s;
    FILE* f = std::fopen((std::string(argv[1]) + "/" + scene.name + ".nextion").c_str(), "wb");
    if (!f) return 1;
    char buf[640];
    for (int n = 0; n < 200; ++n) {
      s.now_ms += 20;
      std::fwrite(buf, 1, d.update(scene.t, true, s, p, buf, sizeof(buf)), f);
    }
    std::fclose(f);
  }
}
