// USB protocol between the SIM Race PRO 2 board and the configurator.
// Plain C++17 with no dependencies: the configurator can include this file as is.
// The prose version is docs/PROTOCOL.md; keep the two in step.
#pragma once
#include <cstddef>
#include <cstdint>

namespace srp {

constexpr uint8_t PROTOCOL_MAJOR = 1;  // breaking change
constexpr uint8_t PROTOCOL_MINOR = 2;  // additions only

// Temporary ids: 0x1209/0x0001 is the pid.codes range reserved for private tests.
constexpr uint16_t USB_VID = 0x1209;
constexpr uint16_t USB_PID = 0x0001;
constexpr uint16_t CONFIG_USAGE_PAGE = 0xFF53;
constexpr uint16_t CONFIG_USAGE = 0x0001;

constexpr size_t FRAME_SIZE = 64;
constexpr size_t PAYLOAD_SIZE = 60;
constexpr uint8_t REPLY = 0x80;  // set in Frame::cmd of every reply

enum class Cmd : uint8_t {
  Hello = 0x01,
  ParamGet = 0x10,
  ParamSet = 0x11,
  ParamInfo = 0x12,
  Save = 0x13,
  Reload = 0x14,
  Defaults = 0x15,
  Stream = 0x20,
  Telemetry = 0x21,  // the only command without a reply
  Action = 0x30,
  Live = 0x40,       // sent by the board as 0xC0, never a request
};

enum class Status : uint8_t {
  Ok = 0,
  UnknownCommand = 1,
  BadLength = 2,
  UnknownParam = 3,
  OutOfRange = 4,
  ReadOnly = 5,
  NotAllowedNow = 6,
  FlashError = 7,
};

enum class ActionId : uint8_t {
  Center = 1,          // current position becomes the wheel centre
  TorqueOff = 2,       // software stop, stays until TorqueOn
  TorqueOn = 3,
  ClearFaults = 4,
  CalibrateMotor = 5,  // the wheel turns by itself, about one turn each way
  AbortCalibration = 6,
  PedalRestStore = 7,  // arg = axis 0..3: store the present raw value as raw_min
  PedalFullStore = 8,  // arg = axis 0..3: store the present raw value as raw_max
  TestVibration = 9,   // arg = motor 0..1, runs for one second
  Reboot = 10,
  RebootDfu = 11,
};

// What a wheel input does. 1..32 press that HID button.
enum Action : uint8_t {
  ACT_NONE = 0,
  ACT_BUTTON_1 = 1,
  ACT_BUTTON_32 = 32,
  ACT_HAT_UP = 33,
  ACT_HAT_RIGHT = 34,
  ACT_HAT_DOWN = 35,
  ACT_HAT_LEFT = 36,
  ACT_CENTER = 64,
  ACT_FORCE_UP = 65,    // ffb.gain + 5%
  ACT_FORCE_DOWN = 66,
  ACT_PAGE_NEXT = 67,
  ACT_PAGE_PREV = 68,
  ACT_TORQUE_TOGGLE = 69,
};

enum class State : uint8_t {
  Boot = 0,
  Disabled = 1,     // motor.enable = 0, not calibrated, or stopped by the user
  Calibrating = 2,
  Aligning = 3,     // short start-up movement, up to about 12 degrees
  Active = 4,
  Fault = 5,
};

enum Fault : uint32_t {
  FAULT_UNDERVOLTAGE = 1u << 0,   // also: emergency stop pressed
  FAULT_OVERVOLTAGE = 1u << 1,
  FAULT_OVERCURRENT = 1u << 2,
  FAULT_DRIVER = 1u << 3,         // DRV8301 reported a fault
  FAULT_OVERTEMP = 1u << 4,
  FAULT_ENCODER = 1u << 5,        // lost counts or index in the wrong place
  FAULT_OVERSPEED = 1u << 6,
  FAULT_ALIGNMENT = 1u << 7,      // wheel did not follow; held or blocked
  FAULT_CALIBRATION = 1u << 8,
  FAULT_CONTROL_LATE = 1u << 9,   // control loop missed its deadline
  FAULT_FLASH = 1u << 10,         // stored settings unreadable, defaults in use
};

enum LiveFlags : uint8_t {
  LIVE_WHEEL_ATTACHED = 1u << 0,
  LIVE_MOTOR_ACTIVE = 1u << 1,
  LIVE_INDEX_FOUND = 1u << 2,     // before this the angle is relative to power-on
  LIVE_GAME_FORCES = 1u << 3,
  LIVE_UNSAVED = 1u << 4,
  LIVE_USER_STOP = 1u << 5,
};

// Bit positions in Live::inputs, and offset of the parameter 0x0400 + n.
enum Input : uint8_t {
  IN_BTN1 = 0, IN_BTN12 = 11,     // button 12 is a spare input
  IN_PADDLE_LEFT = 12, IN_PADDLE_RIGHT = 13,
  IN_ENC1_CW = 14, IN_ENC1_CCW, IN_ENC1_PUSH,
  IN_ENC2_CW, IN_ENC2_CCW, IN_ENC2_PUSH,
  IN_ENC3_CW, IN_ENC3_CCW, IN_ENC3_PUSH,
  IN_ENC4_CW, IN_ENC4_CCW, IN_ENC4_PUSH,  // since 1.1
  IN_COUNT,
};

enum TelemetryFlags : uint8_t {
  TEL_ABS = 1u << 0,
  TEL_TC = 1u << 1,
  TEL_PIT_LIMITER = 1u << 2,
  TEL_PAUSED = 1u << 3,
  TEL_DRS = 1u << 4,
  TEL_SHIFT_NOW = 1u << 5,  // game's own shift light, overrides leds.blink
  TEL_ERS = 1u << 6,        // battery_pct and mguk_pct are valid (since 1.2)
  TEL_BOOST = 1u << 7,      // overtake or boost mode in use (since 1.2)
};

enum class Compound : uint8_t { Unknown = 0, Soft, Medium, Hard, Intermediate, Wet };

// Little endian, no padding. Every struct below is a wire format.
#pragma pack(push, 1)

struct Frame {
  uint8_t cmd;
  uint8_t seq;     // chosen by the PC, copied into the reply
  uint8_t status;  // Status in replies, 0 in requests
  uint8_t len;     // valid bytes in payload
  uint8_t payload[PAYLOAD_SIZE];
};
static_assert(sizeof(Frame) == FRAME_SIZE);

struct HelloReply {
  uint8_t protocol_major, protocol_minor;
  uint8_t fw_major, fw_minor, fw_patch;
  uint8_t board;            // 1 = ODrive 3.6 class
  uint16_t param_count;
  uint8_t uid[12];
  uint8_t input_count, axis_count, led_count, page_count;
  char name[24];            // zero terminated
};
static_assert(sizeof(HelloReply) == 48);

// ParamGet request: id is where to start; the reply holds the values of
// that parameter and the ones that follow it in the table.
struct ParamGetRequest {
  uint16_t id;
  uint8_t count;            // 1..PARAM_VALUES_PER_FRAME (10)
};
constexpr size_t PARAM_VALUES_PER_FRAME = PAYLOAD_SIZE / 6;

union ParamValue {
  float f;
  int32_t i;
  ParamValue() = default;
  constexpr explicit ParamValue(float x) : f(x) {}
  constexpr explicit ParamValue(int32_t x) : i(x) {}
};
struct ParamEntry {
  uint16_t id;
  ParamValue value;
};
static_assert(sizeof(ParamEntry) == 6);
// ParamGet reply and ParamSet request: ParamEntry[len / 6]. ParamSet is atomic.

enum class ParamType : uint8_t { Float = 0, Int = 1 };

struct ParamInfoRequest { uint16_t index; };  // position in the table, 0..param_count-1
struct ParamInfoReply {
  uint16_t index, id;
  ParamType type;
  uint8_t read_only;
  ParamValue min, max, def;
  char name[32];            // "group.name", zero terminated
};
static_assert(sizeof(ParamInfoReply) == 50);

struct ParamError { uint16_t id; };  // payload of a ParamSet reply with an error status

struct StreamRequest { uint16_t period_ms; };  // 0 = stop, otherwise 5..1000
struct ActionRequest { ActionId action; uint8_t arg; };

struct Live {
  uint32_t time_ms;
  int32_t angle_cdeg;       // 0.01 degree, positive = clockwise from the driver's seat
  int16_t speed_dps;
  int16_t torque_mnm;       // commanded, positive = clockwise
  int16_t torque_meas_mnm;  // measured q current * motor.torque_constant
  int16_t current_ca;       // 0.01 A
  uint16_t vbus_cv;         // 0.01 V
  int8_t temp_c;
  State state;
  uint32_t faults;
  uint16_t axis_raw[4];     // throttle, brake, clutch, handbrake
  uint16_t axis_out[4];     // after calibration, dead zones and curve
  uint32_t inputs;          // physical inputs, bit = Input
  uint32_t buttons;         // HID buttons as the game sees them, bit 0 = button 1
  int16_t encoder[3];       // encoders 1..3, detents since power-on, clockwise positive
  uint8_t flags;            // LiveFlags
  uint8_t page;
  uint8_t cal_progress;     // 0..100 while Calibrating
  uint8_t gain_pct;         // ffb.gain * 100, changes from the wheel too
  uint16_t control_max_us;  // worst time spent in one 1 ms control step
};
static_assert(sizeof(Live) == PAYLOAD_SIZE);

struct Telemetry {
  uint16_t rpm, rpm_max;
  int8_t gear;              // -1 = R, 0 = N
  uint8_t flags;            // TelemetryFlags
  uint16_t speed_dkmh;      // 0.1 km/h
  uint8_t throttle, brake;  // 0..255, as seen by the game
  int16_t lat_g_cg;         // 0.01 g
  uint8_t vib_throttle, vib_brake;    // 0..255
  uint8_t rumble, rumble_hz;          // added to the wheel torque, 255 = 10% of the limit
  uint8_t position, cars;
  uint16_t lap, laps;
  uint32_t lap_ms, last_ms, best_ms;  // 0 = none
  int32_t delta_ms;                   // to the best lap of the session, negative = faster
  uint16_t fuel_dl, fuel_laps_d;      // 0.1 l (0.1 kg in the F1 games), 0.1 laps
  uint8_t tc_level, abs_level;
  uint16_t brake_bias_d;              // 0.1 %
  uint8_t tyre_c[4];                  // FL FR RL RR
  // Since 1.2. The board accepts frames that end before this line.
  uint8_t battery_pct;                // 0..100
  int8_t mguk_pct;                    // -100 = harvesting at full power, 100 = deploying
  Compound compound;
  uint8_t reserved;
};
static_assert(sizeof(Telemetry) == 54);
constexpr size_t TELEMETRY_SIZE_1_0 = 50;
constexpr uint32_t TELEMETRY_TIMEOUT_MS = 1000;

#pragma pack(pop)

}  // namespace srp
