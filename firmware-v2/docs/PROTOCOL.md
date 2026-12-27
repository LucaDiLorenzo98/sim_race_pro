# USB protocol, version 1.2

The board is a full-speed USB device with two HID interfaces, so Windows needs no driver.

| Interface | Usage page / usage | Used by |
|---|---|---|
| 0 | `0x01` / `0x04` (joystick) + PID force feedback | games, through DirectInput |
| 1 | `0xFF53` / `0x01` | the configurator |

VID/PID are `0x1209` / `0x0001`, a pair that pid.codes reserves for private tests. It has to be
replaced before the project is distributed. Find interface 1 by usage page, not by interface number.

The wire structs are in [`core/protocol.h`](../core/protocol.h), which has no dependencies and can be
included directly. The settings are in [`core/params.def`](../core/params.def).

## Frame

Interface 1 has one 64-byte input report and one 64-byte output report, both **without a report ID**.
On Windows the buffer given to `WriteFile` or `hid_write` is 65 bytes with a leading `0x00`;
`ReadFile` also returns 65 bytes, `hid_read` returns 64.

| Byte | Field | Meaning |
|---|---|---|
| 0 | `cmd` | command; replies have bit 7 set |
| 1 | `seq` | chosen by the PC, copied into the reply |
| 2 | `status` | 0 in requests, a `Status` in replies |
| 3 | `len` | valid bytes in the payload, 0..60 |
| 4..63 | `payload` | little endian, no padding; unused bytes are 0 |

Every request gets exactly one reply, except `Telemetry`. Send one request at a time and wait for its
reply. `Save` and `Defaults` can take up to 2 seconds, everything else answers within a few ms.

| Status | Meaning |
|---|---|
| 0 | OK |
| 1 | unknown command |
| 2 | wrong length |
| 3 | unknown parameter |
| 4 | value out of range, or not a finite number |
| 5 | parameter is read-only |
| 6 | not allowed in the present state |
| 7 | flash error |

## Commands

| Cmd | Name | Request payload | Reply payload |
|---|---|---|---|
| `0x01` | Hello | – | `HelloReply` |
| `0x10` | ParamGet | `ParamGetRequest`: id, count (1..10) | `ParamEntry[n]`, that id and the following ones in table order |
| `0x11` | ParamSet | `ParamEntry[1..10]` | empty; on error `ParamError` with the id at fault |
| `0x12` | ParamInfo | `ParamInfoRequest`: index 0..param_count-1 | `ParamInfoReply`: id, type, limits, default, name |
| `0x13` | Save | – | empty |
| `0x14` | Reload | – | empty; goes back to the values in flash |
| `0x15` | Defaults | – | empty; default settings, calibration kept, not saved |
| `0x20` | Stream | `StreamRequest`: period in ms, 0 = stop, 5..1000 | empty |
| `0x21` | Telemetry | `Telemetry` | **no reply** |
| `0x30` | Action | `ActionRequest`: action, argument | empty |
| `0xC0` | Live | sent by the board while streaming, `seq` counts up | `Live` |

**Check the version first.** Send `Hello`; if `protocol_major` is not 1, stop and ask for an update. A
higher `protocol_minor` only adds things. Payloads may grow at the end in a minor version, so accept a
`len` larger than the struct you know.

**ParamSet applies at once** and changes nothing if any entry is wrong. Values are lost at power-off
until `Save`. `Live.flags` has `LIVE_UNSAVED` while they differ from flash.

**Save switches the motor off** for a moment, because the processor cannot run the motor while it
writes its flash. The torque comes back by itself with a gentle ramp. Do not save while someone is driving.

**Read everything**: `ParamGet` with id 0 and count 10, then again from the last id + 1, until the
reply is empty. An id that does not exist starts from the next one.

**Streaming stops** when the USB connection drops; send `Stream` again after connecting.

**Telemetry** at about 60 Hz. After one second of silence the board clears the game data on the
display and stops the vibration motors. Unknown fields stay 0 and the display shows a dash for them.
Since 1.2 the struct ends with the battery charge, the power of the electric motor (negative while it
recovers energy) and the tyre compound; set `TEL_ERS` when the first two are valid, and `TEL_BOOST`
while the car uses its overtake or boost mode. The board still accepts the 50 byte struct of 1.0.

## Settings

Ranges, defaults and comments are in `params.def`. Types are `float` (IEEE 754, 32 bit) and `int32`.

| Ids | Group | Contents |
|---|---|---|
| `0x0100` | `steer` | total rotation (180..900°), inversion, linearity |
| `0x0200` | `ffb` | torque limit in N·m, gain, damper, friction, inertia, spring, filter, minimum force, end stop, slew rate, per-effect gains |
| `0x0300` + `0x20`·axis | `throttle`, `brake`, `clutch`, `handbrake` | raw minimum and maximum, dead zones, 5-point curve, force mode, vibration |
| `0x0400` + input | `input` | one action per physical input |
| `0x0440` | `input` | encoder pulse length, edges per detent, debounce |
| `0x0500` | `display`, `leds` | page (0 race, 1 car, 2 pedals, 3 force), brightness, rev light thresholds |
| `0x0600` | `motor` | enable, torque constant, current and voltage limits, encoder resolution. Pole pairs and resolution can only change while the motor is off, and doing so discards the calibration |
| `0x0700` | `cal` | calibration results, read-only |
| `0x0800` | `ui` | 8 free `int32` slots the firmware ignores, for example pedal type and face |

- **Pedal inversion:** set `raw_min` larger than `raw_max`.
- **Brake in kg:** with `mode` = 1 full travel is `raw_min + max_force_kg * counts_per_kg`, and `raw_max`
  is ignored. To find `counts_per_kg`, compare `Live.axis_raw` with and without a known weight.
- **Handbrake:** pin PB2 has no analogue function on this processor, so the raw value is only 0 or 65535.
- **Vibration:** used on `throttle` (motor A) and `brake` (motor B); ignored on the other two.

### Input actions

| Value | Action |
|---|---|
| 0 | nothing |
| 1..32 | HID button 1..32 |
| 33, 34, 35, 36 | hat up, right, down, left |
| 64 | centre the wheel (only below 30°/s) |
| 65, 66 | force feedback gain +5%, -5% |
| 67, 68 | next, previous display page |
| 69 | torque off / on |

Values that are not listed do nothing.

Inputs in order, which is both the bit in `Live.inputs` and the offset from `0x0400`: buttons 1..12
(0..11; the wheel has 11, number 12 is a spare), left paddle (12), right paddle (13), then clockwise, counter-clockwise and push for encoder 1
(14..16), encoder 2 (17..19), encoder 3 (20..22) and, since 1.1, encoder 4 (23..25).
`Live.encoder` counts the detents of encoders 1 to 3 only.

## Actions

| Value | Action | Argument |
|---|---|---|
| 1 | centre: the present position becomes straight ahead; `Save` to keep it | – |
| 2 / 3 | torque off / on | – |
| 4 | clear faults | – |
| 5 / 6 | start / abort motor calibration | – |
| 7 / 8 | store the present raw pedal value as minimum / maximum | axis 0..3 |
| 9 | run a vibration motor for one second | 0 = A, 1 = B |
| 10 / 11 | restart / restart in DFU mode for a firmware update | – |

Aborting a calibration leaves the torque off (`LIVE_USER_STOP`) until action 3.

Before action 5 the configurator must warn the user: **the wheel turns by itself, about one turn each
way.** Hands off, cables clear, wheel straight at the start. Progress is in `Live.cal_progress`; it is
finished when `Live.state` leaves `Calibrating`; look at `Live.faults` for the outcome. The position
at the start becomes the wheel centre. The result is not stored until `Save`.

## Conventions

- Angles and torques are positive clockwise, seen from the driver's seat.
- `Live.angle_cdeg` is relative to the position at power-on until `LIVE_INDEX_FOUND` is set. The
  encoder index passes at the latest after one full turn. The board assumes the wheel was
  within half a turn of centre at power-on.
- Faults switch the torque off and need action 4. Undervoltage clears by itself, but if the supply
  went away while the motor was on (emergency stop), the torque stays off with `LIVE_USER_STOP` set
  until action 3. If the board itself is powered from the motor supply, the emergency stop also
  switches the board off, and the USB device disappears until the supply is back.
