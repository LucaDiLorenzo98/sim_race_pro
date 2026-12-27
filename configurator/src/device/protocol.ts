// USB protocol 1.x of the board, byte for byte as in firmware-v2/core/protocol.h.
// Nothing outside src/device knows about frames.

export const FRAME_SIZE = 64;
export const PAYLOAD_SIZE = 60;
export const PROTOCOL_MAJOR = 1;
export const VALUES_PER_FRAME = 10;
export const REPLY = 0x80;

export const Cmd = {
  Hello: 0x01, ParamGet: 0x10, ParamSet: 0x11, Save: 0x13, Reload: 0x14, Defaults: 0x15,
  Stream: 0x20, Telemetry: 0x21, Action: 0x30, Live: 0x40,
} as const;

export const Status = {
  Ok: 0, UnknownCommand: 1, BadLength: 2, UnknownParam: 3, OutOfRange: 4, ReadOnly: 5, NotAllowedNow: 6, FlashError: 7,
} as const;

export const BoardAction = {
  Center: 1, TorqueOff: 2, TorqueOn: 3, ClearFaults: 4, CalibrateMotor: 5, AbortCalibration: 6,
  PedalRestStore: 7, PedalFullStore: 8, TestVibration: 9, Reboot: 10,
} as const;

export const BoardState = { Boot: 0, Disabled: 1, Calibrating: 2, Aligning: 3, Active: 4, Fault: 5 } as const;

export const LiveFlag = {
  WheelAttached: 1, MotorActive: 2, IndexFound: 4, GameForces: 8, Unsaved: 16, UserStop: 32,
} as const;

/** What a wheel input does; 1..32 press that HID button. */
export const Act = {
  None: 0, HatUp: 33, HatRight: 34, HatDown: 35, HatLeft: 36,
  Center: 64, ForceUp: 65, ForceDown: 66, PageNext: 67, PagePrev: 68, TorqueToggle: 69,
} as const;

export interface Frame { cmd: number; seq: number; status: number; payload: Uint8Array }

export interface Hello { major: number; minor: number; firmware: string; board: number; paramCount: number; name: string }

export interface Live {
  timeMs: number;
  angle: number;        // degrees, clockwise positive
  speed: number;        // degrees per second
  torque: number;       // N·m, clockwise positive
  current: number;      // A
  vbus: number;         // V
  temp: number;         // °C
  state: number;
  faults: number;
  raw: number[];        // throttle, brake, clutch, handbrake: 0..65535
  out: number[];        // the same after calibration and curve: 0..1
  inputs: number;       // one bit per physical input
  buttons: number;      // one bit per HID button
  encoders: number[];
  flags: number;
  page: number;
  calProgress: number;
  gainPct: number;
}

/** Tyres, as the display names them; 0 = the game does not tell. */
export const Compound = { Unknown: 0, Soft: 1, Medium: 2, Hard: 3, Intermediate: 4, Wet: 5 } as const;

/** Fields the running game does not give are 0 or false. */
export interface Telemetry {
  game: string;
  paused: boolean;
  rpm: number;
  rpmMax: number;
  gear: number;         // -1 = R, 0 = N
  speed: number;        // km/h
  throttle: number;     // 0..1
  brake: number;        // 0..1
  latG: number;
  abs: boolean;         // working right now
  tc: boolean;
  limiter: boolean;     // pit limiter
  drs: boolean;         // wing open
  ers: boolean;         // battery and mguk are real
  boost: boolean;       // overtake mode in use
  battery: number;      // 0..1
  mguk: number;         // -1 = harvesting, 1 = pushing
  compound: number;
  position: number;
  lap: number;
  laps: number;
  lapMs: number;
  lastMs: number;
  bestMs: number;
  deltaMs: number;
  fuel: number;         // litres or kg, as the game counts it
  fuelLaps: number;
  tcLevel: number;
  absLevel: number;
  brakeBias: number;    // % at the front
  tyres: number[];      // °C: front left, front right, rear left, rear right
}

export function encodeFrame(cmd: number, seq: number, payload: Uint8Array = new Uint8Array(), status = 0): Uint8Array {
  if (payload.length > PAYLOAD_SIZE) throw new RangeError('payload too long');
  const frame = new Uint8Array(FRAME_SIZE);
  frame.set([cmd, seq & 0xff, status, payload.length]);
  frame.set(payload, 4);
  return frame;
}

export function decodeFrame(bytes: Uint8Array): Frame | null {
  if (bytes.length < FRAME_SIZE || bytes[3] > PAYLOAD_SIZE) return null;
  return { cmd: bytes[0], seq: bytes[1], status: bytes[2], payload: bytes.slice(4, 4 + bytes[3]) };
}

const viewOf = (b: Uint8Array) => new DataView(b.buffer, b.byteOffset, b.byteLength);

export interface Entry { id: number; value: number; int: boolean }

export function encodeEntries(entries: Entry[]): Uint8Array {
  const out = new Uint8Array(entries.length * 6);
  const v = viewOf(out);
  entries.forEach((e, i) => {
    v.setUint16(i * 6, e.id, true);
    if (e.int) v.setInt32(i * 6 + 2, Math.round(e.value), true);
    else v.setFloat32(i * 6 + 2, e.value, true);
  });
  return out;
}

/** The wire does not say whether a value is a float: `isInt` looks it up by id. */
export function decodeEntries(payload: Uint8Array, isInt: (id: number) => boolean): { id: number; value: number }[] {
  const v = viewOf(payload);
  const out = [];
  for (let at = 0; at + 6 <= payload.length; at += 6) {
    const id = v.getUint16(at, true);
    out.push({ id, value: isInt(id) ? v.getInt32(at + 2, true) : v.getFloat32(at + 2, true) });
  }
  return out;
}

export function decodeHello(payload: Uint8Array): Hello | null {
  if (payload.length < 48) return null;
  const name = new TextDecoder().decode(payload.slice(24, 48)).split('\0')[0];
  return {
    major: payload[0], minor: payload[1], firmware: `${payload[2]}.${payload[3]}.${payload[4]}`,
    board: payload[5], paramCount: viewOf(payload).getUint16(6, true), name,
  };
}

export function encodeHello(h: Hello): Uint8Array {
  const out = new Uint8Array(48);
  out.set([h.major, h.minor, ...h.firmware.split('.').map(Number), h.board]);
  viewOf(out).setUint16(6, h.paramCount, true);
  out.set([26, 4, 14, 4], 20);
  out.set(new TextEncoder().encode(h.name).slice(0, 23), 24);
  return out;
}

export function decodeLive(payload: Uint8Array): Live | null {
  if (payload.length < 60) return null;
  const v = viewOf(payload);
  return {
    timeMs: v.getUint32(0, true), angle: v.getInt32(4, true) / 100, speed: v.getInt16(8, true),
    torque: v.getInt16(10, true) / 1000, current: v.getInt16(14, true) / 100, vbus: v.getUint16(16, true) / 100,
    temp: v.getInt8(18), state: payload[19], faults: v.getUint32(20, true),
    raw: [0, 1, 2, 3].map((i) => v.getUint16(24 + i * 2, true)),
    out: [0, 1, 2, 3].map((i) => v.getUint16(32 + i * 2, true) / 65535),
    inputs: v.getUint32(40, true), buttons: v.getUint32(44, true),
    encoders: [0, 1, 2].map((i) => v.getInt16(48 + i * 2, true)),
    flags: payload[54], page: payload[55], calProgress: payload[56], gainPct: payload[57],
  };
}

export function encodeLive(l: Live): Uint8Array {
  const out = new Uint8Array(60);
  const v = viewOf(out);
  const i16 = (x: number) => Math.max(-32768, Math.min(32767, Math.round(x)));
  v.setUint32(0, l.timeMs, true);
  v.setInt32(4, Math.round(l.angle * 100), true);
  v.setInt16(8, i16(l.speed), true);
  v.setInt16(10, i16(l.torque * 1000), true);
  v.setInt16(12, i16(l.torque * 1000), true);
  v.setInt16(14, i16(l.current * 100), true);
  v.setUint16(16, Math.round(l.vbus * 100), true);
  v.setInt8(18, l.temp);
  out[19] = l.state;
  v.setUint32(20, l.faults, true);
  l.raw.forEach((x, i) => v.setUint16(24 + i * 2, Math.round(x), true));
  l.out.forEach((x, i) => v.setUint16(32 + i * 2, Math.round(x * 65535), true));
  v.setUint32(40, l.inputs >>> 0, true);
  v.setUint32(44, l.buttons >>> 0, true);
  l.encoders.slice(0, 3).forEach((x, i) => v.setInt16(48 + i * 2, x, true));
  out.set([l.flags, l.page, l.calProgress, l.gainPct], 54);
  return out;
}
