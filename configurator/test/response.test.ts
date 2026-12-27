import { expect, test } from 'vitest';
import { curveAt, pedalOutput, shape, steerOutput, type PedalSetup } from '../src/device/response';

const pedal: PedalSetup = { rawMin: 1000, rawMax: 3000, low: 0, high: 0, curve: [0, 0.25, 0.5, 0.75, 1], force: false, maxKg: 40, countsPerKg: 100 };

test('curve joins its five points', () => {
  const c = [0, 0.1, 0.3, 0.6, 1];
  expect([0, 0.25, 0.5, 0.75, 1].map((x) => curveAt(c, x))).toEqual(c);
  expect(curveAt(c, 0.125)).toBeCloseTo(0.05);
  expect(curveAt(c, 2)).toBe(1);
});
test('dead zones hold 0 and 1', () => {
  const p = { low: 0.1, high: 0.2, curve: pedal.curve };
  expect(shape(0.1, p)).toBe(0);
  expect(shape(0.8, p)).toBeCloseTo(1);
  expect(shape(0.45, p)).toBeCloseTo(0.5);
});
test('pedal output, straight, inverted and by force', () => {
  expect(pedalOutput(2000, pedal)).toBeCloseTo(0.5);
  expect(pedalOutput(2000, { ...pedal, rawMin: 3000, rawMax: 1000 })).toBeCloseTo(0.5);
  expect(pedalOutput(2500, { ...pedal, rawMin: 3000, rawMax: 1000 })).toBeCloseTo(0.25);
  expect(pedalOutput(1000 + 20 * 100, { ...pedal, force: true })).toBeCloseTo(0.5);
  expect(pedalOutput(5, { ...pedal, rawMax: 1000 })).toBe(0);
});
test('steering reaches full at half the range and keeps its sign', () => {
  expect(steerOutput(450, 900, 1.5)).toBe(1);
  expect(steerOutput(-2000, 900, 1)).toBe(-1);
  expect(steerOutput(-225, 900, 2)).toBeCloseTo(-0.25);
});
