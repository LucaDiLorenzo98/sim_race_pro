// Gate driver of motor 0. Works only while the motor supply is present.
#pragma once
namespace drv8301 {
constexpr float AMPLIFIER_GAIN = 80.0f;
bool init();        // takes about 25 ms; switches the gates off first
bool fault_line();  // true = the chip reports a fault or is not ready
}  // namespace drv8301
