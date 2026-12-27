import { expect, test } from 'vitest';
import { PARAMS } from '../src/device/params';
import { PROFILE_KEYS, activeProfile, defaultConfig, inProfile, profileFor, readConfig, readProfile } from '../src/config';
import { gameFrames } from '../src/app';
import { decodeEntries, decodeFrame, Cmd } from '../src/device/protocol';
import { wheelSheet } from '../src/files';
import { ICONS } from '../src/icons';

test('a saved file reads back the same', () => {
  const c = defaultConfig();
  expect(readConfig(JSON.parse(JSON.stringify(c)))).toEqual(c);
});

test('damaged files lose only what cannot be read', () => {
  for (const bad of [null, 3, [], 'x', {}, { profiles: 'no' }, { profiles: [null, { values: 4 }] }]) expect(readConfig(bad).profiles.length).toBeGreaterThan(0);
  const c = readConfig({
    version: 5, active: 'zz',
    profiles: [
      { id: 'a', name: 'Uno', game: 'Tetris', values: { 'ffb.gain': 99, 'steer.range_deg': 'x', 'motor.enable': 1, nonsense: 4 } },
      { id: 'a', name: '', values: {} },
    ],
    looks: { trim: 'red', buttons: [{ text: 'LUNGHISSIMO', color: '#00ff00' }], pedals: { brake: { style: 'rally', width: 500 } } },
  });
  expect(c.active).toBe('a');
  expect(new Set(c.profiles.map((p) => p.id)).size).toBe(2);
  const v = c.profiles[0].values;
  expect(v['ffb.gain']).toBe(PARAMS['ffb.gain'].max);
  expect(v['steer.range_deg']).toBe(PARAMS['steer.range_deg'].def);
  expect(Object.keys(v).sort()).toEqual([...PROFILE_KEYS].sort());
  expect(c.profiles[0].game).toBe('');
  expect(c.looks.buttons[0]).toMatchObject({ text: 'LUNG', color: '#00ff00' });
  expect(c.looks.pedals.brake).toMatchObject({ style: 'rally', width: 90, height: 80 });
  expect(c.looks.trim).toBe('#33363b');
});

test('a profile can never carry motor or torque-limit settings', () => {
  expect(PROFILE_KEYS.length).toBeGreaterThan(20);
  expect(PROFILE_KEYS.filter((k) => /motor|cal\.|torque_limit|raw_|invert|safety/.test(k))).toEqual([]);
  expect(inProfile('ffb.torque_limit_nm')).toBe(false);
  expect(readProfile({ values: { 'ffb.torque_limit_nm': 20 } })!.values).not.toHaveProperty('ffb.torque_limit_nm');
});

test('a game picks its profile, unless switching is off', () => {
  const c = defaultConfig();
  expect(profileFor(c, 'ACC')?.name).toBe('GT');
  expect(profileFor({ ...c, autoSwitch: false }, 'ACC')).toBeNull();
  expect(profileFor(c, 'iRacing')).toBeNull();
  expect(profileFor({ ...c, active: profileFor(c, 'ACC')!.id }, 'ACC')).toBeNull();
});

test('frames for the host set exactly the profile of each game', () => {
  const c = defaultConfig(), frames = gameFrames(c);
  expect(Object.keys(frames).sort()).toEqual(['ACC', 'EA WRC', 'F1']);
  const ids: number[] = [];
  for (const hex of frames.F1) {
    const f = decodeFrame(Uint8Array.from(hex.match(/../g)!, (b) => parseInt(b, 16)))!;
    expect(f.cmd).toBe(Cmd.ParamSet);
    ids.push(...decodeEntries(f.payload, () => false).map((e) => e.id));
  }
  expect(ids.sort()).toEqual(PROFILE_KEYS.map((k) => PARAMS[k].id).sort());
  expect(gameFrames({ ...c, autoSwitch: false })).toEqual({});
  expect(activeProfile(c).name).toBe('Generale');
});

const DIALS = Array.from({ length: 4 }, () => ({ inner: 7.4, outer: 13 }));

test('the sheet to print holds every graphic and escapes what the user typed', () => {
  const looks = defaultConfig().looks;
  looks.buttons[0].text = '<&>"';
  looks.knobs[0].text = '<b>';
  const sheet = wheelSheet(looks, DIALS);
  expect(sheet).toContain('&#60;&#38;&#62;&#34;');
  expect(sheet).toContain('&#60;b&#62;');
  for (const t of ['PIT', 'BOX', 'FFB', 'TC', 'ENG']) expect(sheet).toContain(`>${t}</text>`);
  expect(sheet).not.toMatch(/NaN|undefined/);
});

test('every ready-made button has a name or a symbol that exists', () => {
  for (const b of defaultConfig().looks.buttons) { expect(b.text || b.icon).toBeTruthy(); if (b.icon) expect(ICONS).toHaveProperty(b.icon); }
});

test('from version 2, untouched buttons take the new look and edited ones stay', () => {
  const old = { ...defaultConfig(), version: 2 } as unknown as { looks: { buttons: unknown[]; knobs?: unknown } };
  old.looks.buttons = [{ text: 'DRS', icon: '', color: '#c43527' }, { text: 'MIO', icon: '', color: '#00ff00' }, { text: 'RAD', icon: 'horn', color: '#d96212' }];
  delete old.looks.knobs;
  const { looks } = readConfig(old), now = defaultConfig().looks;
  expect(looks.buttons[0]).toEqual(now.buttons[0]);
  expect(looks.buttons[1]).toEqual({ text: 'MIO', icon: '', color: '#00ff00', split: '', ink: '' });
  expect(looks.buttons[2]).toMatchObject({ text: '', icon: 'horn' });
  expect(looks.knobs).toEqual(now.knobs);
});

test('a version 1 file keeps its profiles but not the old wheel’s buttons', () => {
  const old = { ...defaultConfig(), version: 1 };
  old.looks.buttons[0].text = 'OLD';
  old.looks.trim = '#00ff00';
  const c = readConfig(old);
  expect(c.version).toBe(5);
  expect(c.looks.buttons).toEqual(defaultConfig().looks.buttons);
  expect(c.looks.trim).toBe('#00ff00');
  expect(c.profiles).toEqual(old.profiles);
});

test('from version 3, untouched white panels follow the new model', () => {
  const old = { ...defaultConfig(), version: 3 };
  old.looks.trim = '#f4f4f2';
  old.looks.buttons[0].text = 'MIO';
  const { looks } = readConfig(old);
  expect(looks.trim).toBe('#33363b');
  expect(looks.buttons[0].text).toBe('MIO');
});

test('from version 4, knobs lose the numbers and keep their names', () => {
  const old = { ...defaultConfig(), version: 4 } as unknown as { looks: { trim: string; knobs: unknown[] } };
  old.looks.trim = '#f4f4f2';
  old.looks.knobs = [{ text: 'MIX', what: 'Miscela', scale: 'numbers', from: '#19c5d6', to: '#23a549', color: '#17181a' }, { text: 'FFB', what: 'Forza', scale: 'none' }];
  const { looks } = readConfig(old), now = defaultConfig().looks.knobs;
  expect(looks.knobs[0]).toEqual({ ...now[0], text: 'MIX', what: 'Miscela' });
  expect(looks.knobs[1].dial).toBe(false);
  expect(looks.knobs[2]).toEqual(now[2]);
  expect(looks.trim).toBe('#f4f4f2');
});
