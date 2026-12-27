import { useState } from 'preact/hooks';
import { useApp } from '../app';
import { Dialog, Param, ParamToggle, Section } from './controls';
import { SteerCurve, TorqueTrace } from './graphs';

const FIRST_LIMIT = 3; // N·m, the ceiling the project sets for the first tests

export function ForcePanel() {
  const a = useApp();
  const limit = a.values['ffb.torque_limit_nm'];
  const [unlocked, unlock] = useState(false);
  const [asking, ask] = useState(false);
  const free = unlocked || limit > FIRST_LIMIT;
  return <>
    <Section title="Forza al volante">
      <TorqueTrace />
      <Param k="ffb.torque_limit_nm" label="Coppia massima" unit="N·m" step={0.1} max={free ? undefined : FIRST_LIMIT} hint="Il motore non supera mai questo valore. Vale per tutti i profili." />
      {!free && <div class="row"><button onClick={() => ask(true)}>Sblocca oltre {FIRST_LIMIT} N·m</button></div>}
      <Param k="ffb.gain" label="Guadagno del gioco" unit="%" scale={100} hint="Quanta della forza del gioco arriva al volante." />
      <Param k="ffb.min_force" label="Forza minima" unit="%" scale={100} hint="Alza le forze più deboli, per sentirle vicino al centro." />
      <Param k="ffb.linearity" label="Linearità della forza" step={0.05} hint="1 = come la manda il gioco. Sotto 1 risaltano i dettagli leggeri." />
    </Section>
    <Section title="Sensibilità dello sterzo">
      <SteerCurve />
      <Param k="steer.range_deg" label="Rotazione totale" unit="°" step={10} hint="Da battuta a battuta. Il cavo del volante permette al massimo 900°." />
      <Param k="steer.linearity" label="Progressione" step={0.05} hint="1 = lineare. Sopra 1 è più dolce al centro, sotto 1 più pronto." />
    </Section>
    <Section title="Tatto">
      <Param k="ffb.damper" label="Smorzamento" unit="%" scale={100} hint="Frena i movimenti veloci e toglie le oscillazioni sui rettilinei." />
      <Param k="ffb.friction" label="Attrito" unit="%" scale={100} />
      <Param k="ffb.inertia" label="Inerzia" unit="%" scale={100} />
      <Param k="ffb.spring" label="Ritorno al centro" unit="%" scale={100} />
      <ParamToggle k="ffb.spring_always" label="Ritorno al centro anche quando il gioco manda forze" />
      <Param k="ffb.filter_hz" label="Filtro" unit="Hz" step={5} hint="Più basso è più morbido, più alto è più pronto e dettagliato." />
    </Section>
    <Section title="Effetti del gioco">
      <Param k="ffb.gain_constant" label="Forza costante" unit="%" scale={100} />
      <Param k="ffb.gain_periodic" label="Vibrazioni e cordoli" unit="%" scale={100} />
      <Param k="ffb.gain_spring" label="Molla" unit="%" scale={100} />
      <Param k="ffb.gain_damper" label="Smorzamento" unit="%" scale={100} />
      <Param k="ffb.gain_friction" label="Attrito" unit="%" scale={100} />
      <Param k="ffb.gain_inertia" label="Inerzia" unit="%" scale={100} />
    </Section>
    <Section title="Fine corsa">
      <Param k="ffb.bumpstop_nm_deg" label="Rigidità" unit="N·m/°" step={0.05} />
      <Param k="ffb.bumpstop_damper" label="Smorzamento" unit="%" scale={100} />
    </Section>
    {asking && <Dialog title={`Coppia oltre ${FIRST_LIMIT} N·m`} confirm="Sblocca" danger onConfirm={() => unlock(true)} onClose={() => ask(false)}>
      <p>Questo motore può ferire polsi e dita. Prima di alzare il limite controlla che:</p>
      <ul><li>il fungo di emergenza tolga davvero i 24 V, e sia a portata di mano;</li><li>base e volante siano fissati al cockpit, non solo al morsetto da scrivania;</li><li>le prove a {FIRST_LIMIT} N·m siano andate bene.</li></ul>
      <p>Alza il valore a piccoli passi e tieni i pollici fuori dalle razze.</p>
    </Dialog>}
  </>;
}
