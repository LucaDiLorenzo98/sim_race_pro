import { BoardState, Compound, type Live, type Telemetry } from '../device/protocol';
import type { Values } from '../device/board';
import layout from '../assets/display/layout.json';

// The 5" display. Layout and pictures are copies of firmware-v2/display, and the
// rules here are those of firmware-v2/core/dash.cpp: change them there first.

export const DASH = { width: layout.width, height: layout.height };
export const PAGES = ['Gara', 'Vettura', 'Pedali', 'Forza'];
export const LED_COUNT = 14;

/** Which rev lights are on, as rev_lights() in the firmware. */
export function revLights(t: Telemetry | null, start: number, blink: number, now: number): boolean[] {
  const lights = (on: (i: number) => boolean) => Array.from({ length: LED_COUNT }, (_, i) => on(i));
  if (!t || t.rpmMax <= 0 || t.paused) return lights(() => false);
  if (t.limiter) return lights((i) => (i < LED_COUNT / 2) === (Math.floor(now / 250) % 2 === 0));
  const rev = t.rpm / t.rpmMax;
  if (rev >= blink) return lights(() => Math.floor(now / 60) % 2 === 0);
  const lit = rev < start ? 0 : 1 + ((rev - start) / Math.max(blink - start, 0.01)) * LED_COUNT;
  return lights((i) => lit >= i + 1);
}
export const ledColor = (i: number) => (i < 6 ? '#27c24c' : i < 10 ? '#ffc21a' : '#ff2b2b');
export const gearText = (g: number) => (g < 0 ? 'R' : g === 0 ? 'N' : String(g));

type Ink = keyof typeof layout.inks;
type Look = [ink: Ink, text: string];
const NONE: Look = ['Dim', '-'];

export function lapTime(ms: number, tenths = false): string {
  const s = Math.floor(ms / 1000), rest = Math.floor(ms % 1000);
  return `${Math.floor(s / 60)}:${String(s % 60).padStart(2, '0')}.${tenths ? Math.floor(rest / 100) : String(rest).padStart(3, '0')}`;
}
const signed = (v: number, ink: Ink): Look => [ink, `${v < 0 ? '-' : '+'}${Math.abs(v).toFixed(2)}`];
const FAULTS = ['24V BASSI', '24V ALTI', 'CORRENTE', 'DRIVER', 'CALDO', 'ENCODER', 'VELOCITA', 'BLOCCATO', 'CALIBRAZ.', 'RITARDO', 'MEMORIA'];
const STATES: Record<number, Look> = {
  [BoardState.Boot]: ['Dim', 'AVVIO'], [BoardState.Disabled]: ['Yellow', 'SPENTO'], [BoardState.Calibrating]: ['OnYellow', 'CALIBRA'],
  [BoardState.Aligning]: ['OnYellow', 'ALLINEA'], [BoardState.Active]: ['OnGreen', 'ATTIVO'], [BoardState.Fault]: ['OnRed', 'ERRORE'],
};
const TYRES: Record<number, Look> = {
  [Compound.Soft]: ['Red', 'S'], [Compound.Medium]: ['Yellow', 'M'], [Compound.Hard]: ['White', 'H'], [Compound.Intermediate]: ['Green', 'I'], [Compound.Wet]: ['OnBlue', 'W'],
};

/** What a field shows: its colours and its text. `popup`: the force has just been changed. */
export function describe(id: string, t: Telemetry | null, live: Live | null, v: Values, popup = false): Look {
  const optional = (x: number | undefined, digits = 0): Look => (x ? ['White', x.toFixed(digits)] : NONE);
  const lap = (ms: number | undefined, ink: Ink, tenths = false): Look => (!ms ? ['Dim', '-:--.---'] : ms >= 6e6 ? NONE : [ink, lapTime(ms, tenths)]);
  const tyre = (c: number | undefined): Look => (!c ? NONE : [c < 75 ? 'OnBlue' : c <= 105 ? 'OnGreen' : 'OnRed', c.toFixed(0)]);
  const aid = (works: boolean | undefined, level: number | undefined): Look => (level ? [works ? 'OnGreen' : 'White', String(level)] : works ? ['OnGreen', 'ON'] : NONE);
  const axis = (i: number): Look => ['White', String(Math.floor((live?.out[i] ?? 0) * 100))];
  const gain = Math.round(live?.gainPct ?? 100), faults = live?.faults ?? 0, state = live?.state ?? BoardState.Boot;
  switch (id) {
    case 'LapTime': return lap(t?.lapMs, 'Green', true);
    case 'Last': return lap(t?.lastMs, 'White');
    case 'Best': return lap(t?.bestMs, 'Purple');
    case 'Laps': return !t?.lap ? NONE : ['Green', t.laps ? `${t.lap} : ${t.laps}` : String(t.lap)];
    case 'Delta': return !t?.deltaMs ? ['Dim', '-.--'] : signed(Math.trunc(t.deltaMs / 10) / 100, t.deltaMs < 0 ? 'Green' : 'Yellow');
    case 'Speed': return t ? ['White', String(Math.round(t.speed))] : NONE;
    case 'Rpm': return t ? ['White', String(Math.floor(t.rpm / 10) * 10)] : NONE;
    case 'BrakeBias': return optional(t?.brakeBias, 1);
    case 'Soc': return t?.ers ? ['White', String(Math.round(t.battery * 100))] : NONE;
    case 'Position': return optional(t?.position);
    case 'TyreFL': return tyre(t?.tyres[0]);
    case 'TyreFR': return tyre(t?.tyres[1]);
    case 'TyreRL': return tyre(t?.tyres[2]);
    case 'TyreRR': return tyre(t?.tyres[3]);
    case 'Gear': case 'GearSmall': return t ? ['White', gearText(t.gear)] : NONE;
    case 'Mode':
      if (faults) return ['OnRed', 'ERRORE'];
      if (popup) return ['OnYellow', `FFB ${gain}%`];
      if (!t) return ['Dim', 'ATTESA'];
      if (t.paused) return ['Dim', 'PAUSA'];
      if (t.limiter) return ['OnYellow', 'PIT'];
      if (state !== BoardState.Active) return ['Yellow', 'FFB OFF'];
      return t.boost ? ['OnGreen', 'BOOST'] : ['White', 'RACE'];
    case 'Compound': return TYRES[t?.compound ?? 0] ?? NONE;
    case 'Drs': return t?.drs ? ['OnGreen', 'OPEN'] : NONE;
    case 'Fuel': return optional(t?.fuel, 1);
    case 'FuelLaps': return optional(t?.fuelLaps, 1);
    case 'Gain': return ['White', String(gain)];
    case 'Torque': case 'TorqueHuge': return ['White', Math.abs(live?.torque ?? 0).toFixed(1)];
    case 'Tc': return aid(t?.tc, t?.tcLevel);
    case 'Abs': return aid(t?.abs, t?.absLevel);
    case 'LatG': return t ? signed(t.latG, 'White') : NONE;
    case 'Throttle': return axis(0);
    case 'Brake': return axis(1);
    case 'Clutch': return axis(2);
    case 'Angle': return ['White', (Math.round(live?.angle ?? 0) + 0).toFixed(0)];
    case 'State': return STATES[state] ?? NONE;
    case 'Fault': return !faults ? ['Green', 'OK'] : ['OnRed', FAULTS.find((_, i) => faults & (1 << i)) ?? 'ERRORE'];
    case 'Limit': return ['White', v['ffb.torque_limit_nm'].toFixed(1)];
    case 'Range': return ['White', v['steer.range_deg'].toFixed(0)];
    default: return NONE;
  }
}

/** The lit part of a bar, from and to 0..1 along it. */
export function barSpan(id: string, t: Telemetry | null, live: Live | null, v: Values): [number, number] {
  const middle = (x: number): [number, number] => { const k = 0.5 + Math.min(1, Math.max(-1, x)) / 2; return [Math.min(0.5, k), Math.max(0.5, k)]; };
  switch (id) {
    case 'Battery': return [0, t?.ers ? t.battery : 0];
    case 'Mguk': return middle(t?.ers ? t.mguk : 0);
    case 'Revs': return [0, t && t.rpmMax > 0 ? t.rpm / t.rpmMax : 0];
    case 'Throttle': return [0, live?.out[0] ?? 0];
    case 'Brake': return [0, live?.out[1] ?? 0];
    case 'Clutch': return [0, live?.out[2] ?? 0];
    case 'Steer': return middle((live?.angle ?? 0) / (v['steer.range_deg'] / 2));
    case 'Torque': return middle(v['ffb.torque_limit_nm'] > 0 ? (live?.torque ?? 0) / v['ffb.torque_limit_nm'] : 0);
    default: return [0, 0];
  }
}

const files = import.meta.glob<string>('../assets/display/*.png', { eager: true, query: '?inline', import: 'default' });
const images = new Map<number, HTMLImageElement>();
function picture(n: number): HTMLImageElement | null {
  let image = images.get(n);
  if (!image) {
    images.set(n, (image = new Image()));
    image.src = files[`../assets/display/${layout.pictures[n]}`];
  }
  return image.complete && image.naturalWidth ? image : null;
}

/** Height of the capitals of Saira Semi Condensed, in parts of the font size. */
const CAPITAL = 0.688;
const popup = { gain: -1, until: 0 };

/** Draws the display as it will look for the page the board shows. */
export function drawDash(ctx: CanvasRenderingContext2D, t: Telemetry | null, live: Live | null, v: Values, pageNumber: number) {
  const n = layout.pages[pageNumber] ? pageNumber : 0, page = layout.pages[n], now = performance.now();
  const off = picture(n * 2), on = picture(n * 2 + 1);
  ctx.fillStyle = '#000';
  ctx.fillRect(0, 0, DASH.width, DASH.height);
  if (!off || !on) return;
  ctx.drawImage(off, 0, 0);

  const gain = Math.round(live?.gainPct ?? popup.gain);
  if (gain !== popup.gain) { popup.until = popup.gain < 0 ? 0 : now + 1500; popup.gain = gain; }

  for (const b of page.bars) {
    const [x, y, w, h] = b.cell, [from, to] = barSpan(b.id, t, live, v).map((k) => Math.floor(Math.min(1, Math.max(0, k)) * b.segments + 0.5));
    if (to <= from) continue;
    const up = b.direction === 'up', long = up ? h : w;
    const a = Math.floor((from * long) / b.segments), z = Math.floor((to * long) / b.segments);
    const part: [number, number, number, number] = up ? [x, y + h - z, w, z - a] : [x + a, y, z - a, h];
    ctx.drawImage(on, ...part, ...part);
  }
  ctx.textAlign = 'center';
  for (const field of page.texts) {
    const [ink, text] = describe(field.id, t, live, v, now < popup.until);
    const [x, y, w, h] = field.box, color = layout.inks[ink], font = layout.fonts[field.font as keyof typeof layout.fonts];
    if (ink.startsWith('On')) { ctx.fillStyle = color.background; ctx.fillRect(x, y, w, h); }
    ctx.fillStyle = color.text;
    ctx.font = `${font.weight} ${font.cap_height / CAPITAL}px "${layout.font}", "Saira Variable", sans-serif`;
    // Digits all take the width of the widest, so that running numbers stay still.
    const digit = Math.max(...Array.from('0123456789', (c) => ctx.measureText(c).width));
    const wide = (c: string) => (c >= '0' && c <= '9' ? digit : ctx.measureText(c).width);
    const length = (s: string) => Array.from(s).reduce((sum, c) => sum + wide(c), 0);
    // A value from the game that does not fit is nonsense.
    const shown = length(text) <= w + 1 ? text : '-';
    let at = x + (w - length(shown)) / 2;
    for (const c of shown) { ctx.fillText(c, at + wide(c) / 2, y + (h + font.cap_height) / 2); at += wide(c); }
  }
}
