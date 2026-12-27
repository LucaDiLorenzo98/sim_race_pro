import { useRef } from 'preact/hooks';
import { app, useApp, useFrame } from '../app';
import { BUTTON_COUNT, type ButtonLook } from '../config';
import { buttonSheet, canDownload, download } from '../files';
import { ICONS } from '../icons';
import { COMMANDS, INPUTS, INTERNAL, KNOBS, actionName, inputBit, inputKey } from '../inputs';
import { has } from '../scene/model';
import { Color, Section } from './controls';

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
  const cell = (id: string, face: string, color?: string) => (
    <button class="input" data-bit={inputBit(id)} aria-pressed={a.input === id} onClick={() => pick(id)}>
      <b style={color ? { '--cap': color } : undefined} class={color ? 'cap' : ''}>{face}</b><span>{actionName(a.values[inputKey(id)])}</span>
    </button>
  );
  const looks = a.config.looks;
  return <>
    <Section title="Comandi del volante" note="Clicca un pulsante sul modello o qui sotto. Con il volante collegato basta premerlo.">
      <div ref={grid}>
        <div class="inputs four">{looks.buttons.map((b, i) => cell(`btn${i + 1}`, ICONS[b.icon]?.name ?? (b.text || `${i + 1}`), b.color))}</div>
        <div class="inputs two">{cell('paddle_left', 'Paletta sinistra')}{cell('paddle_right', 'Paletta destra')}</div>
        <div class="inputs three">{KNOBS.filter((k) => a.board?.known.has(inputKey(`enc${k}_cw`)) ?? true).flatMap((k) => [cell(`enc${k}_ccw`, `Manopola ${k} ⟲`), cell(`enc${k}_push`, `Manopola ${k} premuta`), cell(`enc${k}_cw`, `Manopola ${k} ⟳`)])}</div>
      </div>
    </Section>
    <Section title={input.name} note={n && !has(`button.${n[1]}`) ? 'Questo pulsante non c’è nel modello 3D.' : undefined}>
      <div class="field select">
        <label for="action">Cosa fa</label>
        <select id="action" value={action} onChange={(e) => a.set({ [inputKey(a.input)]: Number(e.currentTarget.value) })}>
          <option value={0}>Nessuna funzione</option>
          <optgroup label="Tasti per il gioco">{Array.from({ length: 32 }, (_, i) => <option value={i + 1}>Tasto {i + 1}</option>)}{COMMANDS.map(([v, name]) => <option value={v}>{name}</option>)}</optgroup>
          <optgroup label="Comandi del volante">{INTERNAL.map(([v, name]) => <option value={v}>{name}</option>)}</optgroup>
        </select>
        {twins.length > 0 && <p class="hint">Stessa funzione di: {twins.map((t) => t.name).join(', ')}.</p>}
      </div>
      {n && <ButtonLookEditor index={Number(n[1]) - 1} />}
    </Section>
    <Section title="Colori del volante">
      <Color id="c-trim" label="Inserti" value={looks.trim} onChange={(trim) => a.setLooks((l) => ({ ...l, trim }), 'trim')} />
      <Color id="c-grip" label="Impugnature" value={looks.grip} onChange={(grip) => a.setLooks((l) => ({ ...l, grip }), 'grip')} />
      <Color id="c-face" label="Mascherina" value={looks.face} onChange={(face) => a.setLooks((l) => ({ ...l, face }), 'face')} />
      {canDownload && <div class="row"><button onClick={() => download('pulsanti-sim-race-pro-2.svg', buttonSheet(looks), 'image/svg+xml')}>Scarica la grafica dei {BUTTON_COUNT} pulsanti (SVG)</button></div>}
    </Section>
  </>;
}

function ButtonLookEditor({ index }: { index: number }) {
  const a = useApp();
  const look = a.config.looks.buttons[index];
  const edit = (change: Partial<ButtonLook>, what: string) =>
    a.setLooks((l) => ({ ...l, buttons: l.buttons.map((b, i) => (i === index ? { ...b, ...change } : b)) }), `button${index}${what}`);
  return <>
    <div class="field select">
      <label for="legend">Scritta (fino a 4 lettere)</label>
      <input type="text" id="legend" maxLength={4} value={look.text} onInput={(e) => edit({ text: e.currentTarget.value.toUpperCase(), icon: '' }, 'text')} />
    </div>
    <div class="icons" role="group" aria-label="Simbolo al posto della scritta">
      <button aria-pressed={!look.icon} onClick={() => edit({ icon: '' }, 'icon')}>Scritta</button>
      {Object.entries(ICONS).map(([id, icon]) => (
        <button aria-pressed={look.icon === id} title={icon.name} aria-label={icon.name} onClick={() => edit({ icon: id }, 'icon')}>
          <svg viewBox="0 0 24 24" aria-hidden="true"><path fill-rule="evenodd" d={icon.path} /></svg>
        </button>
      ))}
    </div>
    <Color id="c-button" label="Colore" value={look.color} onChange={(color) => edit({ color }, 'color')} />
  </>;
}
