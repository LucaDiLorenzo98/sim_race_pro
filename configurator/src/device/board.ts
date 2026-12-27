import {
  Cmd, REPLY, PROTOCOL_MAJOR, Status, VALUES_PER_FRAME, decodeEntries, decodeFrame, decodeHello, decodeLive,
  encodeEntries, encodeFrame, type Entry, type Hello, type Live,
} from './protocol';
import { PARAMS, PARAM_KEYS, type ParamKey } from './params';

/** Carries 64-byte frames: the simulated board or the USB one behind the Windows host. */
export interface Transport {
  send(frame: Uint8Array): void;
  onFrame: (frame: Uint8Array) => void;
  close(): void;
}

export type Values = Record<ParamKey, number>;

const KEY_BY_ID = new Map(PARAM_KEYS.map((k) => [PARAMS[k].id, k]));
const isInt = (id: number) => { const k = KEY_BY_ID.get(id); return !!k && !!PARAMS[k].int; };

export const defaults = (): Values => Object.fromEntries(PARAM_KEYS.map((k) => [k, PARAMS[k].def])) as Values;

/** Inside the limits the board accepts, whole where it wants an integer. */
export function legal(key: ParamKey, value: number): number {
  const p = PARAMS[key];
  if (!Number.isFinite(value)) return p.def;
  const v = Math.min(p.max, Math.max(p.min, value));
  return p.int ? Math.round(v) : v;
}

export class BoardError extends Error {
  constructor(readonly status: number, message: string) { super(message); }
}

const REASONS: Record<number, string> = {
  [Status.UnknownCommand]: 'La scheda non conosce questo comando: aggiorna il firmware.',
  [Status.BadLength]: 'La scheda ha rifiutato il messaggio: aggiorna il firmware.',
  [Status.UnknownParam]: 'La scheda non conosce questa impostazione: aggiorna il firmware.',
  [Status.OutOfRange]: 'La scheda ha rifiutato un valore fuori dai limiti.',
  [Status.ReadOnly]: 'Questo valore lo scrive solo la calibrazione.',
  [Status.NotAllowedNow]: 'La scheda non può farlo adesso. Se riguarda il motore, prima spegnilo.',
  [Status.FlashError]: 'La scheda non è riuscita a scrivere nella sua memoria.',
};

interface Pending { cmd: number; seq: number; done: (payload: Uint8Array) => void; fail: (e: Error) => void; timer: ReturnType<typeof setTimeout> }

/** One request at a time, as the protocol asks. */
export class Board {
  onLive: (live: Live) => void = () => {};
  hello: Hello | null = null;
  /** Settings this board has: an older firmware may lack the newest. */
  readonly known = new Set<ParamKey>();
  private seq = 0;
  private pending: Pending | null = null;
  private queue: Promise<unknown> = Promise.resolve();
  private closed = false;

  constructor(private transport: Transport) {
    transport.onFrame = (bytes) => this.receive(bytes);
  }

  private receive(bytes: Uint8Array) {
    const frame = decodeFrame(bytes);
    if (!frame) return;
    if (frame.cmd === (Cmd.Live | REPLY)) {
      const live = decodeLive(frame.payload);
      if (live) this.onLive(live);
      return;
    }
    const p = this.pending;
    if (!p || frame.cmd !== (p.cmd | REPLY) || frame.seq !== p.seq) return; // a late reply
    clearTimeout(p.timer);
    this.pending = null;
    if (frame.status === Status.Ok) p.done(frame.payload);
    else p.fail(new BoardError(frame.status, REASONS[frame.status] ?? `Errore ${frame.status} dalla scheda.`));
  }

  private request(cmd: number, payload?: Uint8Array, timeoutMs = 500): Promise<Uint8Array> {
    const run = () => new Promise<Uint8Array>((done, fail) => {
      if (this.closed) return fail(new Error('Scheda scollegata.'));
      this.seq = (this.seq + 1) & 0xff;
      const timer = setTimeout(() => { this.pending = null; fail(new Error('La scheda non risponde.')); }, timeoutMs);
      this.pending = { cmd, seq: this.seq, done, fail, timer };
      this.transport.send(encodeFrame(cmd, this.seq, payload));
    });
    const result = this.queue.then(run, run);
    this.queue = result.catch(() => {});
    return result;
  }

  /** Handshake, then every setting on the board. */
  async open(): Promise<Values> {
    this.hello = decodeHello(await this.request(Cmd.Hello));
    if (!this.hello) throw new Error('Risposta non valida dalla scheda.');
    if (this.hello.major !== PROTOCOL_MAJOR) {
      throw new Error(`Il firmware ${this.hello.firmware} usa un protocollo diverso da questo programma: aggiorna entrambi.`);
    }
    const values = await this.readAll();
    await this.request(Cmd.Stream, new Uint8Array([16, 0]));
    return values;
  }

  async readAll(): Promise<Values> {
    const values = defaults();
    let id = 0;
    for (;;) {
      const entries = decodeEntries(
        await this.request(Cmd.ParamGet, new Uint8Array([id & 0xff, id >> 8, VALUES_PER_FRAME])), isInt);
      if (!entries.length) return values;
      for (const e of entries) {
        const key = KEY_BY_ID.get(e.id);
        if (key) { values[key] = e.value; this.known.add(key); }
      }
      id = entries[entries.length - 1].id + 1;
    }
  }

  async set(values: Partial<Values>): Promise<void> {
    const mine = Object.fromEntries(Object.entries(values).filter(([k]) => this.known.has(k as ParamKey)));
    for (const frame of entryGroups(mine)) await this.request(Cmd.ParamSet, encodeEntries(frame));
  }

  async save(): Promise<void> { await this.request(Cmd.Save, undefined, 3000); }
  async reload(): Promise<Values> { await this.request(Cmd.Reload); return this.readAll(); }
  async factory(): Promise<Values> { await this.request(Cmd.Defaults, undefined, 3000); return this.readAll(); }
  async action(action: number, arg = 0): Promise<void> { await this.request(Cmd.Action, new Uint8Array([action, arg])); }

  close() {
    this.closed = true;
    if (this.pending) { clearTimeout(this.pending.timer); this.pending.fail(new Error('Scheda scollegata.')); this.pending = null; }
    this.transport.close();
  }
}

/** Settings as ParamSet payload groups; what the calibration owns is left out. */
export function entryGroups(values: Partial<Values>): Entry[][] {
  const entries = (Object.keys(values) as ParamKey[])
    .filter((k) => PARAMS[k] && !PARAMS[k].readOnly)
    .map((k) => ({ id: PARAMS[k].id, value: legal(k, values[k]!), int: !!PARAMS[k].int }));
  const groups = [];
  for (let i = 0; i < entries.length; i += VALUES_PER_FRAME) groups.push(entries.slice(i, i + VALUES_PER_FRAME));
  return groups;
}
