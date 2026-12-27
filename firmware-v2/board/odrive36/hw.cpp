#include "hw.h"

#include <cmath>
#include <cstring>
#include <initializer_list>

namespace hw {

namespace {

// ---- Pins ------------------------------------------------------------------
enum Mode : uint32_t { IN = 0, OUT = 1, AF = 2, ANALOG = 3 };
enum Pull : uint32_t { NONE = 0, UP = 1, DOWN = 2 };

void pin(GPIO_TypeDef* port, int n, Mode mode, uint32_t af = 0, Pull pull = NONE,
         bool open_drain = false, uint32_t speed = 2) {
  const uint32_t two = 3u << (2 * n);
  port->AFR[n / 8] = (port->AFR[n / 8] & ~(0xFu << (4 * (n % 8)))) | (af << (4 * (n % 8)));
  port->OTYPER = (port->OTYPER & ~(1u << n)) | (uint32_t(open_drain) << n);
  port->OSPEEDR = (port->OSPEEDR & ~two) | (speed << (2 * n));
  port->PUPDR = (port->PUPDR & ~two) | (uint32_t(pull) << (2 * n));
  port->MODER = (port->MODER & ~two) | (uint32_t(mode) << (2 * n));
}

// ---- ADC1 scan of the slow signals ------------------------------------------
constexpr int SCAN_CHANNELS = 4;   // PA2 throttle, PA3 brake, PC4 clutch, PC5 temperature
constexpr int SCAN_DEPTH = 32;     // about 1 ms
volatile uint16_t scan_buffer[SCAN_CHANNELS * SCAN_DEPTH];

char uart_buffer[640];

constexpr uint32_t TIM2_PERIOD = 2100;       // 84 MHz, centre aligned: 20 kHz
constexpr uint32_t DFU_MAGIC = 0xDF0B007u;
__attribute__((section(".noinit"))) volatile uint32_t dfu_request;

}  // namespace

// ---------------------------------------------------------------------------

void dfu_check() {
  if (dfu_request != DFU_MAGIC) return;
  dfu_request = 0;
  RCC->APB2ENR |= RCC_APB2ENR_SYSCFGEN;
  __DSB();
  SYSCFG->MEMRMP = 1;  // system memory at address 0
  const auto* boot = reinterpret_cast<const volatile uint32_t*>(0x1FFF0000u);
  const uint32_t stack = boot[0], entry = boot[1];
  SCB->VTOR = 0x1FFF0000u;
  __set_MSP(stack);
  reinterpret_cast<void (*)()>(entry)();
}

void restart(bool dfu) {
  motor_off_now();
  // The watchdog cannot be stopped, but it does not survive this reset.
  dfu_request = dfu ? DFU_MAGIC : 0;
  __DSB();
  NVIC_SystemReset();
}

void init_clock() {
  RCC->CR |= RCC_CR_HSEON;
  while (!(RCC->CR & RCC_CR_HSERDY)) {
  }
  RCC->APB1ENR |= RCC_APB1ENR_PWREN;
  PWR->CR |= PWR_CR_VOS;
  // 8 MHz / 8 * 336 = 336 MHz; /2 = 168 MHz system, /7 = 48 MHz USB
  RCC->PLLCFGR = 8u | (336u << RCC_PLLCFGR_PLLN_Pos) | (0u << RCC_PLLCFGR_PLLP_Pos) |
                 RCC_PLLCFGR_PLLSRC_HSE | (7u << RCC_PLLCFGR_PLLQ_Pos);
  RCC->CR |= RCC_CR_PLLON;
  while (!(RCC->CR & RCC_CR_PLLRDY)) {
  }
  FLASH->ACR = FLASH_ACR_ICEN | FLASH_ACR_DCEN | FLASH_ACR_PRFTEN | FLASH_ACR_LATENCY_5WS;
  RCC->CFGR = RCC_CFGR_PPRE1_DIV4 | RCC_CFGR_PPRE2_DIV2;
  RCC->CFGR |= RCC_CFGR_SW_PLL;
  while ((RCC->CFGR & RCC_CFGR_SWS) != RCC_CFGR_SWS_PLL) {
  }
  SystemCoreClock = CPU_HZ;

  CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
  DWT->CYCCNT = 0;
  DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
}

void delay_us(uint32_t us) {
  const uint32_t start = cycles();
  while (cycles() - start < us * (CPU_HZ / 1000000)) {
  }
}

void init_pins() {
  RCC->AHB1ENR |= RCC_AHB1ENR_GPIOAEN | RCC_AHB1ENR_GPIOBEN | RCC_AHB1ENR_GPIOCEN |
                  RCC_AHB1ENR_GPIODEN | RCC_AHB1ENR_DMA1EN | RCC_AHB1ENR_DMA2EN;
  RCC->APB2ENR |= RCC_APB2ENR_SYSCFGEN;
  __DSB();

  // Second power stage: unused, inputs held low.
  for (int n : {6, 7, 8}) { GPIOC->BSRR = 1u << (n + 16); pin(GPIOC, n, OUT); }
  GPIOA->BSRR = 1u << (7 + 16); pin(GPIOA, 7, OUT);
  for (int n : {0, 1}) { GPIOB->BSRR = 1u << (n + 16); pin(GPIOB, n, OUT); }

  // Gate drivers: enable low, chip selects high, fault line in.
  GPIOB->BSRR = 1u << (12 + 16); pin(GPIOB, 12, OUT);
  for (int n : {13, 14}) { GPIOC->BSRR = 1u << n; pin(GPIOC, n, OUT, 0, NONE, false, 0); }
  pin(GPIOD, 2, IN, 0, UP);
  for (int n : {10, 11, 12}) pin(GPIOC, n, AF, 6);                 // SPI3

  // Analogue: phase currents, bus voltage, temperature, pedals.
  for (int n : {0, 1, 4, 5}) pin(GPIOC, n, ANALOG);
  for (int n : {2, 3, 6}) pin(GPIOA, n, ANALOG);
  pin(GPIOB, 2, IN, 0, UP);                                        // handbrake, closes to ground

  // Encoder A, B on TIM3, index as interrupt.
  pin(GPIOB, 4, AF, 2, UP);
  pin(GPIOB, 5, AF, 2, UP);
  pin(GPIOC, 9, IN, 0, DOWN);

  pin(GPIOA, 0, AF, 8);                                            // UART4 to the display
  pin(GPIOA, 1, AF, 8, UP);
  for (int n : {11, 12}) pin(GPIOA, n, AF, 10, NONE, false, 3);    // USB
}

void init_power_stage() {
  RCC->APB1ENR |= RCC_APB1ENR_TIM2EN | RCC_APB1ENR_TIM3EN;
  RCC->APB2ENR |= RCC_APB2ENR_TIM1EN | RCC_APB2ENR_ADC1EN | RCC_APB2ENR_ADC2EN | RCC_APB2ENR_ADC3EN;
  __DSB();

  // ---- TIM1: three half bridges ----
  // Centre aligned with PWM mode 2: around counter 0 all low-side switches are
  // on, which is when the shunts carry the phase currents. Channel 4 has no
  // pin; its reference triggers the ADCs just before counter 0.
  constexpr uint32_t PERIOD = CPU_HZ / (2 * 20000);
  TIM1->CR1 = TIM_CR1_CMS | TIM_CR1_ARPE;
  TIM1->PSC = 0;
  TIM1->ARR = PERIOD;
  TIM1->RCR = 0;
  TIM1->CCMR1 = (7u << TIM_CCMR1_OC1M_Pos) | TIM_CCMR1_OC1PE | (7u << TIM_CCMR1_OC2M_Pos) | TIM_CCMR1_OC2PE;
  TIM1->CCMR2 = (7u << TIM_CCMR2_OC3M_Pos) | TIM_CCMR2_OC3PE | (6u << TIM_CCMR2_OC4M_Pos) | TIM_CCMR2_OC4PE;
  TIM1->CCR1 = TIM1->CCR2 = TIM1->CCR3 = PERIOD / 2;
  TIM1->CCR4 = 60;  // 0.36 us before the middle, half the sampling time
  TIM1->CR2 = 7u << TIM_CR2_MMS_Pos;  // TRGO = OC4REF; idle outputs low
  TIM1->CCER = TIM_CCER_CC1E | TIM_CCER_CC1NE | TIM_CCER_CC2E | TIM_CCER_CC2NE | TIM_CCER_CC3E |
               TIM_CCER_CC3NE | TIM_CCER_CC4E;
  // 120 ns on top of the dead time that the DRV8301 inserts by itself. With
  // MOE clear the outputs are driven to their idle level: all switches off.
  TIM1->BDTR = 20u | TIM_BDTR_OSSI | TIM_BDTR_OSSR;
  TIM1->EGR = TIM_EGR_UG;
  // Pins only now, so that they go from pulled-down inputs to a driven low.
  for (int n : {8, 9, 10}) pin(GPIOA, n, AF, 1, DOWN, false, 3);
  for (int n : {13, 14, 15}) pin(GPIOB, n, AF, 1, DOWN, false, 3);

  // ---- TIM2: vibration motors (CH1, CH2) and brake resistor half bridge (CH3 low, CH4 high) ----
  TIM2->CR1 = TIM_CR1_CMS | TIM_CR1_ARPE;
  TIM2->ARR = TIM2_PERIOD;
  TIM2->CCMR1 = (6u << TIM_CCMR1_OC1M_Pos) | TIM_CCMR1_OC1PE | (6u << TIM_CCMR1_OC2M_Pos) | TIM_CCMR1_OC2PE;
  TIM2->CCMR2 = (6u << TIM_CCMR2_OC3M_Pos) | TIM_CCMR2_OC3PE | (7u << TIM_CCMR2_OC4M_Pos) | TIM_CCMR2_OC4PE;
  TIM2->CCR1 = TIM2->CCR2 = 0;
  TIM2->CCR3 = 0;                 // both brake switches off until the first motor step
  TIM2->CCR4 = TIM2_PERIOD + 1;
  TIM2->CCER = TIM_CCER_CC1E | TIM_CCER_CC2E | TIM_CCER_CC3E | TIM_CCER_CC4E;
  TIM2->EGR = TIM_EGR_UG;
  TIM2->CR1 |= TIM_CR1_CEN;
  pin(GPIOA, 15, AF, 1);
  pin(GPIOB, 3, AF, 1);
  pin(GPIOB, 10, AF, 1, DOWN);
  pin(GPIOB, 11, AF, 1, DOWN);

  // ---- TIM3: quadrature encoder, index on EXTI9 ----
  TIM3->ARR = 0xFFFF;
  TIM3->CCMR1 = TIM_CCMR1_CC1S_0 | TIM_CCMR1_CC2S_0 | (4u << TIM_CCMR1_IC1F_Pos) | (4u << TIM_CCMR1_IC2F_Pos);
  TIM3->SMCR = 3;
  TIM3->CR1 = TIM_CR1_CEN;
  SYSCFG->EXTICR[2] = (SYSCFG->EXTICR[2] & ~SYSCFG_EXTICR3_EXTI9) | SYSCFG_EXTICR3_EXTI9_PC;
  EXTI->RTSR |= 1u << 9;
  EXTI->PR = 1u << 9;
  EXTI->IMR |= 1u << 9;
  NVIC_SetPriority(EXTI9_5_IRQn, PRIO_INDEX);
  NVIC_EnableIRQ(EXTI9_5_IRQn);

  // ---- ADCs at 21 MHz ----
  ADC->CCR = ADC_CCR_ADCPRE_0;
  // ADC1: bus voltage injected; pedals and temperature scanned in the background.
  ADC1->SMPR2 = (2u << ADC_SMPR2_SMP6_Pos) | (6u << ADC_SMPR2_SMP2_Pos) | (6u << ADC_SMPR2_SMP3_Pos);
  ADC1->SMPR1 = (6u << ADC_SMPR1_SMP14_Pos) | (6u << ADC_SMPR1_SMP15_Pos);
  ADC1->SQR1 = uint32_t(SCAN_CHANNELS - 1) << ADC_SQR1_L_Pos;
  ADC1->SQR3 = 2u | (3u << 5) | (14u << 10) | (15u << 15);
  ADC1->JSQR = 6u << ADC_JSQR_JSQ4_Pos;
  ADC1->CR1 = ADC_CR1_SCAN;
  ADC1->CR2 = ADC_CR2_ADON | ADC_CR2_CONT | ADC_CR2_DMA | ADC_CR2_DDS | ADC_CR2_JEXTEN_0 | ADC_CR2_JEXTSEL_0;
  // ADC2, ADC3: currents of phases B and C, sampled at the same instant.
  ADC2->SMPR1 = 1u << ADC_SMPR1_SMP10_Pos;
  ADC2->JSQR = 10u << ADC_JSQR_JSQ4_Pos;
  ADC2->CR2 = ADC_CR2_ADON | ADC_CR2_JEXTEN_0 | ADC_CR2_JEXTSEL_0;
  ADC3->SMPR1 = 1u << ADC_SMPR1_SMP11_Pos;
  ADC3->JSQR = 11u << ADC_JSQR_JSQ4_Pos;
  ADC3->CR1 = ADC_CR1_JEOCIE;
  ADC3->CR2 = ADC_CR2_ADON | ADC_CR2_JEXTEN_0 | ADC_CR2_JEXTSEL_0;

  DMA2_Stream0->PAR = reinterpret_cast<uint32_t>(&ADC1->DR);
  DMA2_Stream0->M0AR = reinterpret_cast<uint32_t>(scan_buffer);
  DMA2_Stream0->NDTR = SCAN_CHANNELS * SCAN_DEPTH;
  DMA2_Stream0->CR = DMA_SxCR_MSIZE_0 | DMA_SxCR_PSIZE_0 | DMA_SxCR_MINC | DMA_SxCR_CIRC | DMA_SxCR_EN;
  delay_us(10);
  ADC1->CR2 |= ADC_CR2_SWSTART;
  delay_us(2000);  // fill the pedal buffer once

  NVIC_SetPriority(ADC_IRQn, PRIO_MOTOR);
  NVIC_EnableIRQ(ADC_IRQn);
  NVIC_SetPriority(TIM7_IRQn, PRIO_CONTROL);  // pended by the motor interrupt every 1 ms
  NVIC_EnableIRQ(TIM7_IRQn);
  TIM1->CR1 |= TIM_CR1_CEN;
}

uint16_t pedal(int axis) {
  if (axis == 3) return (GPIOB->IDR & (1u << 2)) ? 0 : 65535;
  uint32_t sum = 0;
  for (int n = 0; n < SCAN_DEPTH; ++n) sum += scan_buffer[n * SCAN_CHANNELS + axis];
  return uint16_t(sum * 16 / SCAN_DEPTH);  // 12 bits plus oversampling
}

float power_stage_temp() {
  uint32_t sum = 0;
  for (int n = 0; n < SCAN_DEPTH; ++n) sum += scan_buffer[n * SCAN_CHANNELS + 3];
  const float ratio = float(sum) / (4096.0f * SCAN_DEPTH);
  if (ratio < 0.01f || ratio > 0.99f) return 125.0f;
  // 10k NTC (beta 3434) to 3.3 V, 3.3k to ground.
  const float ntc = 3300.0f * (1.0f / ratio - 1.0f);
  return 1.0f / (1.0f / 298.15f + std::log(ntc / 10000.0f) / 3434.0f) - 273.15f;
}

void set_vibration(int motor, float duty) {
  const auto ticks = uint32_t(duty * float(TIM2_PERIOD));
  if (motor == 0) TIM2->CCR1 = ticks; else TIM2->CCR2 = ticks;
}

void init_display_uart(uint32_t baud) {
  RCC->APB1ENR |= RCC_APB1ENR_UART4EN;
  __DSB();
  UART4->BRR = (CPU_HZ / 4 + baud / 2) / baud;
  UART4->CR3 = USART_CR3_DMAT;
  UART4->CR1 = USART_CR1_UE | USART_CR1_TE;
  DMA1_Stream4->PAR = reinterpret_cast<uint32_t>(&UART4->DR);
}

bool display_ready() { return !(DMA1_Stream4->CR & DMA_SxCR_EN); }

void display_send(const char* data, size_t len) {
  if (len == 0 || len > sizeof(uart_buffer)) return;
  std::memcpy(uart_buffer, data, len);
  DMA1->HIFCR = DMA_HIFCR_CTCIF4 | DMA_HIFCR_CHTIF4 | DMA_HIFCR_CTEIF4 | DMA_HIFCR_CDMEIF4 | DMA_HIFCR_CFEIF4;
  DMA1_Stream4->M0AR = reinterpret_cast<uint32_t>(uart_buffer);
  DMA1_Stream4->NDTR = len;
  __DSB();
  DMA1_Stream4->CR = (4u << DMA_SxCR_CHSEL_Pos) | DMA_SxCR_MINC | DMA_SxCR_DIR_0 | DMA_SxCR_EN;
}

void start_watchdog() {
  DBGMCU->APB1FZ |= DBGMCU_APB1_FZ_DBG_IWDG_STOP;
  IWDG->KR = 0xCCCC;
  IWDG->KR = 0x5555;
  IWDG->PR = 1;     // 32 kHz / 8
  IWDG->RLR = 400;  // 100 ms
  while (IWDG->SR) {
  }
  IWDG->KR = 0xAAAA;
}

}  // namespace hw
