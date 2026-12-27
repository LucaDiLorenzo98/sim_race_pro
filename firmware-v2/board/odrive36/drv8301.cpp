#include "drv8301.h"

#include "hw.h"

namespace drv8301 {

namespace {

enum Register : uint16_t { STATUS1 = 0, STATUS2 = 1, CONTROL1 = 2, CONTROL2 = 3 };

// Over-current at 0.73 V across a switch, latched shutdown, six PWM inputs,
// strongest gate drive.
constexpr uint16_t CONTROL1_VALUE = (21u << 6) | (1u << 4);
constexpr uint16_t CONTROL2_VALUE = 3u << 2;  // amplifiers at 80 V/V: +-37 A on 0.5 mOhm

volatile bool ready = false;

uint16_t transfer(uint16_t word) {
  GPIOC->BSRR = 1u << (13 + 16);
  hw::delay_us(1);
  SPI3->DR = word;
  while (!(SPI3->SR & SPI_SR_RXNE)) {
  }
  const auto reply = uint16_t(SPI3->DR);
  hw::delay_us(1);
  GPIOC->BSRR = 1u << 13;
  hw::delay_us(1);
  return reply;
}

void write(Register r, uint16_t value) { transfer(uint16_t((r << 11) | value)); }

uint16_t read(Register r) {
  const auto command = uint16_t(0x8000u | (r << 11));
  transfer(command);
  return transfer(command) & 0x07FF;  // the answer comes with the next frame
}

}  // namespace

bool init() {
  ready = false;
  RCC->APB1ENR |= RCC_APB1ENR_SPI3EN;
  __DSB();
  // 16 bit, clock idle low, data valid on the second edge, 2.6 MHz
  SPI3->CR1 = SPI_CR1_DFF | SPI_CR1_CPHA | SPI_CR1_MSTR | SPI_CR1_SSM | SPI_CR1_SSI | (3u << SPI_CR1_BR_Pos);
  SPI3->CR1 |= SPI_CR1_SPE;

  GPIOB->BSRR = 1u << (12 + 16);  // a low enable resets the chip
  hw::delay_us(50);
  GPIOB->BSRR = 1u << 12;
  hw::delay_us(20000);

  // ODrive's firmware notes that a single write of control register 1 tends to be lost.
  for (int n = 0; n < 5; ++n) write(CONTROL1, CONTROL1_VALUE);
  write(CONTROL2, CONTROL2_VALUE);
  hw::delay_us(100);

  ready = read(CONTROL1) == CONTROL1_VALUE && read(CONTROL2) == CONTROL2_VALUE &&
          read(STATUS1) == 0 && (read(STATUS2) & 0x80) == 0;
  return ready;
}

bool fault_line() { return !ready || !(GPIOD->IDR & (1u << 2)); }

}  // namespace drv8301
