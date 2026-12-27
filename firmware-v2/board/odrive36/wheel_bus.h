// I2C1 to the steering wheel: two MCP23017 input expanders (0x20, 0x21) and a
// PCA9685 LED driver (0x40). Polled; every wait has a timeout.
#pragma once
#include <cstdint>
#include "params.h"
namespace wheel_bus {
void init();
// Reads all switches as WheelRaw bits, 1 = closed. False if the wheel is not
// there. Configures the chips by itself when they (re)appear.
bool read(uint32_t& raw);
// Sends a third of the LEDs per call, and nothing if they have not changed.
void leds(const float brightness[srp::LED_COUNT]);
}  // namespace wheel_bus
