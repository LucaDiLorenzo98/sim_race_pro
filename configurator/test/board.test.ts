import { afterEach, expect, test, vi } from 'vitest';
import { Board, defaults, entryGroups, legal, type Transport } from '../src/device/board';
import { SimulatedBoard } from '../src/device/simulated';
import { BoardAction, LiveFlag, REPLY, Status, encodeFrame, type Live } from '../src/device/protocol';
import { demoLap } from '../src/demo';

afterEach(() => { vi.useRealTimers(); });

async function connected(saved = {}) {
  const onSave = vi.fn();
  const sim = new SimulatedBoard(saved, onSave), board = new Board(sim);
  let live!: Live;
  board.onLive = (l) => { live = l; };
  const values = await board.open();
  return { sim, board, values, onSave, live: () => live };
}

test('reads every setting, changes some, saves and reloads', async () => {
  const { board, values, onSave } = await connected({ 'steer.range_deg': 720 });
  expect(Object.keys(values).sort()).toEqual(Object.keys(defaults()).sort());
  expect(values['steer.range_deg']).toBe(720);
  await board.set({ 'steer.range_deg': 540, 'ffb.gain': 0.5 });
  await board.save();
  expect(onSave.mock.lastCall![0]).toMatchObject({ 'steer.range_deg': 540, 'ffb.gain': 0.5 });
  await board.set({ 'steer.range_deg': 360 });
  expect((await board.reload())['steer.range_deg']).toBe(540);
  expect((await board.factory())['steer.range_deg']).toBe(defaults()['steer.range_deg']);
  board.close();
});

test('never sends an illegal or read-only value', () => {
  expect(legal('ffb.torque_limit_nm', 1e9)).toBeLessThanOrEqual(30);
  expect(legal('ffb.gain', NaN)).toBe(defaults()['ffb.gain']);
  const groups = entryGroups(defaults());
  expect(groups.every((g) => g.length <= 10)).toBe(true);
  expect(groups.flat().length).toBe(Object.keys(defaults()).length - entryGroupsLeftOut());
});
const entryGroupsLeftOut = () => Object.keys(defaults()).filter((k) => entryGroups({ [k]: 0 }).length === 0).length;

test('reports refusals, silence and disconnection', async () => {
  vi.useFakeTimers();
  let reply: (f: Uint8Array) => void = () => {};
  const mute: Transport = { send: (f) => reply(f), onFrame: () => {}, close: () => {} };
  const board = new Board(mute);
  reply = (f) => mute.onFrame(encodeFrame(f[0] | REPLY, f[1], new Uint8Array(), Status.NotAllowedNow));
  await expect(board.save()).rejects.toMatchObject({ status: Status.NotAllowedNow });
  reply = () => {};
  const silent = expect(board.action(1)).rejects.toThrow('non risponde');
  await vi.advanceTimersByTimeAsync(600);
  await silent;
  const cut = expect(board.action(1)).rejects.toThrow('scollegata');
  await vi.advanceTimersByTimeAsync(1);
  board.close();
  await cut;
});

test('a late reply does not answer the next request', async () => {
  const t: Transport = { send: (f) => {
    t.onFrame(encodeFrame(f[0] | REPLY, f[1] - 1, new Uint8Array(), Status.FlashError));
    t.onFrame(encodeFrame(f[0] | REPLY, f[1]));
  }, onFrame: () => {}, close: () => {} };
  await expect(new Board(t).save()).resolves.toBeUndefined();
});

test('the wheel follows the demo lap, within the torque limit, and never blows up', async () => {
  vi.useFakeTimers();
  const { sim, board, live } = await connected({ 'ffb.torque_limit_nm': 2 });
  let peak = 0, worst = 0;
  for (let t = 0; t < 30; t += 0.016) {
    const m = demoLap(t, 900);
    sim.driver.steerDeg = m.steerDeg; sim.driver.feet = m.feet; sim.telemetry = m.telemetry;
    sim.step(0.016);
    await vi.advanceTimersByTimeAsync(16);
    peak = Math.max(peak, Math.abs(live().torque));
    worst = Math.max(worst, Math.abs(live().angle - m.steerDeg));
  }
  expect(peak).toBeGreaterThan(0.2);
  expect(peak).toBeLessThanOrEqual(2.001);
  expect(worst).toBeLessThan(40);
  board.close();
});

test('stopping the motor removes the force; detaching the wheel too', async () => {
  vi.useFakeTimers();
  const { sim, board, live } = await connected();
  sim.driver.steerDeg = 300;
  await vi.advanceTimersByTimeAsync(1000);
  await board.action(BoardAction.TorqueOff);
  await vi.advanceTimersByTimeAsync(500);
  expect(live().torque).toBe(0);
  expect(live().flags & LiveFlag.UserStop).toBeTruthy();
  await board.action(BoardAction.TorqueOn);
  sim.attached = false;
  await vi.advanceTimersByTimeAsync(500);
  expect(live().flags & (LiveFlag.WheelAttached | LiveFlag.MotorActive)).toBe(0);
  board.close();
});

test('a knob click runs its action and presses its button', async () => {
  vi.useFakeTimers();
  const { sim, board, live } = await connected();
  const before = live()?.gainPct ?? 100;
  sim.turn(1, true); // knob 2: force up
  await vi.advanceTimersByTimeAsync(40);
  expect(live().gainPct).toBe(before + 5);
  sim.turn(0, true); // knob 1: button 15
  await vi.advanceTimersByTimeAsync(20);
  expect(live().buttons).toBe(1 << 14);
  await vi.advanceTimersByTimeAsync(500);
  expect(live().buttons).toBe(0);
  board.close();
});

test('poles and encoder change only with the motor off, and undo the calibration', async () => {
  vi.useFakeTimers();
  const { board } = await connected();
  await vi.advanceTimersByTimeAsync(40);
  await expect(board.set({ 'motor.pole_pairs': 7 })).rejects.toMatchObject({ status: Status.NotAllowedNow });
  await board.set({ 'motor.enable': 0 });
  await vi.advanceTimersByTimeAsync(40);
  await board.set({ 'motor.pole_pairs': 7 });
  expect((await board.readAll())['cal.valid']).toBe(0);
  board.close();
});

test('the fourth knob presses its own buttons', async () => {
  vi.useFakeTimers();
  const { sim, board, live } = await connected();
  sim.turn(3, false);
  await vi.advanceTimersByTimeAsync(20);
  expect([live().inputs, live().buttons]).toEqual([1 << 24, 1 << 21]);
  board.close();
});

test('settings an older firmware lacks are not sent', async () => {
  const { sim, board } = await connected();
  board.known.delete('input.enc4_cw');
  const sent = vi.spyOn(sim, 'send');
  await board.set({ 'input.enc4_cw': 3 });
  expect(sent).not.toHaveBeenCalled();
  board.close();
});
