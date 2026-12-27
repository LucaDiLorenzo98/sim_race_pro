#pragma once
#include "device.h"
namespace usb {
void init(srp::Device& device);
void poll();            // from the main loop, as often as possible
void send_joystick();   // once per millisecond
bool ready();           // configured and not suspended; callable from interrupts
}  // namespace usb
