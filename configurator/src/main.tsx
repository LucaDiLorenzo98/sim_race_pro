import '@fontsource-variable/saira/wght.css';
import '@fontsource/saira-semi-condensed/latin-700.css';
import '@fontsource/saira-semi-condensed/latin-800.css';
import './style.css';
import { render } from 'preact';
import { useEffect, useRef, useState } from 'preact/hooks';
import { app, useApp, useFrame, type Tab } from './app';
import { PEDALS } from './config';
import { BoardAction, LiveFlag } from './device/protocol';
import { INPUTS, KNOBS, inputBit } from './inputs';
import { gearText } from './scene/dash';
import { RigScene, type View } from './scene/rig';
import { ForcePanel } from './ui/force';
import { BoardPanel, ProfilesPanel, ScreenPanel } from './ui/others';
import { PEDAL_NAMES, PedalsPanel } from './ui/pedals';
import { WheelPanel } from './ui/wheel';

const TABS: [Tab, string, View, () => preact.JSX.Element][] = [
  ['wheel', 'Volante', 'wheel', WheelPanel], ['force', 'Forza', 'wheel', ForcePanel], ['pedals', 'Pedali', 'pedals', PedalsPanel],
  ['screen', 'Schermo', 'wheel', ScreenPanel], ['profiles', 'Profili', 'all', ProfilesPanel], ['board', 'Scheda', 'all', BoardPanel],
];

function Stage() {
  const a = useApp();
  const canvas = useRef<HTMLCanvasElement>(null), scene = useRef<RigScene | null>(null);
  const angle = useRef<HTMLOutputElement>(null), gear = useRef<HTMLOutputElement>(null), bars = useRef<HTMLDivElement>(null);
  const lastInputs = useRef(0);
  const [view, setView] = useState<View>('all');
  const [broken, setBroken] = useState(false);
  const show = (v: View) => { setView(v); scene.current?.setView(v); };

  useEffect(() => {
    try {
      const s = new RigScene(canvas.current!);
      scene.current = s;
      s.onPick = (t) => {
        if (t.kind === 'input') { app.tab = 'wheel'; app.input = t.id; } else { app.tab = 'pedals'; app.pedal = t.id; }
        app.changed();
      };
      s.onHold = (id) => app.hold(id === null ? null : inputBit(id));
      if (import.meta.env.DEV) Object.assign(window, { rigScene: s });
    } catch { setBroken(true); }
  }, []);
  // The view follows the page being edited.
  useEffect(() => { show(TABS.find(([t]) => t === a.tab)![2]); }, [a.tab]);

  useFrame(() => {
    app.tick();
    const live = app.live, s = scene.current;
    if (live && app.tab === 'wheel' && !app.simulated) {
      const down = live.inputs & ~lastInputs.current, bit = Math.log2(down & -down);
      if (down && INPUTS[bit]) { app.input = INPUTS[bit].id; app.changed(); }
    }
    lastInputs.current = live?.inputs ?? 0;
    if (s && !document.hidden) {
      s.setLooks(app.config.looks);
      s.select(app.tab === 'wheel' ? app.input : '');
      s.render(live, app.telemetry, app.values, live?.page ?? 0, app.vibrationTest);
    }
    if (angle.current) angle.current.textContent = `${Math.round(live?.angle ?? 0)}°`;
    if (gear.current) gear.current.textContent = app.telemetry ? `${gearText(app.telemetry.gear)}  ${Math.round(app.telemetry.speed)} km/h` : '';
    bars.current?.querySelectorAll<HTMLElement>('i').forEach((e, i) => { e.style.transform = `scaleY(${live?.out[i] ?? 0})`; });
  });

  const limit = a.values['steer.range_deg'] / 2;
  return (
    <div class="stage">
      <canvas ref={canvas} aria-label="Modello 3D: trascina per girarlo, clicca un pulsante o un pedale per configurarlo" />
      {broken && <p class="broken">Questo computer non può mostrare il modello 3D. Tutte le impostazioni funzionano comunque.</p>}
      <div class="views" role="group" aria-label="Inquadratura">
        {([['all', 'Tutto'], ['wheel', 'Volante'], ['pedals', 'Pedali']] as [View, string][]).map(([v, name]) => <button aria-pressed={view === v} onClick={() => show(v)}>{name}</button>)}
        {a.simulated && <button onClick={() => a.toggleAttached()}>{a.attached ? 'Sgancia' : 'Aggancia'}</button>}
      </div>
      <div class="gauges">
        <output class="big" ref={angle}>0°</output>
        <output ref={gear} />
        <div class="bars" ref={bars}>{PEDALS.map((p) => <span class={p}><b><i /></b>{PEDAL_NAMES[p]}</span>)}</div>
      </div>
      {a.simulated && <div class={a.demo ? 'drive' : 'drive open'}>
        <label><input type="checkbox" role="switch" id="demo" checked={a.demo} onChange={(e) => a.setDemo(e.currentTarget.checked)} />Giro di prova</label>
        {!a.demo && <>
          <label class="slide">Sterzo<input type="range" id="d-steer" min={-limit - 15} max={limit + 15} value={a.driver?.steerDeg ?? 0} onInput={(e) => a.steerBy(Number(e.currentTarget.value))} /></label>
          {PEDALS.map((p, i) => <label class="slide">{PEDAL_NAMES[p]}<input type="range" id={`d-${p}`} min={0} max={100} value={(a.driver?.feet[i] ?? 0) * 100} onInput={(e) => a.press(i, Number(e.currentTarget.value) / 100)} /></label>)}
          <span class="knobs">{KNOBS.map((k) => k - 1).map((n) => { const name = a.config.looks.knobs[n].text || `Manopola ${n + 1}`; return <span>{name}<button aria-label={`${name} a sinistra`} onClick={() => a.turnEncoder(n, false)}>⟲</button><button aria-label={`${name} a destra`} onClick={() => a.turnEncoder(n, true)}>⟳</button></span>; })}</span>
        </>}
      </div>}
    </div>
  );
}

function Header() {
  const a = useApp();
  const stopped = useRef(false), stop = useRef<HTMLButtonElement>(null), save = useRef<HTMLButtonElement>(null);
  useFrame(() => {
    const flags = app.live?.flags ?? 0;
    const off = (flags & LiveFlag.UserStop) !== 0;
    if (off !== stopped.current && stop.current) { stopped.current = off; stop.current.textContent = off ? 'Riattiva il motore' : 'Ferma il motore'; stop.current.classList.toggle('on', off); }
    if (save.current) save.current.disabled = (flags & LiveFlag.Unsaved) === 0;
  });
  return (
    <header>
      <h1>SIM Race PRO 2</h1>
      <p class={a.simulated ? 'link' : 'link usb'}>{a.connecting ? 'Collegamento…' : a.simulated ? 'Volante simulato' : 'Volante collegato'}</p>
      <select id="profile" aria-label="Profilo in uso" value={a.config.active} onChange={(e) => a.setConfig({ active: e.currentTarget.value }, 'active')}>
        {a.config.profiles.map((p) => <option value={p.id}>{p.name}{p.game && ` · ${p.game}`}</option>)}
      </select>
      <div class="tools">
        <button disabled={!a.canUndo} onClick={() => a.undo()} aria-label="Annulla" title="Annulla (Ctrl+Z)">↶</button>
        <button disabled={!a.canRedo} onClick={() => a.redo()} aria-label="Ripeti" title="Ripeti (Ctrl+Y)">↷</button>
        <button ref={stop} class="stop" onClick={() => a.action(stopped.current ? BoardAction.TorqueOn : BoardAction.TorqueOff)}>Ferma il motore</button>
        <button ref={save} class="main" onClick={() => a.save()}>Salva nella scheda</button>
      </div>
    </header>
  );
}

function Root() {
  const a = useApp();
  const Panel = TABS.find(([t]) => t === a.tab)![3];
  useEffect(() => {
    const key = (e: KeyboardEvent) => {
      if (!(e.ctrlKey || e.metaKey) || (e.target as HTMLElement).matches('input[type=text], textarea')) return;
      const k = e.key.toLowerCase();
      if (k === 'z' || k === 'y') { e.preventDefault(); if (k === 'y' || e.shiftKey) app.redo(); else app.undo(); }
    };
    addEventListener('keydown', key);
    return () => removeEventListener('keydown', key);
  }, []);
  return <>
    <Header />
    <main>
      <Stage />
      <div class="panel">
        <nav aria-label="Sezioni">{TABS.map(([t, name]) => <button aria-current={a.tab === t ? 'page' : undefined} onClick={() => { a.tab = t; a.changed(); }}>{name}</button>)}</nav>
        <div class="page" key={a.tab}><Panel /></div>
      </div>
    </main>
    <div class="notice" role="status">{a.notice && <p class={a.notice.bad ? 'bad' : ''}>{a.notice.text}</p>}</div>
  </>;
}

void app.start();
const mount = document.getElementById('app')!;
mount.textContent = '';
render(<Root />, mount);
