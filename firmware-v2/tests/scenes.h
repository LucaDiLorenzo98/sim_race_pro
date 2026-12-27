// Situations for the display tests and the preview pictures.
#pragma once
#include "dash.h"

struct Scene {
  const char* name;
  int page;
  srp::Telemetry t;
  srp::DashStatus s;
};

inline srp::Telemetry race_telemetry() {
  srp::Telemetry t{};
  t.rpm = 11240, t.rpm_max = 12500, t.gear = 7, t.speed_dkmh = 2874;
  t.lap_ms = 58420, t.last_ms = 83456, t.best_ms = 82917, t.delta_ms = -254;
  t.position = 3, t.cars = 22, t.lap = 27, t.laps = 57;
  t.fuel_dl = 412, t.fuel_laps_d = 306, t.brake_bias_d = 560;
  t.tc_level = 4, t.abs_level = 0, t.lat_g_cg = -218;
  t.tyre_c[0] = 96, t.tyre_c[1] = 98, t.tyre_c[2] = 101, t.tyre_c[3] = 108;
  t.flags = srp::TEL_ERS, t.battery_pct = 68, t.mguk_pct = 60;
  t.compound = srp::Compound::Medium;
  return t;
}

inline srp::DashStatus race_status() {
  srp::DashStatus s;
  s.angle_deg = -34, s.torque_nm = 2.4f, s.gain_pct = 65, s.limit_nm = 4, s.range_deg = 360;
  s.live = true, s.state = srp::State::Active;
  s.axis[0] = 54000, s.axis[1] = 15000;
  return s;
}
