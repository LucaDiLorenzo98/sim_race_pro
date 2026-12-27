import type { ComponentChildren } from 'preact';
import { useEffect, useRef } from 'preact/hooks';
import { app, useApp } from '../app';
import { PARAMS, type ParamKey } from '../device/params';

export function Section(p: { title: string; note?: ComponentChildren; children: ComponentChildren }) {
  return <section><h2>{p.title}</h2>{p.note && <p class="note">{p.note}</p>}{p.children}</section>;
}

interface SliderProps { label: string; value: number; min: number; max: number; step: number; unit?: string; hint?: string; reset?: number; disabled?: boolean; onChange: (v: number) => void; id: string }

export function Slider(p: SliderProps) {
  const digits = p.step >= 1 ? 0 : p.step >= 0.1 ? 1 : 2;
  const shown = p.value.toFixed(digits);
  const enter = (e: Event) => {
    const box = e.currentTarget as HTMLInputElement;
    const v = Number(box.value.replace(',', '.'));
    if (box.value.trim() && Number.isFinite(v)) p.onChange(Math.min(p.max, Math.max(p.min, v)));
    else box.value = shown;
  };
  const changed = p.reset !== undefined && Math.abs(p.reset - p.value) > p.step / 2;
  return (
    <div class={p.disabled ? 'field off' : 'field'}>
      <label for={p.id}>{p.label}</label>
      {changed && <button class="reset" title={`Torna a ${p.reset!.toFixed(digits)}`} aria-label={`${p.label}: torna al valore iniziale`} onClick={() => p.onChange(p.reset!)}>↺</button>}
      <span class="value">
        <input type="text" inputMode="decimal" id={`${p.id}-n`} aria-label={`${p.label}, valore`} value={shown} disabled={p.disabled} onChange={enter} />
        {p.unit && <i>{p.unit}</i>}
      </span>
      <input type="range" id={p.id} min={p.min} max={p.max} step={p.step} value={p.value} disabled={p.disabled}
        style={{ '--k': `${((p.value - p.min) / (p.max - p.min)) * 100}%` }}
        onInput={(e) => p.onChange(Number(e.currentTarget.value))} />
      {p.hint && <p class="hint">{p.hint}</p>}
    </div>
  );
}

/** A slider on one board setting. `scale` turns the stored value into the shown one. */
export function Param(p: { k: ParamKey; label: string; unit?: string; hint?: string; scale?: number; step?: number; min?: number; max?: number; disabled?: boolean }) {
  const { values } = useApp();
  const d = PARAMS[p.k], scale = p.scale ?? 1;
  return <Slider id={`p-${p.k.replace('.', '-')}`} label={p.label} unit={p.unit} hint={p.hint} disabled={p.disabled} step={p.step ?? 1}
    min={(p.min ?? d.min) * scale} max={(p.max ?? d.max) * scale} value={values[p.k] * scale} reset={d.def * scale}
    onChange={(v) => app.set({ [p.k]: v / scale })} />;
}

export function Toggle(p: { id: string; label: string; on: boolean; hint?: string; onChange: (on: boolean) => void }) {
  return (
    <div class="field toggle">
      <input type="checkbox" role="switch" id={p.id} checked={p.on} onChange={(e) => p.onChange(e.currentTarget.checked)} />
      <label for={p.id}>{p.label}</label>
      {p.hint && <p class="hint">{p.hint}</p>}
    </div>
  );
}
export function ParamToggle(p: { k: ParamKey; label: string; hint?: string }) {
  const a = useApp();
  return <Toggle id={`p-${p.k.replace('.', '-')}`} label={p.label} hint={p.hint} on={a.values[p.k] === 1} onChange={(on) => a.set({ [p.k]: on ? 1 : 0 })} />;
}

export function Choice<T extends string>(p: { label: string; value: T; options: [T, string][]; onChange: (v: T) => void }) {
  return (
    <div class="choice" role="group" aria-label={p.label}>
      {p.options.map(([v, name]) => <button aria-pressed={v === p.value} onClick={() => p.onChange(v)}>{name}</button>)}
    </div>
  );
}

const SWATCHES = [['#f4f4f2', 'Bianco'], ['#17181a', 'Nero'], ['#c4161c', 'Rosso'], ['#1f57c3', 'Blu'], ['#f2b705', 'Giallo'], ['#1f8a45', 'Verde'], ['#e8641b', 'Arancio'], ['#8d8f92', 'Alluminio']];
export function Color(p: { id: string; label: string; value: string; onChange: (v: string) => void }) {
  return (
    <div class="color" role="group" aria-label={p.label}>
      <span>{p.label}</span>
      {SWATCHES.map(([c, name]) => <button style={{ background: c }} title={name} aria-label={`${p.label}: ${name}`} aria-pressed={c === p.value} onClick={() => p.onChange(c)} />)}
      <input type="color" id={p.id} aria-label={`${p.label}: altro colore`} title="Altro colore" value={p.value} onInput={(e) => p.onChange(e.currentTarget.value)} />
    </div>
  );
}

export function Dialog(p: { title: string; children: ComponentChildren; confirm?: string; danger?: boolean; onConfirm?: () => void; onClose: () => void }) {
  const ref = useRef<HTMLDialogElement>(null);
  useEffect(() => { ref.current?.showModal(); }, []);
  return (
    <dialog ref={ref} onClose={p.onClose} aria-label={p.title}>
      <h2>{p.title}</h2>
      {p.children}
      <div class="row end">
        <button onClick={() => ref.current?.close()}>{p.confirm ? 'Annulla' : 'Chiudi'}</button>
        {p.confirm && <button class={p.danger ? 'danger' : 'main'} onClick={() => { p.onConfirm?.(); ref.current?.close(); }}>{p.confirm}</button>}
      </div>
    </dialog>
  );
}
