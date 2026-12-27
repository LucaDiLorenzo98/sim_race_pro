import { useRef } from 'preact/hooks';
import { app, useApp, useFrame } from '../app';
import { FACES, PEDALS, PEDAL_LIMITS, maxOffset, type FaceStyle, type PedalId, type PedalLook } from '../config';
import { BoardAction } from '../device/protocol';
import { canDownload, download, faceStl } from '../files';
import { Choice, Color, Param, Section, Slider, Toggle } from './controls';
import { CurveEditor } from './graphs';

export const PEDAL_NAMES: Record<PedalId, string> = { throttle: 'Acceleratore', brake: 'Freno', clutch: 'Frizione' };
const PRESETS: [string, number[]][] = [['Lineare', [0, 0.25, 0.5, 0.75, 1]], ['Dolce', [0, 0.12, 0.32, 0.62, 1]], ['Pronta', [0, 0.4, 0.68, 0.87, 1]], ['A S', [0, 0.14, 0.5, 0.86, 1]]];

export function PedalsPanel() {
  const a = useApp();
  const id = a.pedal, index = PEDALS.indexOf(id), v = a.values, look = a.config.looks.pedals[id];
  const raw = useRef<HTMLOutputElement>(null);
  useFrame(() => { if (raw.current && app.live) raw.current.textContent = String(app.live.raw[index]); });
  const setLook = (change: Partial<PedalLook>, what: string) =>
    a.setLooks((l) => ({ ...l, pedals: { ...l.pedals, [id]: { ...l.pedals[id], ...change } } }), `pedal ${id} ${what}`);
  const force = v[`${id}.mode`] === 1;
  const own = look.style === 'ribbed' || look.style === 'drilled' || look.style === 'rally' ? look.style : null;
  return <>
    <Choice label="Pedale" value={id} options={PEDALS.map((p) => [p, PEDAL_NAMES[p]])} onChange={(p) => { a.pedal = p; a.changed(); }} />
    {id === 'clutch' && <Toggle id="installed" label="Modulo frizione montato" on={look.installed} onChange={(installed) => setLook({ installed }, 'installed')} />}
    <Section title="Risposta" note="Trascina i cinque punti. Il punto rosso è il tuo piede adesso.">
      <CurveEditor pedal={id} key={id} />
      <div class="choice" role="group" aria-label="Curve pronte">
        {PRESETS.map(([name, c]) => <button onClick={() => a.set({ [`${id}.curve_0`]: c[0], [`${id}.curve_25`]: c[1], [`${id}.curve_50`]: c[2], [`${id}.curve_75`]: c[3], [`${id}.curve_100`]: c[4] })}>{name}</button>)}
      </div>
      {force && <Param k={`${id}.max_force_kg`} label="Forza per frenare al 100%" unit="kg" max={100} />}
      <Param k={`${id}.deadzone_low`} label="Zona morta iniziale" unit="%" scale={100} max={0.3} />
      <Param k={`${id}.deadzone_high`} label="Zona morta finale" unit="%" scale={100} max={0.3} />
      {id !== 'clutch' && <><Param k={`${id}.vibration`} label="Vibrazione" unit="%" scale={100} />
        <div class="row"><button onClick={() => a.action(BoardAction.TestVibration, index)}>Prova la vibrazione</button></div></>}
    </Section>
    <Section title="Stile e misure" note="Aspetto della faccia del pedale, per vederla e provarla sul modello.">
      <Choice<FaceStyle> label="Faccia" value={look.style} options={(Object.keys(FACES) as FaceStyle[]).map((s) => [s, FACES[s].name])}
        onChange={(style) => setLook({ style, width: FACES[style].width, height: FACES[style].height, offset: 0 }, 'style')} />
      <Slider id="face-width" label="Larghezza" unit="mm" step={1} min={PEDAL_LIMITS.width[0]} max={PEDAL_LIMITS.width[1]} value={look.width} reset={FACES[look.style].width} onChange={(width) => setLook({ width }, 'width')} />
      <Slider id="face-height" label="Altezza" unit="mm" step={1} min={PEDAL_LIMITS.height[0]} max={PEDAL_LIMITS.height[1]} value={look.height} reset={FACES[look.style].height} onChange={(height) => setLook({ height, offset: Math.max(-maxOffset(height), Math.min(maxOffset(height), look.offset)) }, 'height')} />
      <Slider id="face-offset" label="Posizione in verticale" unit="mm" step={1} min={-maxOffset(look.height)} max={maxOffset(look.height)} value={look.offset} reset={0} onChange={(offset) => setLook({ offset }, 'offset')} />
      <Color id="c-pedal" label="Colore" value={look.color} onChange={(color) => setLook({ color }, 'color')} />
      {canDownload && own && <div class="row"><button onClick={() => download(`faccia-${id}-${look.width}x${look.height}.stl`, faceStl(own, look.width, look.height, look.offset) as DataView<ArrayBuffer>, 'model/stl')}>Scarica la faccia da stampare (STL)</button></div>}
    </Section>
    <Section title="Sensore" note="Riguarda i pezzi montati: vale per tutti i profili.">
      <Choice label="Tipo di sensore" value={force ? 'force' : 'travel'} options={[['travel', 'Corsa (sensore Hall)'], ['force', 'Forza (cella di carico)']]} onChange={(t) => a.set({ [`${id}.mode`]: t === 'force' ? 1 : 0 })} />
      <p class="reading">Valore del sensore adesso <output ref={raw}>0</output></p>
      <div class="row">
        <button onClick={() => a.action(BoardAction.PedalRestStore, index, 'Posizione di riposo registrata.')}>È a riposo: registra</button>
        {!force && <button onClick={() => a.action(BoardAction.PedalFullStore, index, 'Fondo corsa registrato.')}>È a fondo: registra</button>}
      </div>
      <Param k={`${id}.raw_min`} label="Valore a riposo" step={10} />
      {force ? <Param k={`${id}.counts_per_kg`} label="Punti per kg" min={-3000} max={3000} hint="Appoggia un peso noto e dividi la differenza del valore per i kg." />
        : <Param k={`${id}.raw_max`} label="Valore a fondo corsa" step={10} hint="Se è più basso di quello a riposo, il pedale è invertito." />}
      <Param k={`${id}.filter_hz`} label="Filtro" unit="Hz" step={5} />
    </Section>
  </>;
}
