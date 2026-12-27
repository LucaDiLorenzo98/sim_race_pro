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
/** `split` colours the lower half, `ink` the drawing; empty means none and automatic. */
export interface ButtonLook { text: string; icon: string; color: string; split: string; ink: string }
/** A knob: the name on its plate, what it adjusts, its dial with a minus and a plus half, its cap. */
export interface KnobLook { text: string; what: string; dial: boolean; from: string; to: string; color: string }
export interface Looks { trim: string; grip: string; face: string; buttons: ButtonLook[]; knobs: KnobLook[]; pedals: Record<PedalId, PedalLook> }
export interface Profile { id: string; name: string; game: string; values: Partial<Values> }
export interface Config { version: 5; active: string; autoSwitch: boolean; profiles: Profile[]; looks: Looks }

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

const PLAIN: [string, string][] = [
  ['DRS', 'wing'], ['PIT', ''], ['RAD', 'radio'], ['LIM', 'limiter'], ['TLK', 'talk'], ['N', ''], ['FL', 'lights'], ['WIP', 'wiper'], ['1', 'minus'], ['BOX', 'wrench'], ['1', 'plus'],
];
const RACE = ['#1b3fae', '#f07a13', '#d42a1e', '#86d92f', '#f5d50a', '#23a549', '#6b3fb8', '#1ba3c6', '#1b3fae', '#f7f7f5', '#1b3fae'];
const YELLOW = '#f5d50a', RED = '#c43527', ORANGE = '#d96212';
/** Ready-made colours for buttons and knobs; names, symbols and functions stay. */
export const THEMES: Record<'race' | 'red', { name: string; buttons: Pick<ButtonLook, 'color' | 'split' | 'ink'>[]; knobs: Pick<KnobLook, 'from' | 'to' | 'color'>[] }> = {
  race: {
    name: 'Formula 1',
    buttons: RACE.map((color, i) => ({ color, split: i === 8 || i === 10 ? YELLOW : '', ink: i === 9 ? '#d42a1e' : '' })),
    knobs: [[YELLOW, '#6b3fb8', YELLOW], ['#f7f7f5', '#d42a1e', '#d42a1e'], ['#19c5d6', '#23a549', '#23a549'], ['#f07a13', YELLOW, '#f07a13']]
      .map(([from, to, color]) => ({ from, to, color })),
  },
  red: {
    name: 'Rosso e arancio',
    buttons: PLAIN.map((_, i) => ({ color: [0, 4, 9].includes(i) ? RED : ORANGE, split: '', ink: '' })),
    knobs: [RED, ORANGE, ORANGE, RED].map((color) => ({ from: '#f4f4f2', to: color, color })),
  },
};

export function withTheme(looks: Looks, theme: keyof typeof THEMES): Looks {
  const t = THEMES[theme];
  return { ...looks, buttons: looks.buttons.map((b, i) => ({ ...b, ...t.buttons[i] })), knobs: looks.knobs.map((k, i) => ({ ...k, ...t.knobs[i] })) };
}

export function defaultLooks(): Looks {
  const pedal = (style: FaceStyle): PedalLook =>
    ({ installed: true, style, width: FACES[style].width, height: FACES[style].height, offset: 0, color: '#8d8f92' });
  const knob = (text: string, what: string) => ({ text, what, dial: true });
  return {
    trim: '#33363b', grip: '#17181a', face: '#17181a',
    buttons: PLAIN.map(([text, icon], i) => ({ text, icon, ...THEMES.race.buttons[i] })),
    knobs: [knob('BBAL', 'Ripartizione freni'), knob('FFB', 'Forza del volante'), knob('TC', 'Controllo di trazione'), knob('ENG', 'Mappa motore')]
      .map((k, i) => ({ ...k, ...THEMES.race.knobs[i] })),
    pedals: { throttle: pedal('long'), brake: pedal('short'), clutch: pedal('short') },
  };
}

export function defaultConfig(): Config {
  const base = newProfile('Generale');
  const gt = newProfile('GT', 'ACC', { 'steer.range_deg': 720, 'ffb.damper': 0.08, 'brake.max_force_kg': 45 });
  const formula = newProfile('Formula', 'F1', { 'steer.range_deg': 360, 'ffb.gain': 1.1, 'brake.max_force_kg': 55, 'steer.linearity': 1.2 });
  const rally = newProfile('Rally', 'EA WRC', { 'steer.range_deg': 540, 'ffb.damper': 0.03, 'brake.max_force_kg': 30 });
  return { version: 5, active: base.id, autoSwitch: true, profiles: [base, gt, formula, rally], looks: defaultLooks() };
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
  const knobs = Array.isArray(x.knobs) ? x.knobs : [];
  const pedals = isObject(x.pedals) ? x.pedals : {};
  return {
    trim: color(x.trim, d.trim), grip: color(x.grip, d.grip), face: color(x.face, d.face),
    buttons: d.buttons.map((b, i) => {
      const s = isObject(buttons[i]) ? (buttons[i] as Record<string, unknown>) : {};
      return {
        text: typeof s.text === 'string' ? s.text.slice(0, 4) : b.text,
        icon: typeof s.icon === 'string' ? s.icon.slice(0, 20) : 'text' in s ? '' : b.icon,
        color: color(s.color, b.color), split: s.split === '' || 'text' in s ? color(s.split, '') : b.split, ink: s.ink === '' || 'text' in s ? color(s.ink, '') : b.ink,
      };
    }),
    knobs: d.knobs.map((k, i) => {
      const s = isObject(knobs[i]) ? (knobs[i] as Record<string, unknown>) : {};
      return {
        text: typeof s.text === 'string' ? s.text.slice(0, 5) : k.text, what: typeof s.what === 'string' ? s.what.slice(0, 40) : k.what,
        dial: typeof s.dial === 'boolean' ? s.dial : k.dial,
        from: color(s.from, k.from), to: color(s.to, k.to), color: color(s.color, k.color),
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

/** Version 1 had the buttons of another wheel. In version 2 a symbol replaced
 * the text; buttons never touched since then take today's look. */
function fromVersion2(buttons: unknown): unknown {
  if (!Array.isArray(buttons)) return null;
  const old = ['DRS', 'PIT', 'RAD', 'LIM', 'TLK', 'N', 'FL', 'WIP', '−', 'BOX', '+'];
  return buttons.map((b: unknown, i) => {
    if (!isObject(b)) return null;
    const plain = b.text === old[i] && b.color === THEMES.red.buttons[i]?.color && ['', 'minus', 'plus'].includes(b.icon as string);
    return plain ? null : { ...b, text: b.icon ? '' : b.text };
  });
}

/** Until version 4 a dial could have numbers, and faded from one colour to the
 * other: names stay, the colours are today's. */
const fromVersion4 = (knobs: unknown) => Array.isArray(knobs)
  ? knobs.map((k: unknown) => (isObject(k) ? { text: k.text, what: k.what, dial: k.scale !== 'none' } : null)) : null;

/** Accepts anything: a damaged or older file loses only what cannot be read. */
export function readConfig(file: unknown): Config {
  if (!isObject(file)) return defaultConfig();
  let x = file;
  if (isObject(x.looks) && x.version !== 5) {
    const { looks, version } = x as { looks: Record<string, unknown>; version: unknown };
    const buttons = version === 3 || version === 4 ? looks.buttons : version === 2 ? fromVersion2(looks.buttons) : null;
    // Until version 3 the panels were white; left alone, they follow the model.
    const trim = version !== 4 && looks.trim === '#f4f4f2' ? null : looks.trim;
    x = { ...x, looks: { ...looks, buttons, trim, knobs: fromVersion4(looks.knobs) } };
  }
  const seen = new Set<string>();
  const profiles = (Array.isArray(x.profiles) ? x.profiles : []).map(readProfile).filter((p): p is Profile => !!p)
    .map((p) => { if (seen.has(p.id)) p = { ...p, id: newId() }; seen.add(p.id); return p; });
  if (!profiles.length) return { ...defaultConfig(), looks: readLooks(x.looks) };
  return {
    version: 5, profiles, looks: readLooks(x.looks), autoSwitch: x.autoSwitch !== false,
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
