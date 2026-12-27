// Registers of the STM32F405 on an ODrive 3.6 class board. Pin table: docs/HARDWARE.md.
#pragma once
#include <cstddef>
#include <cstdint>

#include "stm32f4xx.h"

namespace hw {

// Interrupt priorities, 0 = most urgent.
constexpr uint32_t PRIO_INDEX = 0;
constexpr uint32_t PRIO_MOTOR = 1;
constexpr uint32_t PRIO_CONTROL = 4;
constexpr uint32_t PRIO_USB = 5;

constexpr uint32_t CPU_HZ = 168000000;

void dfu_check();              // first thing in main(): jumps to the ST bootloader if asked to
[[noreturn]] void restart(bool dfu);

void init_clock();             // 168 MHz from the 8 MHz crystal, cycle counter
void init_pins();              // everything safe: power stage off
void init_power_stage();       // TIM1, TIM2, encoder, ADCs. Starts the 20 kHz interrupt
void init_display_uart(uint32_t baud);
void start_watchdog();         // about 100 ms
inline void feed_watchdog() { IWDG->KR = 0xAAAA; }

inline uint32_t cycles() { return DWT->CYCCNT; }
void delay_us(uint32_t us);

// Average of the last millisecond, 0..65535.
uint16_t pedal(int axis);      // throttle, brake, clutch; axis 3 is the digital handbrake
float power_stage_temp();      // degC, 125 if the sensor is broken

void set_vibration(int motor, float duty);

// Copies and sends in the background. False while the previous block is going out.
bool display_ready();
void display_send(const char* data, size_t len);

inline void motor_off_now() { TIM1->BDTR = TIM1->BDTR & ~TIM_BDTR_MOE; }

// Blocks interrupts from PRIO_CONTROL down; the motor loop keeps running.
inline void lock_control() { __set_BASEPRI(PRIO_CONTROL << (8 - __NVIC_PRIO_BITS)); __ISB(); }
inline void unlock_control() { __set_BASEPRI(0); }

}  // namespace hw
