// SIM Race PRO 2 on an ODrive 3.6 class board: interrupts and main loop.
#include "device.h"
#include "drv8301.h"
#include "flash.h"
#include "hw.h"
#include "usb.h"
#include "wheel_bus.h"

namespace {

constexpr uint32_t DISPLAY_BAUD = 115200;
constexpr float SHUNT_OHM = 0.0005f;

volatile uint32_t now_ms = 0;
volatile uint32_t motor_steps = 0;
volatile uint32_t last_control_us = 0;
volatile float temperature = 25.0f;
volatile bool index_event = false;
volatile uint16_t index_at = 0;
float amps_per_count, volts_per_count;

enum class Restart : uint8_t { No, Normal, Dfu };
Restart restart_request = Restart::No;
uint32_t restart_at = 0;

class Board : public srp::Platform {
 public:
  void lock() override { hw::lock_control(); }
  void unlock() override { hw::unlock_control(); }
  uint32_t millis() override { return now_ms; }
  bool store(const srp::Params& p) override { return flash::store(p); }
  bool load(srp::Params& p) override { return flash::load(p); }
  void unique_id(uint8_t out[12]) override {
    const auto* id = reinterpret_cast<const uint8_t*>(UID_BASE);
    for (int n = 0; n < 12; ++n) out[n] = id[n];
  }
  void reboot(bool dfu) override {
    // A little later, so that the reply still reaches the PC.
    restart_request = dfu ? Restart::Dfu : Restart::Normal;
    restart_at = now_ms + 100;
  }
};

Board board;
srp::Device device(board);

}  // namespace

extern "C" {

uint32_t tusb_time_millis_api(void) { return now_ms; }

void EXTI9_5_IRQHandler(void) {
  index_at = uint16_t(TIM3->CNT);
  EXTI->PR = 1u << 9;
  index_event = true;
}

// 20 kHz: the injected conversions of all three ADCs are done.
void ADC_IRQHandler(void) {
  ADC3->SR = ~ADC_SR_JEOC;

  static uint16_t last_count = 0;
  static int32_t count = 0;
  const auto raw = uint16_t(TIM3->CNT);
  count += int16_t(raw - last_count);
  last_count = raw;

  srp::MotorInput in;
  in.ib = float(int32_t(ADC2->JDR1) - 2048) * amps_per_count;
  in.ic = float(int32_t(ADC3->JDR1) - 2048) * amps_per_count;
  in.vbus = float(ADC1->JDR1) * volts_per_count;
  in.count = count;
  in.index_event = index_event;
  if (in.index_event) {
    index_event = false;
    in.index_count = count + int16_t(index_at - raw);
  } else {
    in.index_count = 0;
  }
  in.driver_fault = drv8301::fault_line();

  const srp::MotorOutput out = device.motor_step(in);
  if (out.enable) {
    // PWM mode 2: the high side is on above the compare value.
    const auto period = float(TIM1->ARR);
    TIM1->CCR1 = uint32_t((1.0f - out.duty[0]) * period);
    TIM1->CCR2 = uint32_t((1.0f - out.duty[1]) * period);
    TIM1->CCR3 = uint32_t((1.0f - out.duty[2]) * period);
    TIM1->BDTR = TIM1->BDTR | TIM_BDTR_MOE;
  } else {
    hw::motor_off_now();
  }

  // Brake resistor: low side below CCR3, high side above CCR4, 0.5 us apart.
  const uint32_t period2 = TIM2->ARR;
  const auto on = uint32_t(out.brake_duty * float(period2));
  const uint32_t high_from = on > 0 ? period2 - on : period2 + 1;
  TIM2->CCR4 = high_from;
  TIM2->CCR3 = (on > 0 ? high_from : period2) - 40;

  motor_steps = motor_steps + 1;
  if (motor_steps % 20 == 0) NVIC_SetPendingIRQ(TIM7_IRQn);
}

// 1 kHz, started by the motor interrupt; the timer itself is not used.
void TIM7_IRQHandler(void) {
  const uint32_t start = hw::cycles();
  now_ms = now_ms + 1;
  srp::ControlInput in;
  for (int a = 0; a < 4; ++a) in.axis_raw[a] = hw::pedal(a);
  in.temp_c = temperature;
  in.usb_ready = usb::ready();
  in.power_ready = !drv8301::fault_line();
  in.last_step_us = last_control_us;
  device.control_step(now_ms, in);
  for (int m = 0; m < 2; ++m) hw::set_vibration(m, device.vibration(m));
  last_control_us = (hw::cycles() - start) / (hw::CPU_HZ / 1000000);
}

// Anything unexpected: switches off first, then start again.
void HardFault_Handler(void) {
  hw::motor_off_now();
  NVIC_SystemReset();
}
void MemManage_Handler(void) { HardFault_Handler(); }
void BusFault_Handler(void) { HardFault_Handler(); }
void UsageFault_Handler(void) { HardFault_Handler(); }

}  // extern "C"

int main() {
  hw::dfu_check();
  hw::init_clock();
  hw::init_pins();
  flash::prepare();
  device.begin();
  amps_per_count = 3.3f / 4096.0f / drv8301::AMPLIFIER_GAIN / SHUNT_OHM;
  volts_per_count = 3.3f / 4096.0f * device.params().f(srp::P_motor_vbus_divider);
  hw::init_power_stage();
  drv8301::init();
  hw::init_display_uart(DISPLAY_BAUD);
  wheel_bus::init();
  usb::init(device);
  hw::start_watchdog();

  uint32_t last_ms = now_ms;
  uint32_t next_wheel_try = 0, next_driver_try = 0, fed_ms = 0;
  bool driver_was_faulty = false;
  float leds[srp::LED_COUNT];
  char text[640];

  while (true) {
    usb::poll();
    const uint32_t now = now_ms;
    if (now == last_ms) continue;
    last_ms = now;

    // Reaching this line proves that both interrupts and the main loop are alive.
    if (now != fed_ms) {
      hw::feed_watchdog();
      fed_ms = now;
    }

    if (device.wheel_attached() || int32_t(now - next_wheel_try) >= 0) {
      uint32_t raw = 0;
      const bool ok = wheel_bus::read(raw);
      device.wheel_sample(ok, raw);
      if (!ok) next_wheel_try = now + 10;
    }
    usb::send_joystick();

    device.rev_lights(leds);
    if (device.wheel_attached()) wheel_bus::leds(leds);
    if (device.wheel_attached() && hw::display_ready() && now % 20 == 0)
      hw::display_send(text, device.display(text, sizeof(text)));

    if (now % 100 == 0) {
      temperature = hw::power_stage_temp();
      volts_per_count = 3.3f / 4096.0f * device.params().f(srp::P_motor_vbus_divider);
    }

    // The gate driver loses its settings without motor supply and latches
    // after a fault. Set it up again once the supply is back and, for a
    // latched fault, once the user has cleared it.
    const bool latched = device.faults() & srp::FAULT_DRIVER;
    if (drv8301::fault_line()) driver_was_faulty = true;
    if (driver_was_faulty && !latched && device.motor().phase() == srp::Motor::Phase::Idle &&
        device.motor().vbus() > 10.0f && int32_t(now - next_driver_try) >= 0) {
      driver_was_faulty = !drv8301::init();
      next_driver_try = now_ms + 500;
    }

    if (restart_request != Restart::No && int32_t(now - restart_at) >= 0)
      hw::restart(restart_request == Restart::Dfu);
  }
}

// The C library wants these for its file functions, which are never used here.
extern "C" {
int _close(int) { return -1; }
int _lseek(int, int, int) { return -1; }
int _read(int, char*, int) { return -1; }
int _write(int, const char*, int) { return -1; }
}
