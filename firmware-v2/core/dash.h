// What the wheel shows: rev lights and the 5" serial display.
#pragma once
#include "params.h"

namespace srp {

// Values the display can show besides the game telemetry.
struct DashStatus {
  float angle_deg = 0;
  float torque_nm = 0;
  int gain_pct = 0;
  float limit_nm = 0;
  float range_deg = 0;
  bool live = false;  // a game is sending telemetry
  uint16_t axis[4] = {};
  State state = State::Boot;
  uint32_t faults = 0;
};

// Brightness of the 12 rev lights, 0..1.
void rev_lights(const Telemetry& t, bool fresh, const Params& p, uint32_t now_ms,
                float out[LED_COUNT]);

// Writes commands for a Nextion compatible display. Only fields whose value has
// changed are sent, so a 115200 baud link keeps up.
class Display {
 public:
  // Everything is sent again at the next update (display just connected).
  void invalidate();
  // Appends at most max bytes to out and returns how many. Call it when the
  // previous bytes have gone out.
  size_t update(const Telemetry& t, bool fresh, const DashStatus& s, const Params& p, char* out,
                size_t max);

 private:
  static constexpr int FIELD_MAX = 48;
  int32_t sent_[FIELD_MAX];
  bool valid_[FIELD_MAX] = {};
  int page_ = -1;
  int brightness_ = -1;
  int next_ = 0;
};

}  // namespace srp
