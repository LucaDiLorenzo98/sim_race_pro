// The maths the firmware applies to pedals and steering, repeated here for the
// graphs and for the simulated board.

export interface PedalSetup {
  rawMin: number; rawMax: number;
  low: number; high: number;       // dead zones, fraction of travel
  curve: number[];                 // output at 0, 25, 50, 75, 100 %
  force: boolean;                  // load cell: full travel is maxKg
  maxKg: number; countsPerKg: number;
}

const clamp01 = (x: number) => Math.min(1, Math.max(0, x));

export function curveAt(curve: number[], x: number): number {
  const at = clamp01(x) * 4;
  const i = Math.min(3, Math.floor(at));
  return curve[i] + (curve[i + 1] - curve[i]) * (at - i);
}

/** Travel after the dead zones, then through the curve. */
export function shape(travel: number, p: Pick<PedalSetup, 'low' | 'high' | 'curve'>): number {
  const span = 1 - p.low - p.high;
  return clamp01(curveAt(p.curve, span > 0 ? (travel - p.low) / span : travel >= 1 - p.high ? 1 : 0));
}

/** Raw sensor value to travel 0..1. rawMin > rawMax means an inverted sensor. */
export function travelOf(raw: number, p: PedalSetup): number {
  const full = p.force ? p.rawMin + p.maxKg * p.countsPerKg : p.rawMax;
  return full === p.rawMin ? 0 : clamp01((raw - p.rawMin) / (full - p.rawMin));
}

export const pedalOutput = (raw: number, p: PedalSetup) => shape(travelOf(raw, p), p);

/** Steering sent to the game, -1..1, from the wheel angle. */
export function steerOutput(angle: number, rangeDeg: number, linearity: number): number {
  const x = Math.max(-1, Math.min(1, angle / (rangeDeg / 2)));
  return Math.sign(x) * Math.abs(x) ** linearity;
}
