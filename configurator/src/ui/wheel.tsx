import { useRef } from 'preact/hooks';
import { app, useApp, useFrame } from '../app';
import { buttonArt, dialArt, inkOn, svg, type Shape } from '../art';
import { SCALES, THEMES, withTheme, type ButtonLook, type KnobLook } from '../config';
import { wheelSheet, canDownload, download } from '../files';
import { ICONS } from '../icons';
import { COMMANDS, INPUTS, INTERNAL, KNOBS, actionName, inputBit, inputKey } from '../inputs';
import { has } from '../scene/model';
import { DISCS, dialSizes } from '../scene/rig';
import { Choice, Color, Section, Toggle } from './controls';

export function WheelPanel() {
  const a = useApp();
  const grid = useRef<HTMLDivElement>(null);
  useFrame(() => {
    const held = app.live?.inputs ?? 0;
    grid.current?.querySelectorAll<HTMLElement>('[data-bit]').forEach((e) => e.classList.toggle('held', (held & (1 << Number(e.dataset.bit))) !== 0));
  });
  const input = INPUTS[inputBit(a.input)];
  const n = /^btn(\d+)$/.exec(a.input);
  const action = a.values[inputKey(a.input)];
  const twins = action ? INPUTS.filter((i) => i.id !== a.input && a.values[inputKey(i.id)] === action) : [];
  const pick = (id: string) => { a.input = id; a.changed(); };
  const cell = (id: string, face: string, art?: Shape[]) => (
    <button class="input" data-bit={inputBit(id)} aria-pressed={a.input === id} onClick={() => pick(id)}>
      {art && <Art shapes={art} size={12} />}<b>{face}</b><span>{actionName(a.values[inputKey(id)])}</span>
    </button>
  );
  const looks = a.config.looks;
  const k = /^enc(\d)_(\w+)$/.exec(a.input), knob = k && looks.knobs[Number(k[1]) - 1];
  const title = knob?.text ? `${knob.text}, ${{ cw: 'girata a destra', ccw: 'girata a sinistra', push: 'premuta' }[k![2]]}` : input.name;
  return <>
    <Section title="Comandi del volante" note="Clicca un pulsante sul modello o qui sotto. Con il volante collegato basta premerlo.">
      <div ref={grid}>
        <div class="inputs four">{looks.buttons.map((b, i) => cell(`btn${i + 1}`, ICONS[b.icon]?.name ?? (b.text || `${i + 1}`), buttonArt(b)))}</div>
        <div class="inputs two">{cell('paddle_left', 'Paletta sinistra')}{cell('paddle_right', 'Paletta destra')}</div>
        {KNOBS.filter((k) => a.board?.known.has(inputKey(`enc${k}_cw`)) ?? true).map((k) => {
          const look = looks.knobs[k - 1];
          return <div class="knob" role="group" aria-label={`Manopola ${k}: ${look.what}`}>
            <Art shapes={[...dialArt(look, 7.4, 12), { path: 'M-6.600 0A6.600 6.600 0 1 0 6.600 0A6.600 6.600 0 1 0 -6.600 0Z', fill: look.color }, { path: 'M-.6 -6V-1.500H.6V-6Z', fill: inkOn(look.color) }]} size={12} />
            <p><b>{look.text || `Manopola ${k}`}</b><span>{look.what}</span></p>
            <div class="inputs three">{cell(`enc${k}_ccw`, 'Sinistra')}{cell(`enc${k}_push`, 'Premuta')}{cell(`enc${k}_cw`, 'Destra')}</div>
          </div>;
        })}
      </div>
    </Section>
    <Section title={title} note={n && !has(`button.${n[1]}`) ? 'Questo pulsante non c’è nel modello 3D.' : undefined}>
      <div class="field select">
        <label for="action">Cosa fa</label>
        <select id="action" value={action} onChange={(e) => a.set({ [inputKey(a.input)]: Number(e.currentTarget.value) })}>
          <option value={0}>Nessuna funzione</option>
          <optgroup label="Tasti per il gioco">{Array.from({ length: 32 }, (_, i) => <option value={i + 1}>Tasto {i + 1}</option>)}{COMMANDS.map(([v, name]) => <option value={v}>{name}</option>)}</optgroup>
          <optgroup label="Comandi del volante">{INTERNAL.map(([v, name]) => <option value={v}>{name}</option>)}</optgroup>
        </select>
        {twins.length > 0 && <p class="hint">Stessa funzione di: {twins.map((t) => t.name).join(', ')}.</p>}
      </div>
      {action >= 1 && action <= 32 && <p class="hint">Per il gioco è il tasto {action}: assegnalo nelle impostazioni dei comandi del gioco.</p>}
      {n && Number(n[1]) <= looks.buttons.length && <ButtonLookEditor index={Number(n[1]) - 1} />}
      {k && <KnobLookEditor index={Number(k[1]) - 1} />}
    </Section>
    <Section title="Colori del volante">
      <div class="row">{(Object.keys(THEMES) as (keyof typeof THEMES)[]).map((t) => <button onClick={() => a.setLooks((l) => withTheme(l, t), `theme ${t}`)}>{THEMES[t].name}</button>)}</div>
      <p class="hint">Cambia i colori di pulsanti, ghiere e manopole. Scritte, simboli e funzioni restano.</p>
      <Color id="c-trim" label="Inserti" value={looks.trim} onChange={(trim) => a.setLooks((l) => ({ ...l, trim }), 'trim')} />
      <Color id="c-grip" label="Impugnature" value={looks.grip} onChange={(grip) => a.setLooks((l) => ({ ...l, grip }), 'grip')} />
      <Color id="c-face" label="Mascherina" value={looks.face} onChange={(face) => a.setLooks((l) => ({ ...l, face }), 'face')} />
      {canDownload && <div class="row"><button onClick={() => download('grafica-sim-race-pro-2.svg', wheelSheet(looks, dialSizes(), DISCS), 'image/svg+xml')}>Scarica pulsanti, ghiere e targhette da stampare (SVG)</button></div>}
    </Section>
  </>;
}

/** The control's graphics, drawn as on the wheel. */
const Art = ({ shapes, size }: { shapes: Shape[]; size: number }) =>
  <svg class="art" viewBox={`${-size} ${-size} ${size * 2} ${size * 2}`} aria-hidden="true" dangerouslySetInnerHTML={{ __html: svg(shapes) }} />;

function ButtonLookEditor({ index }: { index: number }) {
  const a = useApp();
  const look = a.config.looks.buttons[index];
  const edit = (change: Partial<ButtonLook>, what: string) =>
    a.setLooks((l) => ({ ...l, buttons: l.buttons.map((b, i) => (i === index ? { ...b, ...change } : b)) }), `button${index}${what}`);
  return <>
    <div class="field select">
      <label for="legend">Scritta (fino a 4 lettere, anche vuota)</label>
      <input type="text" id="legend" maxLength={4} value={look.text} onInput={(e) => edit({ text: e.currentTarget.value.toUpperCase() }, 'text')} />
    </div>
    <div class="icons" role="group" aria-label="Simbolo">
      <button class="wide" aria-pressed={!look.icon} onClick={() => edit({ icon: '' }, 'icon')}>Nessun simbolo</button>
      {Object.entries(ICONS).map(([id, icon]) => (
        <button aria-pressed={look.icon === id} title={icon.name} aria-label={icon.name} onClick={() => edit({ icon: id }, 'icon')}>
          <svg viewBox="0 0 24 24" aria-hidden="true"><path fill-rule="evenodd" d={icon.path} /></svg>
        </button>
      ))}
    </div>
    <Color id="c-button" label="Colore" value={look.color} onChange={(color) => edit({ color }, 'color')} />
    <Toggle id="split" label="Metà sotto di un altro colore" on={!!look.split} onChange={(on) => edit({ split: on ? '#f5d50a' : '' }, 'half')} />
    {look.split && <Color id="c-split" label="Metà sotto" value={look.split} onChange={(split) => edit({ split }, 'split')} />}
    <Toggle id="ink" label="Scelgo io il colore della scritta" on={!!look.ink} onChange={(on) => edit({ ink: on ? inkOn(look.color) : '' }, 'own')} />
    {look.ink && <Color id="c-ink" label="Scritta" value={look.ink} onChange={(ink) => edit({ ink }, 'ink')} />}
  </>;
}

function KnobLookEditor({ index }: { index: number }) {
  const a = useApp();
  const look = a.config.looks.knobs[index];
  const edit = (change: Partial<KnobLook>, what: string) =>
    a.setLooks((l) => ({ ...l, knobs: l.knobs.map((k, i) => (i === index ? { ...k, ...change } : k)) }), `knob${index}${what}`);
  return <>
    <div class="field select">
      <label for="knob-name">Nome sulla targhetta (fino a 5 lettere)</label>
      <input type="text" id="knob-name" maxLength={5} value={look.text} onInput={(e) => edit({ text: e.currentTarget.value.toUpperCase() }, 'text')} />
    </div>
    <div class="field select">
      <label for="knob-what">Che cosa regola</label>
      <input type="text" id="knob-what" maxLength={40} value={look.what} onInput={(e) => edit({ what: e.currentTarget.value }, 'what')} />
    </div>
    <h3>Ghiera graduata</h3>
    <Choice label="Ghiera graduata" value={look.scale} options={Object.entries(SCALES) as [KnobLook['scale'], string][]} onChange={(scale) => edit({ scale }, 'scale')} />
    {look.scale !== 'none' && <>
      <Color id="c-from" label="Primo colore" value={look.from} onChange={(from) => edit({ from }, 'from')} />
      <Color id="c-to" label="Ultimo colore" value={look.to} onChange={(to) => edit({ to }, 'to')} />
      <p class="hint">La manopola gira senza fine corsa: la ghiera fa da riferimento, il valore esatto lo mostra il gioco.</p>
    </>}
    <Color id="c-knob" label="Manopola" value={look.color} onChange={(color) => edit({ color }, 'color')} />
  </>;
}
