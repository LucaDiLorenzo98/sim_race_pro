import { expect, test } from 'vitest';
import { demoLap } from '../src/demo';
import { defaults } from '../src/device/board';
import layout from '../src/assets/display/layout.json';
import { LED_COUNT, barSpan, describe as field, lapTime, revLights } from '../src/scene/dash';

const t = { ...demoLap(3, 900).telemetry, rpm: 6000, rpmMax: 10000 }, v = defaults();

test('every field and bar of the display has a value', () => {
  for (const page of layout.pages) {
    for (const f of page.texts) { const [ink, text] = field(f.id, t, null, v); expect(layout.inks).toHaveProperty(ink); expect(text, f.id).toMatch(/^[-+:.%A-Z0-9 ]+$/); }
    for (const b of page.bars) for (const k of barSpan(b.id, t, null, v)) expect(k >= 0 && k <= 1, b.id).toBe(true);
  }
  expect(field('Speed', { ...t, speed: 287.4 }, null, v)).toEqual(['White', '287']);
});

test('without a game, or without that number, fields show a dash', () => {
  for (const id of ['Speed', 'Fuel', 'Position', 'TyreFL', 'Soc', 'Compound', 'Tc', 'Laps', 'Gear']) expect(field(id, null, null, v)).toEqual(['Dim', '-']);
  expect(field('Best', { ...t, bestMs: 0 }, null, v)).toEqual(['Dim', '-:--.---']);
  expect(field('Mode', null, null, v)[1]).toBe('ATTESA');
});

test('times and gaps read as on the display', () => {
  expect([lapTime(82917), lapTime(58449, true), lapTime(600005)]).toEqual(['1:22.917', '0:58.4', '10:00.005']);
  expect(field('Delta', { ...t, deltaMs: -250 }, null, v)).toEqual(['Green', '-0.25']);
  expect(field('Delta', { ...t, deltaMs: 180 }, null, v)).toEqual(['Yellow', '+0.18']);
});

test('rev lights fill from the first light to the blink', () => {
  const lit = (rpm: number, now = 0, more = {}) => revLights({ ...t, rpm, ...more }, 0.7, 0.97, now).filter(Boolean).length;
  expect([lit(6900), lit(7000), lit(9690)]).toEqual([0, 1, LED_COUNT]);
  expect([lit(9800, 0), lit(9800, 60)]).toEqual([LED_COUNT, 0]);
  expect(revLights({ ...t, limiter: true }, 0.7, 0.97, 0)).toEqual(Array.from({ length: LED_COUNT }, (_, i) => i < 7));
  expect(lit(9000, 0, { paused: true })).toBe(0);
});
