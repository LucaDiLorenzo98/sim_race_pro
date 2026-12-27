import type { Live, Telemetry } from '../device/protocol';
import type { Values } from '../device/board';

export const DASH = { width: 800, height: 480 };
export const PAGES = ['Gara', 'Vettura', 'Pedali', 'Forza'];
export const LED_COUNT = 14;

/** How many rev lights are on; -1 when they all blink. */
export function revLights(rpm: number, rpmMax: number, start: number, blink: number): number {
  if (rpmMax <= 0) return 0;
  const x = rpm / rpmMax;
  if (x >= blink) return -1;
  if (x < start || blink <= start) return 0;
  return Math.min(LED_COUNT, 1 + Math.floor(((x - start) / (blink - start)) * LED_COUNT));
}
export const ledColor = (i: number) => (i < 6 ? '#27c24c' : i < 10 ? '#ffc21a' : '#ff2b2b');
export const gearText = (g: number) => (g < 0 ? 'R' : g === 0 ? 'N' : String(g));

/** Draws the 5" screen as it will look for the page the board shows. */
export function drawDash(ctx: CanvasRenderingContext2D, t: Telemetry | null, live: Live | null, v: Values, page: number) {
  const { width: W, height: H } = DASH;
  const font = (px: number, weight = 700) => { ctx.font = `${weight} ${px}px "Saira Variable", sans-serif`; };
  const put = (s: string, x: number, y: number, px: number, color = '#fff', align: CanvasTextAlign = 'center', weight = 700) => {
    font(px, weight); ctx.fillStyle = color; ctx.textAlign = align; ctx.fillText(s, x, y);
  };
  const bar = (x: number, y: number, w: number, h: number, k: number, color: string) => {
    ctx.fillStyle = '#26282b'; ctx.fillRect(x, y, w, h);
    ctx.fillStyle = color; ctx.fillRect(x, y + h * (1 - k), w, h * k);
  };
  ctx.fillStyle = '#08090a'; ctx.fillRect(0, 0, W, H);
  const rpm = t?.rpm ?? 0, rpmMax = t?.rpmMax ?? 0;
  const lit = revLights(rpm, rpmMax, v['leds.start'], v['leds.blink']);
  const blinkOn = Math.floor(performance.now() / 70) % 2 === 0;
  // Rev strip
  for (let i = 0; i < LED_COUNT; i++) {
    const on = lit < 0 ? blinkOn : i < lit;
    ctx.fillStyle = on ? (lit < 0 ? '#ff2b2b' : ledColor(i)) : '#1c1e20';
    ctx.fillRect(16 + (i * 770) / LED_COUNT, 16, 770 / LED_COUNT - 6, 26);
  }
  if (!t && page < 2) {
    put('In attesa di un gioco', W / 2, 200, 66, '#d9d9d6', 'center', 500);
    put(`${Math.round(live?.angle ?? 0)}°`, W / 2, 390, 170, '#fff');
    return;
  }
  if (page === 0) {
    put(gearText(t!.gear), W / 2, 350, 330, lit < 0 && blinkOn ? '#ff2b2b' : '#fff');
    put(String(Math.round(t!.speed)), 150, 210, 110); put('km/h', 150, 250, 30, '#a6a8ab', 'center', 500);
    put(String(rpm), 650, 210, 84); put('giri/min', 650, 250, 30, '#a6a8ab', 'center', 500);
    bar(40, 300, 34, 150, t!.brake, '#ff2b2b'); bar(84, 300, 34, 150, t!.throttle, '#27c24c');
    put('ABS', 590, 420, 48, t!.abs ? '#ffc21a' : '#3a3d40'); put('TC', 710, 420, 48, t!.tc ? '#ffc21a' : '#3a3d40');
    return;
  }
  if (page === 1) {
    const rows: [string, string][] = [
      ['Velocità', `${Math.round(t!.speed)} km/h`], ['Giri', `${rpm} / ${rpmMax}`], ['Marcia', gearText(t!.gear)],
      ['G laterale', t!.latG.toFixed(2)],
    ];
    rows.forEach(([a, b], i) => { put(a, 40, 140 + i * 95, 38, '#a6a8ab', 'left', 500); put(b, 760, 140 + i * 95, 52, '#fff', 'right'); });
    return;
  }
  if (page === 2) {
    ['Acceleratore', 'Freno', 'Frizione'].forEach((name, i) => {
      const k = live?.out[i] ?? 0;
      bar(90 + i * 240, 80, 140, 290, k, ['#27c24c', '#ff2b2b', '#3b8cff'][i]);
      put(`${Math.round(k * 100)}%`, 160 + i * 240, 420, 44); put(name, 160 + i * 240, 458, 28, '#a6a8ab', 'center', 500);
    });
    return;
  }
  const limit = v['ffb.torque_limit_nm'], torque = live?.torque ?? 0;
  put(`${Math.abs(torque).toFixed(1)} N·m`, W / 2, 190, 110);
  ctx.fillStyle = '#26282b'; ctx.fillRect(60, 230, 680, 50);
  const k = limit > 0 ? Math.max(-1, Math.min(1, torque / limit)) : 0;
  ctx.fillStyle = Math.abs(k) > 0.95 ? '#ff2b2b' : '#ffc21a'; ctx.fillRect(400, 230, 340 * k, 50);
  ctx.fillStyle = '#fff'; ctx.fillRect(398, 222, 4, 66);
  put(`Guadagno ${live?.gainPct ?? 100}%`, 60, 370, 44, '#d9d9d6', 'left', 500);
  put(`Limite ${limit.toFixed(1)} N·m`, 740, 370, 44, '#d9d9d6', 'right', 500);
  put(`Sterzo ${Math.round(live?.angle ?? 0)}° su ${Math.round(v['steer.range_deg'])}°`, W / 2, 440, 40, '#a6a8ab', 'center', 500);
}
