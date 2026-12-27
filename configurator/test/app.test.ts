import { expect, test, vi } from 'vitest';
import { App } from '../src/app';

vi.stubGlobal('location', { hostname: 'example.org', host: 'example.org' });

async function started() {
  const app = new App();
  await app.start();
  const settle = () => new Promise((r) => { setTimeout(r, 80); });
  await settle();
  return { app, settle, onBoard: () => app.board!.readAll() };
}

test('an edit reaches the board and the profile; undo takes both back', async () => {
  const { app, settle, onBoard } = await started();
  const before = app.values['steer.range_deg'];
  app.set({ 'steer.range_deg': 420 });
  await settle();
  expect((await onBoard())['steer.range_deg']).toBe(420);
  expect(app.profile.values['steer.range_deg']).toBe(420);
  app.undo();
  await settle();
  expect((await onBoard())['steer.range_deg']).toBe(before);
  expect(app.profile.values['steer.range_deg']).toBe(before);
  app.redo();
  expect(app.values['steer.range_deg']).toBe(420);
  app.board!.close();
});

test('undo and redo never enable the motor or raise the torque limit', async () => {
  const { app, settle, onBoard } = await started();
  app.set({ 'motor.enable': 0 });
  app.set({ 'ffb.torque_limit_nm': 1 });
  await settle();
  app.undo();
  app.undo();
  await settle();
  expect(await onBoard()).toMatchObject({ 'motor.enable': 0, 'ffb.torque_limit_nm': 1 });
  app.board!.close();
});

test('changing profile changes the board, not its hardware settings', async () => {
  const { app, settle, onBoard } = await started();
  app.set({ 'ffb.torque_limit_nm': 1.5 });
  app.setConfig({ active: app.config.profiles.find((p) => p.name === 'Formula')!.id }, 'active');
  await settle();
  expect(await onBoard()).toMatchObject({ 'steer.range_deg': 360, 'brake.max_force_kg': 55, 'ffb.torque_limit_nm': 1.5 });
  app.board!.close();
});

test('a refused change goes back to what the board has', async () => {
  const { app, settle } = await started();
  app.set({ 'motor.pole_pairs': 9 });
  await settle();
  expect(app.values['motor.pole_pairs']).toBe(15);
  expect(app.notice?.bad).toBe(true);
  app.board!.close();
});
