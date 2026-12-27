# SIM Race PRO 2 firmware

One program for one board: direct drive motor, encoder, pedals, steering wheel, rev lights and
display. The PC sees a USB wheel with native force feedback, without ViGEm.

> **Not tested on hardware.** There was no motor or board to try it on. What has been checked is
> listed below. Follow [PRIMA_ACCENSIONE.md](docs/PRIMA_ACCENSIONE.md) (Italian) for the first start.

| Folder | Contents |
|---|---|
| `core/` | everything that does not depend on the board: motor control, force feedback, pedals, inputs, display, settings, configurator protocol |
| `board/odrive36/` | registers of the ODrive 3.6 class board, USB, flash. A different board needs a new folder like this one |
| `tests/` | tests on the PC, with a simulated motor |
| `display/` | pictures for the 5" display, the script that draws them and previews of the pages |
| `docs/` | [USB protocol](docs/PROTOCOL.md), [wiring](docs/HARDWARE.md), [display](docs/DISPLAY.md) and [first start](docs/PRIMA_ACCENSIONE.md) (both Italian) |

A different motor needs no code: pole pairs, current, torque constant and encoder resolution are settings.

## How it works

| Rate | Interrupt | Work |
|---|---|---|
| 20 kHz | ADC | phase currents, encoder, field oriented control, over-current and voltage protection |
| 1 kHz | TIM7 | pedals, force feedback effects, torque law, state machine |
| main loop | – | USB, steering wheel over I2C (1 kHz), lights, display, flash |

The motor stays off until it has been calibrated and `motor.enable` is 1. The torque goes to zero
when the wheel is detached, USB is lost, the encoder or gate driver reports an error, or current,
voltage, temperature or speed leave their limits. A watchdog restarts the board if either interrupt
or the main loop stops.

## Building

Tests (any C++17 compiler):

```
cmake -B build && cmake --build build && ctest --test-dir build --output-on-failure
```

Firmware (needs `arm-none-eabi-gcc` and CMake 3.20; downloads TinyUSB and the ST headers):

```
cmake -B build-fw -S board/odrive36 --toolchain board/odrive36/arm-gcc.cmake
cmake --build build-fw
```

The result is `build-fw/srp_firmware.hex`.

## What has been checked

- The tests simulate a motor similar to a hoverboard one, with friction, cogging, dead time and
  noise: calibration with both phase orders, torque size and direction, alignment, all protections,
  end stop, settings and protocol.
- The display pages are drawn by a simulated display from the commands the firmware really sends, and
  look the same whatever was on the screen before. No real display has been tried.
- The USB report descriptor matches the structs, and contains what the Linux force feedback driver
  requires. It has not been tried with Windows or a game.
- The board code compiles without warnings. Nothing in `board/` has ever run.
- In an emulator the 20 kHz step takes about 1,100 instructions and the 1 kHz step about 5,000 with
  24 effects playing. The budgets are 8,400 and 168,000 clock cycles.

Dependencies: [TinyUSB](https://github.com/hathach/tinyusb) (MIT), ST CMSIS device files and ARM
CMSIS (Apache 2.0).
