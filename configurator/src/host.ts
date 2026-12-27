import type { Telemetry } from './device/protocol';
import type { Transport } from './device/board';

/**
 * The Windows program this page is served by. It owns the USB device, reads the
 * games' telemetry and keeps the settings file. Opened any other way (a plain
 * web page) there is no host, and the app runs on the simulated board.
 */
export interface HostEvents {
  telemetry(t: Telemetry | null): void;
  game(name: string): void;
  board(connected: boolean): void;
  /** `taken` when another window took over, else the program closed. */
  lost(taken: boolean): void;
}

export class Host {
  onFrame: ((frame: Uint8Array) => void) | null = null;
  private constructor(private socket: WebSocket) {}

  static async find(events: HostEvents): Promise<Host | null> {
    if (!['127.0.0.1', 'localhost'].includes(location.hostname)) return null;
    try {
      const info = await (await fetch('/api/info')).json();
      if (info?.app !== 'SimRacePro2') return null;
    } catch { return null; }
    const socket = new WebSocket(`ws://${location.host}/ws`);
    socket.binaryType = 'arraybuffer';
    const host = new Host(socket);
    socket.onmessage = (e) => {
      if (e.data instanceof ArrayBuffer) { host.onFrame?.(new Uint8Array(e.data)); return; }
      const m = JSON.parse(e.data);
      if (m.type === 'telemetry') events.telemetry(m.data);
      else if (m.type === 'game') events.game(m.name);
      else if (m.type === 'board') events.board(m.connected);
    };
    socket.onclose = (e) => events.lost(e.code === 4001);
    return new Promise((ok) => { socket.onopen = () => ok(host); setTimeout(() => ok(socket.readyState === 1 ? host : null), 3000); });
  }

  boardTransport(): Transport {
    const t: Transport = {
      send: (frame) => { if (this.socket.readyState === 1) this.socket.send(frame as Uint8Array<ArrayBuffer>); },
      onFrame: () => {},
      close: () => { this.onFrame = null; },
    };
    this.onFrame = (f) => t.onFrame(f);
    return t;
  }

  async load(): Promise<unknown> {
    const r = await fetch('/api/config');
    return r.status === 200 ? r.json() : null;
  }
  async save(config: unknown, games: Record<string, string[]>) {
    const put = async (path: string, body: unknown) => {
      const r = await fetch(path, { method: 'PUT', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify(body) });
      if (!r.ok) throw new Error('Non riesco a scrivere il file delle impostazioni su questo PC.');
    };
    await put('/api/config', config);
    await put('/api/games', games);
  }
}
