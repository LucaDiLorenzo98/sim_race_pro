import { useRef, useState } from 'preact/hooks';
import { app, useApp, useFrame } from '../app';
import { GAMES, newId, newProfile, readProfile, type Profile } from '../config';
import { BoardAction, BoardState, LiveFlag } from '../device/protocol';
import { canDownload, download } from '../files';
import { PAGES } from '../scene/dash';
import { Choice, Dialog, Param, ParamToggle, Section, Toggle } from './controls';
import { DashPreview } from './graphs';

export function ScreenPanel() {
  const a = useApp();
  return <>
    <Section title="Schermo da 5 pollici" note="Anteprima di quello che mostrerà lo schermo della v2. Sul modello è riportata nel display della v1.">
      <DashPreview />
      <Choice label="Pagina" value={String(a.values['display.page'])} options={PAGES.map((p, i) => [String(i), p])} onChange={(p) => a.set({ 'display.page': Number(p) })} />
      <Param k="display.brightness" label="Luminosità" unit="%" />
    </Section>
    <Section title="Luci di cambiata">
      <Param k="leds.start" label="Prima luce" unit="% dei giri" scale={100} />
      <Param k="leds.blink" label="Lampeggio: cambia marcia" unit="% dei giri" scale={100} />
      <Param k="leds.brightness" label="Luminosità" unit="%" scale={100} />
    </Section>
  </>;
}

export function ProfilesPanel() {
  const a = useApp();
  const { config } = a;
  const [sharing, share] = useState<Profile | null>(null);
  const [removing, remove] = useState<Profile | null>(null);
  const file = useRef<HTMLInputElement>(null);
  const edit = (id: string, change: Partial<Profile>) => a.setConfig({ profiles: config.profiles.map((p) => (p.id === id ? { ...p, ...change } : p)) }, `profile ${id} ${Object.keys(change)}`);
  const add = (p: Profile) => a.setConfig({ profiles: [...config.profiles, p], active: p.id }, `add ${p.id}`);
  const open = async (f: File | undefined) => {
    if (!f) return;
    let p: Profile | null = null;
    try { p = readProfile(JSON.parse(await f.text())); } catch { /* reported below */ }
    if (p) { add({ ...p, id: newId() }); a.say(`Aggiunto il profilo ${p.name}.`); } else a.say('Questo file non contiene un profilo.', true);
  };
  return <>
    <Section title="Profili" note="Ogni profilo ha la sua forza, sensibilità, curve dei pedali, funzioni dei pulsanti e schermo.">
      <Toggle id="auto" label="Cambia profilo quando parte un gioco" on={config.autoSwitch} onChange={(autoSwitch) => a.setConfig({ autoSwitch }, 'auto')} />
      <ul class="profiles">
        {config.profiles.map((p) => (
          <li key={p.id} class={p.id === config.active ? 'on' : ''}>
            <input type="text" id={`name-${p.id}`} aria-label="Nome del profilo" maxLength={40} value={p.name} onChange={(e) => edit(p.id, { name: e.currentTarget.value.trim() || p.name })} />
            <select id={`game-${p.id}`} aria-label={`Gioco di ${p.name}`} value={p.game} onChange={(e) => edit(p.id, { game: e.currentTarget.value })}>
              <option value="">Nessun gioco</option>{GAMES.map((g) => <option value={g}>{g}</option>)}
            </select>
            <div class="row">
              <button aria-pressed={p.id === config.active} onClick={() => a.setConfig({ active: p.id }, 'active')}>{p.id === config.active ? 'In uso' : 'Usa'}</button>
              <button onClick={() => add({ ...p, id: newId(), name: `${p.name} copia`.slice(0, 40), game: '' })}>Duplica</button>
              <button onClick={() => (canDownload ? download(`${p.name}.json`, JSON.stringify(p, null, 2), 'application/json') : share(p))}>Esporta</button>
              {config.profiles.length > 1 && <button onClick={() => remove(p)}>Elimina</button>}
            </div>
          </li>
        ))}
      </ul>
      <div class="row">
        <button onClick={() => add(newProfile('Nuovo profilo'))}>Nuovo profilo</button>
        <button onClick={() => file.current?.click()}>Importa da file</button>
        <input type="file" ref={file} hidden accept=".json,application/json" onChange={(e) => { void open(e.currentTarget.files?.[0]); e.currentTarget.value = ''; }} />
      </div>
    </Section>
    {removing && <Dialog title={`Eliminare ${removing.name}?`} confirm="Elimina" danger onClose={() => remove(null)}
      onConfirm={() => { const rest = config.profiles.filter((p) => p.id !== removing.id); a.setConfig({ profiles: rest, active: config.active === removing.id ? rest[0].id : config.active }, 'remove'); }}>
      <p>Puoi ancora recuperarlo con Annulla finché il programma resta aperto.</p>
    </Dialog>}
    {sharing && <Dialog title={`Profilo ${sharing.name}`} onClose={() => share(null)}>
      <p>Copia questo testo in un file .json: si importa con «Importa da file».</p>
      <textarea id="share" readOnly rows={8} onFocus={(e) => e.currentTarget.select()}>{JSON.stringify(sharing, null, 2)}</textarea>
    </Dialog>}
  </>;
}

const STATES: Record<number, string> = {
  [BoardState.Boot]: 'In avvio', [BoardState.Disabled]: 'Motore spento', [BoardState.Calibrating]: 'Calibrazione in corso',
  [BoardState.Aligning]: 'Allineamento', [BoardState.Active]: 'Motore attivo', [BoardState.Fault]: 'Fermo per un errore',
};
const FAULTS = ['Manca la tensione al motore, o il fungo di emergenza è premuto', 'Tensione troppo alta', 'Corrente troppo alta', 'Errore del circuito del motore',
  'Scheda troppo calda', 'Errore dell’encoder', 'Volante troppo veloce', 'Il volante non ha seguito il motore: era bloccato o tenuto', 'Calibrazione non riuscita',
  'Il controllo del motore è in ritardo', 'Impostazioni in memoria illeggibili: uso quelle iniziali'];

export function BoardPanel() {
  const a = useApp();
  const [asking, ask] = useState<'calibrate' | 'enable' | 'bench' | 'factory' | null>(null);
  const cells = useRef<HTMLDListElement>(null);
  const live = a.live;
  useFrame(() => {
    const l = app.live, box = cells.current;
    if (!l || !box) return;
    const show = [STATES[l.state] ?? '', `${l.vbus.toFixed(1)} V`, `${Math.abs(l.current).toFixed(1)} A`, `${l.temp} °C`, l.flags & LiveFlag.WheelAttached ? 'Agganciato' : 'Sganciato', l.state === BoardState.Calibrating ? `${l.calProgress}%` : app.values['cal.valid'] ? 'Fatta' : 'Da fare'];
    box.querySelectorAll('dd').forEach((e, i) => { if (e.textContent !== show[i]) e.textContent = show[i]; });
  });
  const faults = FAULTS.filter((_, i) => live && live.faults & (1 << i));
  return <>
    <Section title={a.simulated ? 'Scheda simulata' : a.board?.hello?.name ?? 'Scheda'} note={a.simulated ? 'Nessun volante collegato. Tutto funziona su una scheda finta, che non ha un motore vero.' : `Firmware ${a.board?.hello?.firmware}`}>
      <dl class="facts" ref={cells}>{['Stato', 'Tensione', 'Corrente', 'Temperatura', 'Volante', 'Calibrazione'].map((t) => <div><dt>{t}</dt><dd>–</dd></div>)}</dl>
      {faults.length > 0 && <div class="alert"><ul>{faults.map((f) => <li>{f}</li>)}</ul><button onClick={() => a.action(BoardAction.ClearFaults)}>Riprova</button></div>}
      <div class="row">
        <button onClick={() => a.action(BoardAction.Center, 0, 'Questa posizione è ora il centro. Salva nella scheda per mantenerla.')}>Il volante è dritto: segna il centro</button>
        <button onClick={() => ask('calibrate')}>Calibra il motore</button>
      </div>
    </Section>
    <Section title="Motore">
      <Toggle id="motor" label="Motore abilitato" on={a.values['motor.enable'] === 1} onChange={(on) => (on ? ask('enable') : a.set({ 'motor.enable': 0 }))} />
      <Param k="motor.current_limit" label="Corrente massima" unit="A" step={0.5} />
      <Param k="motor.torque_constant" label="Coppia per ampere" unit="N·m/A" step={0.05} hint="Dai dati del motore. Se è sbagliata, i N·m mostrati non sono quelli veri." />
      <Param k="motor.pole_pairs" label="Coppie di poli" />
      <Param k="motor.encoder_cpr" label="Passi dell’encoder per giro" hint="Poli e passi si cambiano a motore spento, poi la calibrazione va rifatta." />
      <Param k="motor.temp_max" label="Temperatura massima" unit="°C" />
      <Param k="ffb.slew_nm_s" label="Velocità massima della forza" unit="N·m/s" step={10} />
      <ParamToggle k="steer.invert" label="Inverti il verso dello sterzo" />
      <ParamToggle k="ffb.invert" label="Inverti il verso delle forze del gioco" />
    </Section>
    <Section title="Alimentazione" note="Soglie della scheda. Cambiale solo se cambi alimentatore o resistenza di frenatura.">
      <Param k="motor.vbus_min" label="Tensione minima" unit="V" step={0.5} />
      <Param k="motor.vbus_max" label="Tensione massima" unit="V" step={0.5} />
      <Param k="motor.brake_from_v" label="Inizio frenatura" unit="V" step={0.5} />
      <Param k="motor.brake_full_v" label="Frenatura piena" unit="V" step={0.5} />
      <Param k="motor.vbus_divider" label="Partitore di tensione" step={1} hint="11 per le schede da 24 V, 19 per quelle da 56 V." />
    </Section>
    <Section title="Avanzate">
      <Param k="motor.cal_current" label="Corrente di calibrazione" unit="A" step={0.5} />
      <Param k="motor.bandwidth" label="Banda del controllo di corrente" unit="rad/s" step={50} />
      <Param k="motor.overspeed_dps" label="Velocità di sicurezza" unit="°/s" step={50} />
      <Param k="ffb.game_timeout_ms" label="Stacca la forza se il gioco tace per" unit="ms" step={500} />
      <Param k="input.encoder_pulse_ms" label="Durata di uno scatto di manopola" unit="ms" />
      <Param k="input.encoder_edges" label="Fronti per scatto di manopola" />
      <Param k="input.debounce_ms" label="Antirimbalzo dei pulsanti" unit="ms" />
      <Toggle id="bench" label="Prova al banco senza volante" hint="Il motore dà forza anche con il volante sganciato." on={a.values['motor.require_wheel'] === 0} onChange={(on) => (on ? ask('bench') : a.set({ 'motor.require_wheel': 1 }))} />
      <div class="row"><button onClick={() => a.reload()}>Torna a quanto salvato</button><button onClick={() => ask('factory')}>Valori iniziali</button></div>
    </Section>
    {asking === 'calibrate' && <Dialog title="Il volante girerà da solo" confirm="Avvia la calibrazione" danger onClose={() => ask(null)} onConfirm={() => a.action(BoardAction.CalibrateMotor)}>
      <p>Durante la calibrazione il motore fa fare al volante circa un giro in un verso e uno nell’altro.</p>
      <ul><li>Metti il volante dritto: questa posizione sarà il centro.</li><li>Togli le mani e allontana i cavi.</li><li>Tieni il fungo di emergenza a portata di mano.</li></ul>
    </Dialog>}
    {asking === 'enable' && <Dialog title="Abilitare il motore?" confirm="Abilita" danger onClose={() => ask(null)} onConfirm={() => a.set({ 'motor.enable': 1 })}>
      <p>Da questo momento il volante può muoversi da solo, fino a {a.values['ffb.torque_limit_nm'].toFixed(1)} N·m. Tieni libere le mani e pronto il fungo di emergenza.</p>
    </Dialog>}
    {asking === 'bench' && <Dialog title="Motore attivo senza volante?" confirm="Attiva la prova al banco" danger onClose={() => ask(null)} onConfirm={() => a.set({ 'motor.require_wheel': 0 })}>
      <p>Il mozzo potrà girare da solo e molto in fretta, senza niente che lo freni. Usalo solo per provare il motore fissato al banco, e poi disattivalo.</p>
    </Dialog>}
    {asking === 'factory' && <Dialog title="Tornare ai valori iniziali?" confirm="Ripristina" danger onClose={() => ask(null)} onConfirm={() => a.factory()}>
      <p>Cambiano tutte le impostazioni della scheda e del profilo {a.profile.name}. La calibrazione del motore resta.</p>
    </Dialog>}
  </>;
}
