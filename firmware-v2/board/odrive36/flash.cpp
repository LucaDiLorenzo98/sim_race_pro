#include "flash.h"

#include <cstring>

#include "hw.h"

namespace flash {

namespace {

constexpr uint32_t SLOT_SIZE = 2048;
constexpr uint32_t SECTOR_SIZE = 128 * 1024;
constexpr int SLOTS = SECTOR_SIZE / SLOT_SIZE;
constexpr uint32_t SECTOR_ADDRESS[2] = {0x080C0000, 0x080E0000};
constexpr uint32_t SECTOR_NUMBER[2] = {10, 11};
constexpr int KEEP_FREE = 8;
static_assert(sizeof(srp::ParamImage) <= SLOT_SIZE);

const srp::ParamImage& slot(int sector, int n) {
  return *reinterpret_cast<const srp::ParamImage*>(SECTOR_ADDRESS[sector] + uint32_t(n) * SLOT_SIZE);
}

bool blank(uint32_t address, uint32_t size) {
  const auto* word = reinterpret_cast<const uint32_t*>(address);
  for (uint32_t n = 0; n < size / 4; ++n)
    if (word[n] != 0xFFFFFFFFu) return false;
  return true;
}

struct Position { int sector = -1, slot = -1; uint32_t sequence = 0; };

Position newest() {
  Position best;
  for (int s = 0; s < 2; ++s) {
    // Slots fill upwards: the first valid one from the top is the newest here.
    for (int n = SLOTS - 1; n >= 0; --n) {
      const srp::ParamImage& image = slot(s, n);
      if (image.magic != srp::PARAM_MAGIC || !srp::Params::image_valid(image)) continue;
      if (best.sector < 0 || int32_t(image.sequence - best.sequence) > 0)
        best = {s, n, image.sequence};
      break;
    }
  }
  return best;
}

// First blank slot of a sector, or SLOTS.
int first_free(int sector) {
  int n = SLOTS;
  while (n > 0 && blank(SECTOR_ADDRESS[sector] + uint32_t(n - 1) * SLOT_SIZE, SLOT_SIZE)) --n;
  return n;
}

void unlock() {
  if (FLASH->CR & FLASH_CR_LOCK) {
    FLASH->KEYR = 0x45670123;
    FLASH->KEYR = 0xCDEF89AB;
  }
  FLASH->SR = FLASH_SR_EOP | FLASH_SR_SOP | FLASH_SR_WRPERR | FLASH_SR_PGAERR | FLASH_SR_PGPERR | FLASH_SR_PGSERR;
}

// The flash cannot be read while it erases, so this runs from RAM with
// interrupts off and keeps the watchdog quiet.
__attribute__((section(".ramfunc"), noinline, long_call)) void erase_from_ram(uint32_t cr) {
  __disable_irq();
  FLASH->CR = cr;
  FLASH->CR = cr | FLASH_CR_STRT;
  __DSB();
  while (FLASH->SR & FLASH_SR_BSY) IWDG->KR = 0xAAAA;
  FLASH->CR = 0;
  __enable_irq();
}

bool erase(int sector) {
  unlock();
  erase_from_ram(FLASH_CR_PSIZE_1 | FLASH_CR_SER | (SECTOR_NUMBER[sector] << FLASH_CR_SNB_Pos));
  // The data cache may still hold the old contents.
  FLASH->ACR &= ~FLASH_ACR_DCEN;
  FLASH->ACR |= FLASH_ACR_DCRST;
  FLASH->ACR &= ~FLASH_ACR_DCRST;
  FLASH->ACR |= FLASH_ACR_DCEN;
  FLASH->CR = FLASH_CR_LOCK;
  return blank(SECTOR_ADDRESS[sector], SECTOR_SIZE);
}

}  // namespace

void prepare() {
  const Position now = newest();
  if (now.sector < 0) return;
  const int other = 1 - now.sector;
  if (first_free(now.sector) > SLOTS - KEEP_FREE && !blank(SECTOR_ADDRESS[other], SECTOR_SIZE))
    erase(other);
}

bool load(srp::Params& params) {
  const Position now = newest();
  return now.sector >= 0 && params.read_image(slot(now.sector, now.slot));
}

bool store(const srp::Params& params) {
  static srp::ParamImage image;
  const Position now = newest();
  int sector = now.sector < 0 ? 0 : now.sector;
  int free = first_free(sector);
  if (free == SLOTS) {
    sector = now.sector < 0 ? 0 : 1 - now.sector;
    free = first_free(sector);
    if (free != 0) {
      if (!erase(sector)) return false;
      free = 0;
    }
  }
  hw::feed_watchdog();  // the motor is off, and the search above took a while
  std::memset(static_cast<void*>(&image), 0, sizeof(image));
  params.write_image(image, now.sequence + 1);

  const uint32_t address = SECTOR_ADDRESS[sector] + uint32_t(free) * SLOT_SIZE;
  const auto* source = reinterpret_cast<const uint32_t*>(&image);
  auto* target = reinterpret_cast<volatile uint32_t*>(address);
  unlock();
  bool ok = true;
  for (uint32_t n = 0; n < sizeof(image) / 4 && ok; ++n) {
    FLASH->CR = FLASH_CR_PSIZE_1 | FLASH_CR_PG;
    target[n] = source[n];
    __DSB();
    while (FLASH->SR & FLASH_SR_BSY) {
    }
    ok = !(FLASH->SR & (FLASH_SR_WRPERR | FLASH_SR_PGAERR | FLASH_SR_PGPERR | FLASH_SR_PGSERR));
  }
  FLASH->CR = FLASH_CR_LOCK;
  hw::feed_watchdog();
  return ok && std::memcmp(reinterpret_cast<const void*>(address), &image, sizeof(image)) == 0;
}

}  // namespace flash
