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
  uint32_t now_ms = 0;
};

// Brightness of the rev lights, 0..1.
void rev_lights(const Telemetry& t, bool fresh, const Params& p, uint32_t now_ms,
                float out[LED_COUNT]);

// Draws the pages on a Nextion compatible display by copying pieces of the
// pictures made by display/build.py. Only characters and bar segments that have
// changed are sent, so a 115200 baud link keeps up. max must be at least 640.
class Display {
 public:
  // Everything is sent again at the next update (display just connected).
  void invalidate();
  // Appends at most max bytes to out and returns how many. Call it when the
  // previous bytes have gone out.
  size_t update(const Telemetry& t, bool fresh, const DashStatus& s, const Params& p, char* out,
                size_t max);

 private:
  static constexpr int TEXT_MAX = 72, BAR_MAX = 12, TEXT_LENGTH = 12;
  struct Shown {
    char text[TEXT_LENGTH + 1];
    uint8_t ink;
  } shown_[TEXT_MAX] = {};
  uint64_t lit_[BAR_MAX] = {};  // one bit per segment
  int gain_ = -1;
  uint32_t gain_changed_ms_ = 0;
  bool gain_popup_ = false;
  uint32_t page_ms_ = 0;
  int page_ = -1;
  int brightness_ = -1;
  int next_ = 0;
};

}  // namespace srp
