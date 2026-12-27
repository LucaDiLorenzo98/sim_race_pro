// Runs the built program and checks it from outside: node host/test.mjs [wine]
// It needs Node 22 and uses a settings folder of its own.
import assert from 'node:assert/strict';
import { spawn } from 'node:child_process';
import dgram from 'node:dgram';
import { mkdtempSync, existsSync, readFileSync, rmSync } from 'node:fs';
import http from 'node:http';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { setTimeout as sleep } from 'node:timers/promises';

const exe = join(import.meta.dirname, 'build', 'SimRacePro2.exe'), runner = process.argv[2];
const base = 'http://127.0.0.1:47820', dir = mkdtempSync(join(tmpdir(), 'srp2-'));

function start(game) {
  const args = ['--no-browser', '--settings', runner ? `Z:${dir.replaceAll('/', '\\')}` : dir, ...(game ? ['--simulate-game', game] : [])];
  return spawn(runner ?? exe, runner ? [exe, ...args] : args, { stdio: 'ignore', env: { ...process.env, WINEDEBUG: '-all' } });
}
async function up() {
  for (let i = 0; i < 300; i++) { try { return await (await fetch(`${base}/api/info`)).json(); } catch { await sleep(100); } }
  throw new Error('the program does not answer');
}
async function stop(p) { p.kill(); await sleep(500); }
const raw = (headers, method = 'GET', path = '/api/config') => new Promise((ok, fail) =>
  http.request({ host: '127.0.0.1', port: 47820, path, method, headers }, (r) => { r.resume(); ok(r.statusCode); }).on('error', fail).end());

async function connect(origin = base) {
  const s = new WebSocket(`${base.replace('http', 'ws')}/ws`, { headers: { origin } }), messages = [];
  s.onmessage = (e) => messages.push(typeof e.data === 'string' ? JSON.parse(e.data) : e.data);
  s.closed = new Promise((ok) => { s.onclose = (e) => ok(e.code); });
  const opened = await new Promise((ok) => { s.onopen = () => ok(true); s.onerror = () => ok(false); });
  return { s, messages, opened, last: (type) => messages.findLast((m) => m.type === type) };
}

// What the game would send, and what the page must then receive.
const buffer = (size, fields) => {
  const b = Buffer.alloc(size);
  for (const [type, at, v] of fields) b[`write${type}`](v, at);
  return b;
};
const f1 = (year, header, id, playerAt, car, player = 3) => {
  const p = header + player * car;
  return buffer(header + 22 * car, [['UInt16LE', 0, year], ['UInt8', id, 6], ['UInt8', playerAt, player], ['UInt16LE', p, 301],
    ['FloatLE', p + 2, 1], ['FloatLE', p + 10, 0.25], ['Int8', p + 15, 7], ['UInt16LE', p + 16, 11234]]);
};
// The packets only the display needs, for the same player in every year.
const more = (year, player = 3) => {
  const new23 = year >= 2023, header = new23 ? 29 : 24, cars = year >= 2026 ? 24 : 22;
  const packet = (id, size, fields, at = header + player * size, total = header + cars * size + 2) => buffer(total, [['UInt16LE', 0, year],
    ['UInt8', new23 ? 6 : 5, id], ['UInt8', new23 ? 27 : 22, player], ['UInt8', new23 ? 7 : 6, 9], ...fields.map(([t, o, v]) => [t, at + o, v])]);
  const lap = year >= 2024 ? 57 : new23 ? 50 : 43, d = year >= 2024 ? 20 : new23 ? 18 : 12;
  const status = year >= 2026 ? 59 : new23 ? 55 : 47, e = new23 ? 37 : 29;
  return [
    packet(1, 0, [['UInt8', 3, 57]], header, 644),
    packet(2, lap, [['UInt32LE', 0, 83456], ['UInt32LE', 4, 58400], ['FloatLE', d, 3000], ['UInt8', d + 12, 3], ['UInt8', d + 13, 27]]),
    packet(7, status, [['UInt8', 0, 2], ['UInt8', 1, 1], ['UInt8', 3, 56], ['UInt8', 4, 1], ['FloatLE', 5, 41.5], ['FloatLE', 13, 30.5],
      ['UInt16LE', 17, 13000], ['UInt8', 26, 17], ...(new23 ? [['FloatLE', 33, 60000]] : []), ['FloatLE', e, 3e6], ['UInt8', e + 4, 3]]),
    packet(11, 0, [['UInt8', 0, player], ['UInt8', 3, 2], ['UInt32LE', 7 + (new23 ? 14 : 11), 82917]], header, 1460),
    ...(year >= 2026 ? [packet(16, 10, [['UInt8', 0, 1], ['UInt8', 5, 1]])] : []),
  ];
};
const f1Tyres = (year, size, header, idAt, playerAt) => {
  const b = f1(year, header, idAt, playerAt, size), at = header + 3 * size + 34;
  const full = Buffer.concat([b, Buffer.alloc(120)]);
  [101, 108, 96, 98].forEach((c, i) => full.writeUInt8(c, at + i));
  return full;
};
const DETAILS = { rpmMax: 13000, laps: 57, lap: 27, position: 3, lapMs: 58400, lastMs: 83456, bestMs: 82917, tcLevel: 2, absLevel: 1, brakeBias: 56,
  limiter: true, fuel: 41.5, fuelLaps: 30.5, compound: 2, ers: true, battery: 0.75, boost: true, tyres: [96, 98, 101, 108], speed: 301, gear: 7 };
const F1 = { game: 'F1', paused: false, speed: 301, throttle: 1, brake: 0.25, gear: 7, rpm: 11234, rpmMax: 15000 };
const forza = (size, dash) => buffer(size, [['Int32LE', 0, 1], ['FloatLE', 8, 8000], ['FloatLE', 16, 6100], ['FloatLE', 20, 9.81],
  ['FloatLE', dash + 12, 50], ['UInt8', dash + 71, 255], ['UInt8', dash + 72, 0], ['UInt8', dash + 75, 4]]);
const FORZA = { game: 'Forza', speed: 180, rpm: 6100, rpmMax: 8000, gear: 4, throttle: 1, brake: 0, latG: 1 };
const dirt = buffer(264, [['FloatLE', 28, 25], ['FloatLE', 116, 0.5], ['FloatLE', 124, 0], ['FloatLE', 132, 10], ['FloatLE', 136, -0.5],
  ['FloatLE', 148, 450], ['FloatLE', 252, 780]]);
const beam = buffer(96, [['UInt8', 10, 0], ['FloatLE', 12, 10], ['FloatLE', 16, 3000], ['UInt32LE', 44, 0x410], ['FloatLE', 48, 0.5], ['FloatLE', 52, 1]]);
const cases = [
  ['F1', 20777, f1(2020, 24, 5, 22, 58), F1], ['F1', 20777, f1(2024, 29, 6, 27, 60), F1], ['F1', 20777, f1(2025, 29, 6, 27, 60, 21), F1],
  ['F1', 20777, [...more(2022), f1Tyres(2022, 60, 24, 5, 22)], { ...DETAILS, mguk: 0 }], ['F1', 20777, [...more(2023), f1Tyres(2023, 60, 29, 6, 27)], { ...DETAILS, mguk: 0.5 }],
  ['F1', 20777, [...more(2025), f1Tyres(2025, 60, 29, 6, 27)], { ...DETAILS, mguk: 0.5, drs: false }], ['F1', 20777, [...more(2026), f1Tyres(2026, 59, 29, 6, 27)], { ...DETAILS, mguk: 0.5, drs: true }],
  ['Forza', 5300, forza(311, 232), FORZA], ['Forza', 5300, forza(331, 232), FORZA], ['Forza', 5300, forza(324, 244), FORZA],
  ['DiRT Rally', 20777, dirt, { game: 'DiRT Rally', speed: 90, rpm: 4500, rpmMax: 7800, gear: -1, throttle: 0.5, latG: -0.5 }],
  ['BeamNG', 4444, beam, { game: 'BeamNG', speed: 36, rpm: 3000, rpmMax: 7000, gear: -1, abs: true, tc: true, brake: 1 }],
];

let program = start();
try {
  assert.deepEqual(await up(), { app: 'SimRacePro2' });
  const page = await (await fetch(base)).text();
  assert.equal(page, readFileSync(join(import.meta.dirname, '..', 'dist', 'index.html'), 'utf8'));

  // Other sites must not reach it.
  assert.equal(await raw({ host: 'evil.example:47820' }), 403);
  assert.equal(await raw({ origin: 'http://evil.example' }), 403);
  assert.equal(await raw({ origin: 'http://localhost:47820' }), 403);
  assert.equal(await raw({}, 'PUT'), 403);
  assert.equal((await connect('http://evil.example')).opened, false);

  // Settings survive a restart; a games file with anything but ParamSet is refused.
  const put = (path, body) => fetch(base + path, { method: 'PUT', headers: { origin: base }, body }).then((r) => r.status);
  assert.equal((await fetch(`${base}/api/config`)).status, 204);
  const config = JSON.stringify({ version: 1, note: 'è'.repeat(200000) });
  assert.equal(await put('/api/config', config), 204);
  const frame = (cmd) => Buffer.concat([Buffer.from([cmd, 0, 0, 6]), Buffer.alloc(60)]).toString('hex');
  assert.equal(await put('/api/games', JSON.stringify({ F1: [frame(0x11)], 'ETS2/ATS': [frame(0x11), frame(0x11)] })), 204);
  assert.equal(await put('/api/games', JSON.stringify({ F1: [frame(0x13)] })), 400);
  assert.equal(await put('/api/games', '{"F1":["zz"]}'), 400);

  // The newest page wins and the older one is told why.
  const a = await connect(), b = await connect();
  assert.equal(await a.s.closed, 4001);
  await sleep(200);
  assert.equal(b.last('game').name, '');
  assert.equal(b.last('telemetry').data, null);
  b.s.send(new Uint8Array(64));
  b.s.close();
  await stop(program);

  program = start();
  await up();
  assert.equal(await (await fetch(`${base}/api/config`)).text(), config);
  assert.ok(existsSync(join(dir, 'games.json')));
  await stop(program);

  for (const game of new Set(cases.map((c) => c[0]))) {
    program = start(game);
    await up();
    const c = await connect(), udp = dgram.createSocket('udp4');
    await sleep(1200);
    assert.equal(c.last('game').name, game);
    for (const [, port, packet, expected] of cases.filter((x) => x[0] === game)) {
      for (const p of [packet].flat()) udp.send(p, port, '127.0.0.1');
      await sleep(150);
      const got = c.last('telemetry').data;
      for (const [k, v] of Object.entries(expected)) assert.deepEqual(got[k], v, `${game} ${packet.length}: ${k}`);
    }
    if (game === 'F1') {
      // Two whole laps at 50 and 60 m/s: at 300 m the second is a second ahead.
      const at = (lap, metres, speed, last) => {
        const b = Buffer.alloc(1285), p = 29 + 3 * 57;
        b.writeUInt16LE(2025, 0); b.writeUInt8(2, 6); b.writeUInt8(3, 27); b.writeUInt8(77, 7);
        b.writeUInt32LE(last, p); b.writeUInt32LE((metres / speed) * 1000, p + 4); b.writeFloatLE(metres, p + 20); b.writeUInt8(lap, p + 33);
        return b;
      };
      const drive = async (lap, to, speed, last) => {
        for (let m = 0; m <= to; m += 10) { udp.send(at(lap, m, speed, last), 20777, '127.0.0.1'); if (m % 200 === 0) await sleep(15); }
      };
      await drive(1, 1000, 50, 0);
      await drive(2, 300, 60, 20000);
      udp.send(f1Tyres(2025, 60, 29, 6, 27), 20777, '127.0.0.1');
      await sleep(150);
      assert.equal(c.last('telemetry').data.deltaMs, -1000, 'gap to the best lap');
    }
    await sleep(500);
    assert.equal(c.last('telemetry').data.paused, true, 'silence means paused');
    const [, port, packet] = cases.findLast((x) => x[0] === game);
    for (const p of [packet].flat()) udp.send(p, port, '127.0.0.1');
    await sleep(150);
    assert.equal(c.last('telemetry').data.paused, false, 'and data again means driving');
    c.s.close();
    udp.close();
    await stop(program);
  }
  console.log(`ok: page, access, settings, ${cases.length} game cases`);
} finally {
  program.kill();
  rmSync(dir, { recursive: true, force: true });
}
process.exit(0);
