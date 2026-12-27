import { Compound, type Telemetry } from './device/protocol';

// A made-up lap, so the preview moves without a game or a wheel.
// time s, speed km/h, wheel degrees, throttle, brake
const LAP = [
  [0, 150, 0, 1, 0], [4, 232, 0, 1, 0], [4.4, 230, 0, 0, 1], [6.2, 98, 20, 0, 0.55], [7.2, 82, 118, 0.1, 0.1], [8.6, 90, 104, 0.45, 0],
  [10, 128, 20, 1, 0], [12.6, 186, -8, 1, 0], [13, 184, -20, 0, 0.7], [14, 142, -84, 0.25, 0], [15.2, 148, -76, 0.7, 0], [16, 160, 30, 0.8, 0],
  [17, 158, 78, 0.6, 0], [18.2, 172, 34, 1, 0], [21.6, 238, 0, 1, 0], [22, 236, 0, 0, 1], [24, 74, -30, 0, 0.6], [25.2, 58, -196, 0.1, 0.05],
  [26.8, 66, -170, 0.5, 0], [28.4, 112, -30, 1, 0], [30, 150, 0, 1, 0],
];
const LAP_MS = 83000, BEST_MS = 82917;
const GEARS = [0, 62, 98, 136, 176, 216, 262];
const RPM_MAX = 8500;

export interface DemoMoment { telemetry: Telemetry; steerDeg: number; feet: number[] }

export function demoLap(seconds: number, range: number): DemoMoment {
  const t = ((seconds % 30) + 30) % 30;
  const i = Math.max(1, LAP.findIndex((k) => k[0] >= t));
  const a = LAP[i - 1], b = LAP[i], x = (t - a[0]) / (b[0] - a[0]), k = x * x * (3 - 2 * x);
  const at = (n: number) => a[n] + (b[n] - a[n]) * k;
  const speed = at(1), throttle = at(3), brake = at(4), steer = at(2) * Math.min(1, range / 450);
  const gear = Math.max(1, GEARS.findIndex((g) => g > speed));
  // The 30 seconds stand for a whole lap on the display's clock.
  const lap = Math.floor(seconds / 30), pushing = throttle > 0.9 && speed < 225;
  const low = GEARS[gear - 1] * 0.55, rpm = 3200 + ((speed - low) / (GEARS[gear] - low)) * (RPM_MAX - 3300);
  return {
    steerDeg: steer, feet: [throttle, brake * 0.72, 0, 0],
    telemetry: {
      game: 'Giro di prova', paused: false, rpm: Math.round(rpm), rpmMax: RPM_MAX, gear, speed, throttle, brake,
      latG: (-at(2) / 120) * Math.min(2.2, (speed / 110) ** 2 * 1.6), abs: brake > 0.85, tc: throttle > 0.4 && Math.abs(at(2)) > 90,
      limiter: false, drs: speed > 200 && throttle > 0.9, ers: true, boost: t > 1 && t < 4,
      battery: 0.62 + 0.2 * Math.sin((t / 30) * Math.PI * 2 + 2), mguk: brake > 0.05 ? -Math.min(1, brake * 1.3) : pushing ? 0.8 : throttle * 0.3,
      compound: Compound.Medium, position: 3, lap: 5 + (lap % 14), laps: 18,
      lapMs: Math.round((t / 30) * LAP_MS), lastMs: 83456, bestMs: BEST_MS, deltaMs: Math.round(260 * Math.sin((t / 30) * Math.PI * 3)),
      fuel: 41.2 - t * 0.05, fuelLaps: 14.6 - t / 30, tcLevel: 4, absLevel: 3, brakeBias: 56,
      tyres: [88, 91, 94, 97].map((c, i) => Math.round(c + 12 * Math.sin(t / 4 + i))),
    },
  };
}
