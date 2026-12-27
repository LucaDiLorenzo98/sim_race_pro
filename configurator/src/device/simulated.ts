import {
  Act, BoardAction, BoardState, Cmd, LiveFlag, REPLY, Status, VALUES_PER_FRAME, decodeEntries, decodeFrame, encodeEntries,
  encodeFrame, encodeHello, encodeLive, type Live, type Telemetry,
} from './protocol';
import { PARAMS, PARAM_KEYS, type ParamKey } from './params';
import { defaults, type Transport, type Values } from './board';
import { pedalOutput, type PedalSetup } from './response';

export const AXES = ['throttle', 'brake', 'clutch', 'handbrake'] as const;
export type Axis = (typeof AXES)[number];

export const pedalSetup = (v: Values, axis: Axis): PedalSetup => ({
  rawMin: v[`${axis}.raw_min`], rawMax: v[`${axis}.raw_max`],
  low: v[`${axis}.deadzone_low`], high: v[`${axis}.deadzone_high`],
  curve: [v[`${axis}.curve_0`], v[`${axis}.curve_25`], v[`${axis}.curve_50`], v[`${axis}.curve_75`], v[`${axis}.curve_100`]],
  force: v[`${axis}.mode`] === 1, maxKg: v[`${axis}.max_force_kg`], countsPerKg: v[`${axis}.counts_per_kg`],
});

/** What a person at the wheel does. Demo mode writes it from the demo lap. */
export interface Driver { steerDeg: number; feet: number[]; held: number }

const ROWS = PARAM_KEYS.map((key) => ({ key, ...PARAMS[key] })).sort((a, b) => a.id - b.id);
const BY_ID = new Map(ROWS.map((r) => [r.id, r]));
const isInt = (id: number) => !!BY_ID.get(id)?.int;
const INPUTS = 26;
const FOOT_KG = 60; // force of a foot pressing all the way

/**
 * Stands in for the board: answers the same frames and moves a wheel with the
 * same settings. It is a preview, not the firmware's control loop.
 */
export class SimulatedBoard implements Transport {
  onFrame: (frame: Uint8Array) => void = () => {};
  driver: Driver = { steerDeg: 0, feet: [0, 0, 0, 0], held: 0 };
  telemetry: Telemetry | null = null;
  attached = true;

  private ram: Values;
  private flash: Values;
  private timer: ReturnType<typeof setInterval> | null = null;
  private live: Live = {
    timeMs: 0, angle: 0, speed: 0, torque: 0, current: 0, vbus: 24.1, temp: 31, state: BoardState.Active, faults: 0,
    raw: [0, 0, 0, 0], out: [0, 0, 0, 0], inputs: 0, buttons: 0, encoders: [0, 0, 0, 0], flags: 0, page: 0, calProgress: 0, gainPct: 100,
  };
  private pulses = new Map<number, number>(); // encoder input -> time it lets go
  private userStop = false;
  private calStart = 0;
  private torque = 0;

  constructor(saved: Partial<Values> = {}, private onSave: (v: Values) => void = () => {}) {
    // A board that has already been set up, so the preview has forces to show.
    this.flash = { ...defaults(), 'motor.enable': 1, 'cal.valid': 1, ...saved };
    this.ram = { ...this.flash };
    this.live.page = this.ram['display.page'];
  }

  send(bytes: Uint8Array) {
    const frame = decodeFrame(bytes);
    if (!frame || frame.cmd === Cmd.Telemetry) return;
    const [status, payload] = this.answer(frame.cmd, frame.payload);
    const reply = encodeFrame(frame.cmd | REPLY, frame.seq, payload, status);
    queueMicrotask(() => this.onFrame(reply));
  }

  close() { if (this.timer) clearInterval(this.timer); this.timer = null; }

  /** One click of an encoder; 0..3, clockwise or not. */
  turn(encoder: number, clockwise: boolean) {
    this.live.encoders[encoder] += clockwise ? 1 : -1;
    const input = 14 + encoder * 3 + (clockwise ? 0 : 1);
    this.pulses.set(input, this.live.timeMs + Math.max(60, this.ram['input.encoder_pulse_ms']));
    this.press(input);
  }

  private answer(cmd: number, p: Uint8Array): [number, Uint8Array?] {
    switch (cmd) {
      case Cmd.Hello:
        return [Status.Ok, encodeHello({ major: 1, minor: 2, firmware: '2.0.0', board: 0, paramCount: ROWS.length, name: 'Scheda simulata' })];
      case Cmd.ParamGet: {
        if (p.length !== 3 || p[2] < 1 || p[2] > VALUES_PER_FRAME) return [Status.BadLength];
        const from = p[0] | (p[1] << 8);
        const rows = ROWS.filter((r) => r.id >= from).slice(0, p[2]);
        return [Status.Ok, encodeEntries(rows.map((r) => ({ id: r.id, value: this.ram[r.key], int: !!r.int })))];
      }
      case Cmd.ParamSet: {
        const next: Partial<Values> = {};
        for (const e of decodeEntries(p, isInt)) {
          const row = BY_ID.get(e.id);
          const error = !row ? Status.UnknownParam : row.readOnly ? Status.ReadOnly
            : !Number.isFinite(e.value) || e.value < row.min - 1e-6 || e.value > row.max + 1e-6 ? Status.OutOfRange : 0;
          if (error) return [error, new Uint8Array([e.id & 0xff, e.id >> 8])];
          next[row!.key] = e.value;
        }
        if (next['motor.pole_pairs'] !== undefined || next['motor.encoder_cpr'] !== undefined) {
          if (this.live.state === BoardState.Active) return [Status.NotAllowedNow];
          this.ram['cal.valid'] = 0;
        }
        Object.assign(this.ram, next);
        if (next['display.page'] !== undefined) this.live.page = next['display.page'];
        return [Status.Ok];
      }
      case Cmd.Save: this.flash = { ...this.ram }; this.onSave(this.flash); return [Status.Ok];
      case Cmd.Reload: this.ram = { ...this.flash }; return [Status.Ok];
      case Cmd.Defaults: {
        const kept = Object.fromEntries(ROWS.filter((r) => r.readOnly).map((r) => [r.key, this.ram[r.key]]));
        this.ram = { ...defaults(), ...kept };
        return [Status.Ok];
      }
      case Cmd.Stream: {
        const period = p[0] | (p[1] << 8);
        if (period && (period < 5 || period > 1000)) return [Status.OutOfRange];
        this.close();
        if (period) this.timer = setInterval(() => { this.step(period / 1000); this.onFrame(encodeFrame(Cmd.Live | REPLY, 0, encodeLive(this.live))); }, period);
        return [Status.Ok];
      }
      case Cmd.Action: return [this.act(p[0], p[1])];
      default: return [Status.UnknownCommand];
    }
  }

  private act(action: number, arg: number): number {
    const A = BoardAction;
    if (action === A.Center) { this.live.angle = 0; this.live.speed = 0; }
    else if (action === A.TorqueOff) this.userStop = true;
    else if (action === A.TorqueOn) this.userStop = false;
    else if (action === A.ClearFaults) this.live.faults = 0;
    else if (action === A.CalibrateMotor) this.calStart = this.live.timeMs || 1;
    else if (action === A.AbortCalibration) this.calStart = 0;
    else if (action === A.PedalRestStore || action === A.PedalFullStore) {
      if (arg > 3) return Status.OutOfRange;
      this.ram[`${AXES[arg]}.${action === A.PedalRestStore ? 'raw_min' : 'raw_max'}`] = this.live.raw[arg];
    } else if (action !== A.TestVibration && action !== A.Reboot) return Status.UnknownCommand;
    return Status.Ok;
  }

  /** Runs what an input is assigned to, once, when it goes down. */
  private press(input: number) {
    const key = PARAM_KEYS.find((k) => PARAMS[k].id === 0x400 + input);
    if (!key) return;
    const gain = (d: number) => { this.ram['ffb.gain'] = Math.min(2, Math.max(0, Math.round((this.ram['ffb.gain'] + d) * 100) / 100)); };
    switch (this.ram[key]) {
      case Act.Center: if (Math.abs(this.live.speed) < 30) this.live.angle = 0; break;
      case Act.ForceUp: gain(0.05); break;
      case Act.ForceDown: gain(-0.05); break;
      case Act.PageNext: this.live.page = (this.live.page + 1) % 4; break;
      case Act.PagePrev: this.live.page = (this.live.page + 3) % 4; break;
      case Act.TorqueToggle: this.userStop = !this.userStop; break;
    }
  }

  /** Raw sensor value for a foot pressing 0..1. */
  private sensor(axis: Axis, foot: number): number {
    const p = pedalSetup(this.ram, axis);
    const raw = p.force ? p.rawMin + foot * FOOT_KG * p.countsPerKg : p.rawMin + foot * (p.rawMax - p.rawMin);
    return Math.min(65535, Math.max(0, raw));
  }

  step(dt: number) {
    const v = this.ram, l = this.live;
    l.timeMs += dt * 1000;
    l.raw = AXES.map((a, i) => this.sensor(a, this.driver.feet[i]));
    l.out = AXES.map((a, i) => pedalOutput(l.raw[i], pedalSetup(v, a)));

    let inputs = this.attached ? this.driver.held : 0;
    for (const [input, until] of this.pulses) {
      if (until > l.timeMs) inputs |= 1 << input; else this.pulses.delete(input);
    }
    const down = inputs & ~l.inputs;
    for (let i = 0; i < INPUTS; i++) if (down & (1 << i) && !this.pulses.has(i)) this.press(i);
    l.inputs = inputs;
    l.buttons = 0;
    for (const key of PARAM_KEYS) {
      const input = PARAMS[key].id - 0x400, action = v[key];
      if (input >= 0 && input < INPUTS && inputs & (1 << input) && action >= 1 && action <= 32) l.buttons |= 1 << (action - 1);
    }

    if (this.calStart) {
      const t = (l.timeMs - this.calStart) / 6000;
      l.calProgress = Math.min(100, Math.round(t * 100));
      l.angle = 360 * Math.sin(Math.PI * 2 * Math.min(1, t));
      l.state = BoardState.Calibrating;
      if (t >= 1) { this.calStart = 0; this.ram['cal.valid'] = 1; }
    } else {
      this.steer(dt);
    }
    l.gainPct = Math.round(v['ffb.gain'] * 100);
    l.flags = (this.attached ? LiveFlag.WheelAttached : 0) | (l.state === BoardState.Active ? LiveFlag.MotorActive : 0)
      | LiveFlag.IndexFound | (this.telemetry ? LiveFlag.GameForces : 0) | (this.userStop ? LiveFlag.UserStop : 0)
      | (ROWS.some((r) => this.ram[r.key as ParamKey] !== this.flash[r.key as ParamKey]) ? LiveFlag.Unsaved : 0);
  }

  private steer(dt: number) {
    const v = this.ram, l = this.live;
    const on = v['motor.enable'] === 1 && v['cal.valid'] === 1 && !this.userStop && (this.attached || !v['motor.require_wheel']) && !l.faults;
    l.state = l.faults ? BoardState.Fault : on ? BoardState.Active : BoardState.Disabled;
    const limit = v['ffb.torque_limit_nm'], half = v['steer.range_deg'] / 2;
    const STEPS = 4, h = dt / STEPS;
    for (let i = 0; i < STEPS; i++) {
      let game = 0;
      if (this.telemetry && !this.telemetry.paused) {
        // Self-aligning torque: grows with cornering load, against the wheel.
        const load = Math.max(-1, Math.min(1, -l.angle / 120)) * Math.min(1, Math.abs(this.telemetry.latG) / 2);
        const g = Math.min(1, Math.abs(load) * v['ffb.gain'] * v['ffb.gain_constant']) ** v['ffb.linearity'];
        game = g > 0.002 ? Math.sign(load) * Math.max(g, v['ffb.min_force']) * (v['ffb.invert'] ? -1 : 1) : 0;
      }
      const spring = !this.telemetry || v['ffb.spring_always'] ? v['ffb.spring'] * Math.max(-1, Math.min(1, -l.angle / 90)) : 0;
      let want = limit * (game + spring - v['ffb.damper'] * (l.speed / 360) - v['ffb.friction'] * Math.tanh(l.speed / 5));
      const over = Math.abs(l.angle) - half;
      if (over > 0) want -= Math.sign(l.angle) * over * v['ffb.bumpstop_nm_deg'];
      want = on ? Math.max(-limit, Math.min(limit, want)) : 0;
      const step = v['ffb.slew_nm_s'] * h;
      this.torque += Math.max(-step, Math.min(step, want - this.torque));
      const hands = (this.driver.steerDeg - l.angle) * 0.35 - l.speed * 0.022;
      l.speed += ((this.torque + hands) / 0.0009) * h; // 0.05 kg·m² in N·m per deg/s²
      l.speed = Math.max(-1500, Math.min(1500, l.speed));
      l.angle += l.speed * h;
    }
    l.torque = this.torque;
    l.current = this.torque / v['motor.torque_constant'];
  }
}
