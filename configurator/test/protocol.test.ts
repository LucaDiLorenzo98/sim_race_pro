import { expect, test } from 'vitest';
import { Cmd, FRAME_SIZE, decodeEntries, decodeFrame, decodeLive, encodeEntries, encodeFrame, encodeLive, type Live } from '../src/device/protocol';
import { PARAMS, PARAM_KEYS } from '../src/device/params';

test('a frame is 64 bytes: command, sequence, status, length, payload', () => {
  const f = encodeFrame(Cmd.ParamGet, 258, new Uint8Array([1, 2, 3]));
  expect(f.length).toBe(FRAME_SIZE);
  expect([...f.slice(0, 7)]).toEqual([0x10, 2, 0, 3, 1, 2, 3]);
  expect(decodeFrame(f)).toEqual({ cmd: 0x10, seq: 2, status: 0, payload: new Uint8Array([1, 2, 3]) });
  expect(decodeFrame(f.slice(0, 20))).toBeNull();
  f[3] = 61;
  expect(decodeFrame(f)).toBeNull();
  expect(() => encodeFrame(1, 0, new Uint8Array(61))).toThrow(RangeError);
});

test('entries are a little-endian id and an int32 or float32', () => {
  const p = encodeEntries([{ id: 0x0102, value: -2, int: true }, { id: 3, value: 1.5, int: false }]);
  expect([...p]).toEqual([2, 1, 0xfe, 0xff, 0xff, 0xff, 3, 0, 0, 0, 0xc0, 0x3f]);
  expect(decodeEntries(p, (id) => id === 0x0102)).toEqual([{ id: 0x0102, value: -2 }, { id: 3, value: 1.5 }]);
});

test('live state survives the wire', () => {
  const live: Live = {
    timeMs: 123456, angle: -450.25, speed: -900, torque: 2.5, current: -3.25, vbus: 24.1, temp: -5, state: 4, faults: 0x80000001,
    raw: [0, 65535, 1200, 7], out: [0, 1, 0.2, 0.8], inputs: 0x7fffff, buttons: 0x80000001, encoders: [-3, 0, 32767], flags: 63, page: 2, calProgress: 100, gainPct: 105,
  };
  const back = decodeLive(encodeLive(live))!;
  expect(back.out.map((x) => Math.round(x * 100) / 100)).toEqual(live.out);
  expect({ ...back, out: live.out }).toEqual(live);
  expect(decodeLive(new Uint8Array(59))).toBeNull();
});

test('every parameter has its own id and a default within its limits', () => {
  expect(new Set(PARAM_KEYS.map((k) => PARAMS[k].id)).size).toBe(PARAM_KEYS.length);
  for (const k of PARAM_KEYS) {
    const p = PARAMS[k];
    expect(p.def, k).toBeGreaterThanOrEqual(p.min);
    expect(p.def, k).toBeLessThanOrEqual(p.max);
  }
});
