import { useEffect, useReducer, useRef } from 'preact/hooks';
import { Board, defaults, entryGroups, legal, type Values } from './device/board';
import { PARAMS, type ParamKey } from './device/params';
import { BoardAction, Cmd, LiveFlag, encodeEntries, encodeFrame, type Live, type Telemetry } from './device/protocol';
import { SimulatedBoard } from './device/simulated';
import { activeProfile, inProfile, profileFor, readConfig, type Config, type Looks, type Profile } from './config';
import { demoLap } from './demo';
import { Host } from './host';

export type Tab = 'wheel' | 'force' | 'pedals' | 'screen' | 'profiles' | 'board';
interface Snapshot { config: Config; values: Values }

const CONFIG_KEY = 'srp2.config', FLASH_KEY = 'srp2.simulated-board';
const read = (key: string): unknown => { try { return JSON.parse(localStorage.getItem(key) ?? 'null'); } catch { return null; } };
const write = (key: string, value: unknown) => { try { localStorage.setItem(key, JSON.stringify(value)); } catch { /* private window: nothing to keep it in */ } };

/** The state of the whole program and everything that changes it. */
export class App {
  config = readConfig(null);
  /** Every setting in force on the board, the active profile's included. */
  values: Values = defaults();
  live: Live | null = null;
  telemetry: Telemetry | null = null;
  simulated = true;
  connecting = false;
  board: Board | null = null;
  tab: Tab = 'wheel';
  input = 'btn1';
  pedal: 'throttle' | 'brake' | 'clutch' = 'brake';
  demo = true;
  notice: { text: string; bad: boolean } | null = null;
  vibrationTest = -1;

  private sim: SimulatedBoard | null = null;
  private host: Host | null = null;
  private undoStack: Snapshot[] = [];
  private redoStack: Snapshot[] = [];
  private lastEdit = { what: '', at: 0 };
  private queued: Partial<Values> = {};
  private flushTimer: ReturnType<typeof setTimeout> | null = null;
  private saveTimer: ReturnType<typeof setTimeout> | null = null;
  private noticeTimer: ReturnType<typeof setTimeout> | null = null;
  private listeners = new Set<() => void>();
  private startedAt = performance.now();

  subscribe(f: () => void) { this.listeners.add(f); return () => { this.listeners.delete(f); }; }
  changed() { for (const f of [...this.listeners]) f(); }

  get profile() { return activeProfile(this.config); }
  get unsaved() { return !!this.live && (this.live.flags & LiveFlag.Unsaved) !== 0; }
  /** A real wheel in a running game: no moment to cut the motor. */
  get driving() { return !this.simulated && !!this.telemetry && !this.telemetry.paused; }
  get canUndo() { return this.undoStack.length > 0; }
  get canRedo() { return this.redoStack.length > 0; }

  async start() {
    this.config = readConfig(read(CONFIG_KEY));
    await this.useSimulator();
    this.host = await Host.find({
      telemetry: (t) => { this.telemetry = t; if (this.sim) this.sim.telemetry = t; },
      game: (name) => this.gameChanged(name),
      board: (on) => { void (on ? this.useUsb() : this.useSimulator()); },
      lost: (taken) => {
        this.host = null;
        this.telemetry = null;
        if (!this.simulated) void this.useSimulator();
        this.say(taken ? 'Il configuratore è aperto in un’altra finestra. Ricarica questa per usarla qui.'
          : 'Il programma in background si è chiuso. Riaprilo per ricollegare il volante.', true);
      },
    });
    if (this.host) {
      const saved = await this.host.load().catch(() => null);
      if (saved) { this.config = readConfig(saved); await this.apply(this.profile.values); }
      this.setDemo(false);
    }
  }

  say(text: string, bad = false) {
    this.notice = { text, bad };
    if (this.noticeTimer) clearTimeout(this.noticeTimer);
    this.noticeTimer = setTimeout(() => { this.notice = null; this.changed(); }, bad ? 9000 : 3500);
    this.changed();
  }
  private guard = (e: unknown) => this.say(e instanceof Error ? e.message : String(e), true);

  // ── Connection ─────────────────────────────────────────────────────────

  private async useSimulator() {
    const sim = new SimulatedBoard((read(FLASH_KEY) ?? {}) as Partial<Values>, (v) => write(FLASH_KEY, v));
    await this.connect(new Board(sim), sim);
  }
  private async useUsb() {
    if (this.host) await this.connect(new Board(this.host.boardTransport()), null);
  }

  private async connect(board: Board, sim: SimulatedBoard | null) {
    this.board?.close();
    this.board = board;
    this.sim = sim;
    this.simulated = !!sim;
    this.live = null;
    this.connecting = true;
    this.undoStack = [];
    this.redoStack = [];
    this.changed();
    board.onLive = (live) => this.onLive(live);
    try {
      const values = await board.open();
      if (this.board !== board) return;
      this.values = values;
      this.connecting = false;
      if (!sim) this.say(`Volante collegato: ${board.hello?.name}, firmware ${board.hello?.firmware}.`);
      await this.apply(this.profile.values); // the board supplies its hardware, the PC the profile
    } catch (e) {
      if (this.board === board) { this.connecting = false; this.guard(e); }
    }
    this.changed();
  }

  private onLive(live: Live) {
    this.live = live;
    // The force can also be changed from the wheel: follow it.
    const gain = live.gainPct / 100;
    if (Math.abs(gain - this.values['ffb.gain']) > 0.006 && performance.now() - this.lastEdit.at > 1500 && !this.flushTimer) {
      this.values = { ...this.values, 'ffb.gain': gain };
      this.setProfile({ values: { ...this.profile.values, 'ffb.gain': gain } });
      this.keep();
      this.changed();
    }
  }

  /** Called once per drawn frame. */
  tick() {
    if (!this.sim) return;
    if (this.demo) {
      const m = demoLap((performance.now() - this.startedAt) / 1000, this.values['steer.range_deg']);
      this.sim.driver.steerDeg = m.steerDeg;
      this.sim.driver.feet = m.feet;
      this.telemetry = this.sim.telemetry = m.telemetry;
    }
  }

  setDemo(on: boolean) {
    this.demo = on;
    if (!on && this.sim) { this.telemetry = this.sim.telemetry = null; this.sim.driver.feet = [0, 0, 0, 0]; this.sim.driver.steerDeg = 0; }
    this.changed();
  }
  steerBy(degrees: number) { if (this.sim) { const h = this.values['steer.range_deg'] / 2 + 15; this.sim.driver.steerDeg = Math.max(-h, Math.min(h, degrees)); } }
  press(axis: number, foot: number) { if (this.sim) this.sim.driver.feet[axis] = foot; }
  /** What the driver of the simulated board is doing now. */
  get driver() { return this.sim?.driver; }
  hold(bit: number | null) { if (this.sim) this.sim.driver.held = bit === null ? 0 : 1 << bit; }
  turnEncoder(n: number, clockwise: boolean) { this.sim?.turn(n, clockwise); }
  get attached() { return !this.live || (this.live.flags & LiveFlag.WheelAttached) !== 0; }
  toggleAttached() { if (this.sim) { this.sim.attached = !this.sim.attached; this.changed(); } }

  // ── Editing ────────────────────────────────────────────────────────────

  /** Remembers the state before an edit; a drag of one control is one step. */
  private mark(what: string) {
    const now = performance.now();
    if (what !== this.lastEdit.what || now - this.lastEdit.at > 900) {
      this.undoStack.push({ config: this.config, values: this.values });
      if (this.undoStack.length > 100) this.undoStack.shift();
      this.redoStack = [];
    }
    this.lastEdit = { what, at: now };
  }

  set(changes: Partial<Values>) {
    const keys = Object.keys(changes) as ParamKey[];
    this.mark(keys.join());
    const clean = Object.fromEntries(keys.map((k) => [k, legal(k, changes[k]!)])) as Partial<Values>;
    this.values = { ...this.values, ...clean };
    const mine = Object.fromEntries(keys.filter(inProfile).map((k) => [k, clean[k]]));
    if (Object.keys(mine).length) this.setProfile({ values: { ...this.profile.values, ...mine } });
    this.transmit(clean);
    this.keep();
    this.changed();
  }

  setLooks(change: (l: Looks) => Looks, what: string) {
    this.mark(`looks ${what}`);
    this.config = { ...this.config, looks: change(this.config.looks) };
    this.keep();
    this.changed();
  }

  /** Edits the profile list; if another profile ends up active, it is applied. */
  setConfig(change: Partial<Config>, what: string) {
    this.mark(what);
    const before = this.profile;
    this.config = { ...this.config, ...change };
    this.keep();
    if (this.profile.id !== before.id || this.profile.values !== before.values) void this.apply(this.profile.values);
    this.changed();
  }
  private setProfile(change: Partial<Profile>) {
    const id = this.profile.id;
    this.config = { ...this.config, profiles: this.config.profiles.map((p) => (p.id === id ? { ...p, ...change } : p)) };
  }

  private step(from: Snapshot[], to: Snapshot[]) {
    const s = from.pop();
    if (!s) return;
    to.push({ config: this.config, values: this.values });
    this.config = s.config;
    this.lastEdit = { what: '', at: performance.now() };
    // What makes the motor more dangerous is only ever changed on purpose.
    const now = this.values;
    void this.apply({ ...s.values, 'motor.enable': now['motor.enable'], 'motor.require_wheel': now['motor.require_wheel'], 'ffb.torque_limit_nm': now['ffb.torque_limit_nm'] });
    this.keep();
    this.changed();
  }
  undo() { this.step(this.undoStack, this.redoStack); }
  redo() { this.step(this.redoStack, this.undoStack); }

  private gameChanged(game: string) {
    const p = profileFor(this.config, game);
    if (!p) return;
    this.setConfig({ active: p.id }, 'game');
    this.say(`${game}: profilo ${p.name}.`);
  }

  /** Puts values in force, sending only what differs. */
  private async apply(values: Partial<Values>) {
    const diff = Object.fromEntries((Object.keys(values) as ParamKey[])
      .filter((k) => !PARAMS[k].readOnly && Math.abs(values[k]! - this.values[k]) > 1e-6).map((k) => [k, values[k]])) as Partial<Values>;
    this.values = { ...this.values, ...diff };
    this.transmit(diff);
    this.changed();
  }

  /** Sliders move faster than USB needs: gather the changes for a moment. */
  private transmit(values: Partial<Values>) {
    Object.assign(this.queued, values);
    this.flushTimer ??= setTimeout(() => { void this.flush(); }, 30);
  }
  private async flush() {
    if (this.flushTimer) clearTimeout(this.flushTimer);
    this.flushTimer = null;
    const batch = this.queued;
    this.queued = {};
    const board = this.board;
    if (!board || !Object.keys(batch).length) return;
    try { await board.set(batch); } catch (e) {
      this.guard(e);
      // Refused: show what the board really has.
      const values = await board.readAll().catch(() => null);
      if (values && this.board === board) { this.values = values; this.changed(); }
    }
  }

  private keep() {
    if (this.saveTimer) clearTimeout(this.saveTimer);
    this.saveTimer = setTimeout(() => {
      write(CONFIG_KEY, this.config);
      this.host?.save(this.config, gameFrames(this.config)).catch(this.guard);
    }, 400);
  }

  // ── Board commands ─────────────────────────────────────────────────────

  async save() {
    if (this.driving) { this.say('Metti in pausa il gioco: il salvataggio spegne il motore per un momento.', true); return; }
    try { await this.flush(); await this.board?.save(); this.say('Impostazioni salvate nella scheda.'); } catch (e) { this.guard(e); }
  }
  async action(action: number, arg = 0, done = '') {
    try {
      await this.flush();
      await this.board?.action(action, arg);
      if (action === BoardAction.PedalRestStore || action === BoardAction.PedalFullStore) this.values = await this.board!.readAll();
      if (action === BoardAction.TestVibration) { this.vibrationTest = arg; setTimeout(() => { this.vibrationTest = -1; }, 1000); }
      if (done) this.say(done);
      else this.changed();
    } catch (e) { this.guard(e); }
  }
  private async replace(get: (b: Board) => Promise<Values>, done: string) {
    if (!this.board) return;
    try {
      await this.flush();
      this.mark('board');
      this.values = await get(this.board);
      const mine = this.values;
      this.setProfile({ values: Object.fromEntries(Object.keys(this.profile.values).map((k) => [k, mine[k as ParamKey]])) as Partial<Values> });
      this.keep();
      this.say(done);
    } catch (e) { this.guard(e); }
  }
  reload() { return this.replace((b) => b.reload(), 'Ripristinato quello che era salvato nella scheda.'); }
  factory() { return this.replace((b) => b.factory(), 'Valori iniziali ripristinati. Non sono ancora salvati nella scheda.'); }
}

/**
 * Ready-made ParamSet frames per game, in hex. The host sends them when a game
 * starts while this window is closed, so it needs no knowledge of profiles.
 */
export function gameFrames(config: Config): Record<string, string[]> {
  if (!config.autoSwitch) return {};
  const out: Record<string, string[]> = {};
  for (const p of config.profiles) {
    if (!p.game || out[p.game]) continue;
    out[p.game] = entryGroups(p.values).map((g, i) =>
      Array.from(encodeFrame(Cmd.ParamSet, i, encodeEntries(g)), (b) => b.toString(16).padStart(2, '0')).join(''));
  }
  return out;
}

export const app = new App();

/** Redraws the component when the settings change. */
export function useApp(): App {
  const [, redraw] = useReducer((n: number) => n + 1, 0);
  useEffect(() => app.subscribe(() => redraw(0)), []);
  return app;
}

/** Calls `draw` for every frame shown, for meters that must not redraw the page. */
export function useFrame(draw: () => void) {
  const latest = useRef(draw);
  latest.current = draw;
  useEffect(() => {
    let id = 0;
    const loop = () => { latest.current(); id = requestAnimationFrame(loop); };
    id = requestAnimationFrame(loop);
    return () => cancelAnimationFrame(id);
  }, []);
}
