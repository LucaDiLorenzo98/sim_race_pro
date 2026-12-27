import { PARAMS, PARAM_KEYS, type ParamKey } from './device/params';
import { defaults, legal, type Values } from './device/board';

// What this program keeps on the PC: profiles, and how the rig looks. Settings
// of the hardware itself (sensor limits, motor, inversions) live on the board.

export const GAMES = [
  'Assetto Corsa', 'ACC', 'iRacing', 'AMS2', 'RaceRoom', 'rFactor 2', 'F1', 'Forza', 'EA WRC', 'DiRT Rally', 'GRID Autosport',
  'ETS2/ATS', 'BeamNG',
] as const; // the names the telemetry host reports

export type PedalId = 'throttle' | 'brake' | 'clutch';
export const PEDALS: PedalId[] = ['throttle', 'brake', 'clutch'];

export const FACES = {
  long: { name: 'Lunga', width: 40, height: 130 },
  long_drilled: { name: 'Lunga forata', width: 40, height: 130 },
  long_wide: { name: 'Lunga larga', width: 55, height: 130 },
  short: { name: 'Corta', width: 40, height: 100 },
  short_drilled: { name: 'Corta forata', width: 40, height: 100 },
  short_wide: { name: 'Corta larga', width: 60, height: 100 },
  ribbed: { name: 'Piatta a righe', width: 46, height: 110 },
  drilled: { name: 'Piatta forata', width: 50, height: 95 },
  rally: { name: 'Piatta rally', width: 64, height: 80 },
} as const;
export type FaceStyle = keyof typeof FACES;

export interface PedalLook { installed: boolean; style: FaceStyle; width: number; height: number; offset: number; color: string }
export interface ButtonLook { text: string; icon: string; color: string }
export interface Looks { trim: string; grip: string; face: string; buttons: ButtonLook[]; pedals: Record<PedalId, PedalLook> }
export interface Profile { id: string; name: string; game: string; values: Partial<Values> }
export interface Config { version: 2; active: string; autoSwitch: boolean; profiles: Profile[]; looks: Looks }

export const PEDAL_LIMITS = { width: [30, 90], height: [60, 160], offset: [-30, 30] } as const;
/** How far a face can move before a screw comes too near its edge. */
export const maxOffset = (height: number) => Math.min(PEDAL_LIMITS.offset[1], Math.floor(height / 2) - 14);
export const BUTTON_COUNT = 11;

/** Settings that belong to a way of driving; the rest describe the hardware. */
export function inProfile(key: ParamKey): boolean {
  if (/^(steer\.(range_deg|linearity)|leds\.(start|blink)|display\.page)$/.test(key)) return true;
  if (key.startsWith('ffb.')) return !/torque_limit_nm|invert|slew_nm_s|game_timeout_ms/.test(key);
  if (key.startsWith('input.')) return PARAMS[key].id < 0x440;
  return /\.(deadzone_low|deadzone_high|curve_\d+|max_force_kg|vibration)$/.test(key);
}
export const PROFILE_KEYS = PARAM_KEYS.filter(inProfile);

const pick = (v: Partial<Values>) =>
  Object.fromEntries(PROFILE_KEYS.map((k) => [k, legal(k, v[k] ?? PARAMS[k].def)])) as Partial<Values>;

let lastId = 0;
export const newId = () => `p${Date.now().toString(36)}${(lastId++).toString(36)}`;
export const newProfile = (name: string, game = '', values: Partial<Values> = {}): Profile =>
  ({ id: newId(), name, game, values: pick({ ...defaults(), ...values }) });

export function defaultLooks(): Looks {
  const pedal = (style: FaceStyle): PedalLook =>
    ({ installed: true, style, width: FACES[style].width, height: FACES[style].height, offset: 0, color: '#8d8f92' });
  const texts = ['DRS', 'PIT', 'RAD', 'LIM', 'TLK', 'N', 'FL', 'WIP', '−', 'BOX', '+'];
  return {
    trim: '#f4f4f2', grip: '#17181a', face: '#17181a',
    buttons: texts.map((text) => ({ text, icon: { '−': 'minus', '+': 'plus' }[text] ?? '', color: ['DRS', 'TLK', 'BOX'].includes(text) ? '#c43527' : '#d96212' })),
    pedals: { throttle: pedal('long'), brake: pedal('short'), clutch: pedal('short') },
  };
}

export function defaultConfig(): Config {
  const base = newProfile('Generale');
  const gt = newProfile('GT', 'ACC', { 'steer.range_deg': 720, 'ffb.damper': 0.08, 'brake.max_force_kg': 45 });
  const formula = newProfile('Formula', 'F1', { 'steer.range_deg': 360, 'ffb.gain': 1.1, 'brake.max_force_kg': 55, 'steer.linearity': 1.2 });
  const rally = newProfile('Rally', 'EA WRC', { 'steer.range_deg': 540, 'ffb.damper': 0.03, 'brake.max_force_kg': 30 });
  return { version: 2, active: base.id, autoSwitch: true, profiles: [base, gt, formula, rally], looks: defaultLooks() };
}

const isObject = (x: unknown): x is Record<string, unknown> => typeof x === 'object' && x !== null && !Array.isArray(x);
const text = (x: unknown, max: number, fallback: string) => (typeof x === 'string' && x.trim() ? x.slice(0, max) : fallback);
const color = (x: unknown, fallback: string) => (typeof x === 'string' && /^#[0-9a-f]{6}$/i.test(x) ? x : fallback);
const within = (x: unknown, [lo, hi]: readonly [number, number], fallback: number) =>
  typeof x === 'number' && Number.isFinite(x) ? Math.min(hi, Math.max(lo, Math.round(x))) : fallback;

export function readProfile(x: unknown): Profile | null {
  if (!isObject(x) || !isObject(x.values)) return null;
  const values = Object.fromEntries(Object.entries(x.values).filter(([, v]) => typeof v === 'number')) as Partial<Values>;
  return {
    id: text(x.id, 40, newId()), name: text(x.name, 40, 'Senza nome'),
    game: (GAMES as readonly string[]).includes(x.game as string) ? (x.game as string) : '', values: pick(values),
  };
}

export function readLooks(x: unknown): Looks {
  const d = defaultLooks();
  if (!isObject(x)) return d;
  const buttons = Array.isArray(x.buttons) ? x.buttons : [];
  const pedals = isObject(x.pedals) ? x.pedals : {};
  return {
    trim: color(x.trim, d.trim), grip: color(x.grip, d.grip), face: color(x.face, d.face),
    buttons: d.buttons.map((b, i) => {
      const s = isObject(buttons[i]) ? (buttons[i] as Record<string, unknown>) : {};
      return {
        text: typeof s.text === 'string' ? s.text.slice(0, 4) : b.text,
        icon: typeof s.icon === 'string' ? s.icon.slice(0, 20) : 'text' in s ? '' : b.icon, color: color(s.color, b.color),
      };
    }),
    pedals: Object.fromEntries(PEDALS.map((id) => {
      const s = isObject(pedals[id]) ? (pedals[id] as Record<string, unknown>) : {};
      const p = d.pedals[id];
      const style = typeof s.style === 'string' && s.style in FACES ? (s.style as FaceStyle) : p.style;
      const height = within(s.height, PEDAL_LIMITS.height, FACES[style].height), reach = maxOffset(height);
      return [id, {
        installed: typeof s.installed === 'boolean' ? s.installed : p.installed, style,
        width: within(s.width, PEDAL_LIMITS.width, FACES[style].width),
        height, offset: within(s.offset, [-reach, reach], 0), color: color(s.color, p.color),
      }];
    })) as Record<PedalId, PedalLook>,
  };
}

/** Accepts anything: a damaged or older file loses only what cannot be read. */
export function readConfig(file: unknown): Config {
  if (!isObject(file)) return defaultConfig();
  let x = file;
  // Version 1 had the buttons of the old wheel, in other places.
  if (x.version !== 2 && isObject(x.looks)) x = { ...x, looks: { ...x.looks, buttons: null } };
  const seen = new Set<string>();
  const profiles = (Array.isArray(x.profiles) ? x.profiles : []).map(readProfile).filter((p): p is Profile => !!p)
    .map((p) => { if (seen.has(p.id)) p = { ...p, id: newId() }; seen.add(p.id); return p; });
  if (!profiles.length) return { ...defaultConfig(), looks: readLooks(x.looks) };
  return {
    version: 2, profiles, looks: readLooks(x.looks), autoSwitch: x.autoSwitch !== false,
    active: profiles.some((p) => p.id === x.active) ? (x.active as string) : profiles[0].id,
  };
}

export const activeProfile = (c: Config) => c.profiles.find((p) => p.id === c.active) ?? c.profiles[0];

/** The profile a running game asks for, or null to stay where we are. */
export function profileFor(c: Config, game: string): Profile | null {
  if (!c.autoSwitch || !game) return null;
  if (activeProfile(c).game === game) return null;
  return c.profiles.find((p) => p.game === game) ?? null;
}
