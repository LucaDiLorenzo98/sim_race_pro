#include "wheel_bus.h"

#include "controls.h"
#include "hw.h"

namespace wheel_bus {

namespace {

constexpr uint8_t EXPANDER[2] = {0x20, 0x21};
constexpr uint8_t LED_DRIVER = 0x40;
constexpr uint8_t MCP_IPOLA = 0x02, MCP_GPPUA = 0x0C, MCP_GPIOA = 0x12;

bool configured = false;
bool leds_configured = false;
uint16_t led_sent[srp::LED_COUNT];
bool led_valid[srp::LED_COUNT] = {};
int led_group = 0;
int reads = 0;

bool wait(uint32_t flag) {
  const uint32_t start = hw::cycles();
  while (!(I2C1->SR1 & flag)) {
    if (I2C1->SR1 & (I2C_SR1_AF | I2C_SR1_BERR | I2C_SR1_ARLO)) return false;
    if (hw::cycles() - start > 200 * (hw::CPU_HZ / 1000000)) return false;
  }
  return true;
}

void configure_peripheral() {
  I2C1->CR1 = I2C_CR1_SWRST;
  I2C1->CR1 = 0;
  I2C1->CR2 = 42;                   // APB1 at 42 MHz
  I2C1->CCR = I2C_CCR_FS | 35;      // 400 kHz
  I2C1->TRISE = 13;                 // 300 ns
  I2C1->CR1 = I2C_CR1_PE;
}

void pins(uint32_t mode) {  // 1 = plain output, 2 = I2C
  GPIOB->OTYPER |= (1u << 6) | (1u << 7);
  GPIOB->PUPDR = (GPIOB->PUPDR & ~(0xFu << 12)) | (0x5u << 12);
  GPIOB->AFR[0] = (GPIOB->AFR[0] & ~(0xFFu << 24)) | (0x44u << 24);
  GPIOB->MODER = (GPIOB->MODER & ~(0xFu << 12)) | (mode << 12) | (mode << 14);
}

// A wheel pulled off in the middle of a byte can leave a chip holding SDA low.
void recover() {
  GPIOB->BSRR = (1u << 6) | (1u << 7);
  pins(1);
  for (int n = 0; n < 9; ++n) {
    GPIOB->BSRR = 1u << (6 + 16);
    hw::delay_us(3);
    GPIOB->BSRR = 1u << 6;
    hw::delay_us(3);
  }
  GPIOB->BSRR = 1u << (7 + 16);  // stop condition
  hw::delay_us(3);
  GPIOB->BSRR = 1u << 7;
  hw::delay_us(3);
  pins(2);
  configure_peripheral();
}

bool address(uint8_t device, bool reading) {
  I2C1->CR1 |= I2C_CR1_START;
  if (!wait(I2C_SR1_SB)) return false;
  I2C1->DR = uint32_t(device << 1) | (reading ? 1u : 0u);
  return wait(I2C_SR1_ADDR);
}

bool fail() {
  I2C1->CR1 |= I2C_CR1_STOP;
  hw::delay_us(5);
  recover();
  return false;
}

bool begin_write(uint8_t device, uint8_t reg) {
  if (I2C1->SR2 & I2C_SR2_BUSY) recover();
  if (!address(device, false)) return false;
  (void)I2C1->SR2;
  I2C1->DR = reg;
  return wait(I2C_SR1_BTF);
}

bool write(uint8_t device, uint8_t reg, const uint8_t* data, int len) {
  if (!begin_write(device, reg)) return fail();
  for (int n = 0; n < len; ++n) {
    I2C1->DR = data[n];
    if (!wait(I2C_SR1_BTF)) return fail();
  }
  I2C1->CR1 |= I2C_CR1_STOP;
  return true;
}

// Two bytes, following the sequence of the reference manual (RM0090) for N = 2.
bool read2(uint8_t device, uint8_t reg, uint8_t out[2]) {
  if (!begin_write(device, reg)) return fail();
  I2C1->CR1 |= I2C_CR1_ACK | I2C_CR1_POS;
  if (!address(device, true)) return fail();
  // The NACK must be set up before the first byte is complete.
  __disable_irq();
  (void)I2C1->SR2;
  I2C1->CR1 &= ~I2C_CR1_ACK;
  __enable_irq();
  if (!wait(I2C_SR1_BTF)) return fail();
  I2C1->CR1 |= I2C_CR1_STOP;
  out[0] = uint8_t(I2C1->DR);
  out[1] = uint8_t(I2C1->DR);
  I2C1->CR1 &= ~I2C_CR1_POS;
  return true;
}

bool configure_expanders() {
  const uint8_t all[2] = {0xFF, 0xFF};
  for (uint8_t device : EXPANDER) {
    // All pins are inputs after power-up: add pull-ups, and read closed as 1.
    if (!write(device, MCP_GPPUA, all, 2) || !write(device, MCP_IPOLA, all, 2)) return false;
  }
  return true;
}

bool configure_leds() {
  // The chip wakes up asleep, the only state in which the frequency can be set.
  const uint8_t prescale = 5, mode1 = 0x20;  // 1 kHz; awake with register auto-increment
  return write(LED_DRIVER, 0xFE, &prescale, 1) && write(LED_DRIVER, 0x00, &mode1, 1);
}

}  // namespace

void init() {
  RCC->APB1ENR |= RCC_APB1ENR_I2C1EN;
  __DSB();
  recover();
}

bool read(uint32_t& raw) {
  if (!configured) {
    if (!configure_expanders()) return false;
    configured = true;
    leds_configured = false;
  }
  // A brown-out in the connector can reset a chip without the bus noticing.
  if (++reads >= 100) {
    reads = 0;
    for (uint8_t device : EXPANDER) {
      uint8_t pull[2];
      if (!read2(device, MCP_GPPUA, pull) || (pull[0] & pull[1]) != 0xFF) {
        configured = false;
        return false;
      }
    }
  }
  uint8_t a[2], b[2];
  if (!read2(EXPANDER[0], MCP_GPIOA, a) || !read2(EXPANDER[1], MCP_GPIOA, b)) {
    configured = false;
    return false;
  }
  // Bit 7 of each port is left alone: newer MCP23017 data sheets make it output only.
  raw = uint32_t(a[0] & 0x7F)                                // buttons 1..7
      | uint32_t(a[1] & 0x7F) << 7                           // buttons 8..11, spare, paddles
      | uint32_t(b[0] & 0x3F) << srp::RAW_ENC1_A             // contacts of encoders 1..3
      | uint32_t(b[1] & 0x07) << srp::RAW_ENC1_PUSH          // and their buttons
      | uint32_t((b[1] >> 3) & 0x07) << srp::RAW_ENC4_A;     // encoder 4: A, B, button
  return true;
}

void leds(const float brightness[srp::LED_COUNT]) {
  if (!configured) return;
  if (!leds_configured) {
    if (!configure_leds()) return;
    leds_configured = true;
    for (bool& v : led_valid) v = false;
  }
  constexpr int GROUP = 4;
  const int first = led_group * GROUP;
  const int count = srp::LED_COUNT - first < GROUP ? srp::LED_COUNT - first : GROUP;
  led_group = (led_group + 1) % ((srp::LED_COUNT + GROUP - 1) / GROUP);
  uint8_t data[GROUP * 4];
  bool changed = false;
  for (int n = 0; n < count; ++n) {
    const float b = brightness[first + n];
    const auto level = uint16_t(b * b * 4095.0f);  // the eye is not linear
    changed |= !led_valid[first + n] || led_sent[first + n] != level;
    led_sent[first + n] = level;
    data[4 * n] = data[4 * n + 1] = 0;
    data[4 * n + 2] = uint8_t(level & 0xFF);
    data[4 * n + 3] = uint8_t(level >> 8);
  }
  if (!changed) return;
  const bool ok = write(LED_DRIVER, uint8_t(0x06 + 4 * first), data, 4 * count);
  for (int n = 0; n < count; ++n) led_valid[first + n] = ok;
}

}  // namespace wheel_bus
