# Wiring

Board: ODrive 3.6 class (STM32F405RG, two DRV8301, 0.5 mΩ shunts). Connector names from the
[ODrive 3.x pinout](https://docs.odriverobotics.com/v/0.5.5/pinout.html); STM32 pins from the
ODrive 0.5.6 sources and the NuttX port for this board. **Clones have not been checked: compare before connecting anything.**

| Board pin | STM32 | Use |
|---|---|---|
| M0 A, B, C | PA8–10, PB13–15 | motor phases, any order |
| AUX | PB10, PB11 | brake resistor |
| M0 encoder A, B, Z | PB4, PB5, PC9 | magnetic encoder, 3.3 V or 5 V |
| GPIO1, GPIO2 | PA0, PA1 | display RX, display TX (115200 baud) |
| GPIO3, 4, 5 | PA2, PA3, PC4 | throttle, brake, clutch, analogue 0–3.3 V |
| GPIO6 | PB2 | handbrake switch to ground |
| GPIO7, GPIO8 | PA15, PB3 | vibration motors A and B, 20 kHz PWM, through a MOSFET each |
| M1 encoder A, B | PB6, PB7 | wheel I2C: SCL, SDA, 400 kHz |
| M1 encoder Z | PC15 | free; the firmware polls the wheel and needs no interrupt line |
| USB | PA11, PA12 | PC |

Points to check on the real board:

- **Handbrake:** PB2 has no analogue function. An analogue handbrake needs a different pin.
- **Brake:** GPIO4 reads the load cell. The Hall sensor on the brake has no board pin and no contact
  in the pedal connector yet, so the firmware does not use it.
- **Wheel presence:** contact 10 of the wheel connector has no board pin assigned. The firmware
  recognises the wheel by the answers of its I2C chips and drops the torque within about 20 ms.
- **Noise filters:** from version 3.5, GPIO1, 2, 6, 7 and 8 have suppression filters. The serial
  display and the 20 kHz vibration PWM run through them: check the signals, and lower the PWM
  frequency if the edges are too slow.
- **M1 encoder inputs** may carry filter capacitors. They would distort a 400 kHz I2C bus: remove
  them or lower the speed (`I2C1->CCR` in `wheel_bus.cpp`).
- **Supply:** ODrive boards take their logic supply from the motor supply. If yours does too, the
  emergency stop switches off the whole board, and the start-up alignment runs again afterwards.
- **`motor.vbus_divider`:** 11 for 24 V boards, 19 for 56 V boards. The wrong value reads as an
  under- or overvoltage and keeps the motor off.

## Steering wheel

Two MCP23017 at `0x20` and `0x21`, every contact between pin and ground, no external resistors
except 2.2–4.7 kΩ pull-ups to 3.3 V on SDA and SCL. Power the chips from 3.3 V, or use a level
shifter: at 5 V they do not reliably recognise 3.3 V as high.

| Chip | Pins | Contact |
|---|---|---|
| `0x20` | GPA0–GPA6 | buttons 1–7 |
| `0x20` | GPB0–GPB3 | buttons 8–11 |
| `0x20` | GPB4 | spare, works as button 12 |
| `0x20` | GPB5, GPB6 | left paddle, right paddle |
| `0x21` | GPA0–GPA5 | encoder 1 A, B, encoder 2 A, B, encoder 3 A, B |
| `0x21` | GPB0–GPB2 | push button of encoder 1, 2, 3 |
| `0x21` | GPB3, GPB4, GPB5 | encoder 4 A, B, push button |

GPA6 and GPB6 of `0x21` are free. GPA7 and GPB7 stay unused on both chips: recent data sheets allow them only as outputs.

The rev lights are driven by a PCA9685 at `0x40`, outputs 0–13 from left to right. The project
document does not name a chip; this one is my choice and is confined to `wheel_bus.cpp`.

## Display

A Nextion compatible 800 × 480 display. Set `baud=115200` in its `Program.s`. The firmware sends
only values that change; the pages have to be drawn in the Nextion Editor with these names.
`t…` are text, `n…` number and `j…` progress bar components.

| Page | Components |
|---|---|
| 0, race | `nLive` `tGear` `nSpeed` `nRpm` `jRpm` `jThrottle` `jBrake` `nAbs` `nTc` `nAngle` `nFault` |
| 1, car | `nLive` `nSpeed` `nRpm` `nRpmMax` `jRpm` `tGear` `tLatG` `nAngle` `nFault` |
| 2, pedals | `jThrottle` `nThrottle` `jBrake` `nBrake` `jClutch` `nClutch` `nFault` |
| 3, force | `tTorque` `jTorque` `nGain` `tLimit` `nRange` `nAngle` `nState` `nFault` |

`nLive` is 1 while a game sends data; at 0 the page can show a waiting message. `nAbs` and `nTc` are
1 while the system intervenes. `jTorque` is 50 at zero torque.

These are sent only once the PC provides them, which the configurator does not do yet:

| Page | Components |
|---|---|
| 0, race | `tDelta` `tLap` `nPos` `nLapNo` |
| 1, car | `tLast` `tBest` `tFuel` `tFuelLaps` `tBias` `nTyreFL` `nTyreFR` `nTyreRL` `nTyreRR` |

A component that is missing from the page only makes the display ignore that command.
