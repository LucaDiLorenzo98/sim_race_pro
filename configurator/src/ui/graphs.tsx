import { useRef } from 'preact/hooks';
import { app, useApp, useFrame } from '../app';
import { curveAt, steerOutput, travelOf } from '../device/response';
import { pedalSetup } from '../device/simulated';
import type { PedalId } from '../config';
import { DASH, drawDash } from '../scene/dash';

const POINTS = ['curve_0', 'curve_25', 'curve_50', 'curve_75', 'curve_100'] as const;

/** The five-point response of a pedal, to drag; the dot is the foot right now. */
export function CurveEditor({ pedal }: { pedal: PedalId }) {
  const { values } = useApp();
  const svg = useRef<SVGSVGElement>(null), dot = useRef<SVGCircleElement>(null), held = useRef(-1);
  const p = pedalSetup(values, pedal);
  const index = ['throttle', 'brake', 'clutch'].indexOf(pedal);
  const X = (k: number) => 34 + k * 252, Y = (k: number) => 14 + (1 - k) * 176;
  // Travel on the x axis: dead zones are part of the picture.
  const inside = (i: number) => p.low + (i / 4) * (1 - p.low - p.high);
  const set = (i: number, v: number) => app.set({ [`${pedal}.${POINTS[i]}`]: Math.round(Math.min(1, Math.max(0, v)) * 100) / 100 });
  const move = (e: PointerEvent) => {
    if (held.current < 0) return;
    const r = svg.current!.getBoundingClientRect();
    set(held.current, 1 - (((e.clientY - r.top) / r.height) * 220 - 14) / 176);
  };
  useFrame(() => {
    const live = app.live;
    if (!live || !dot.current) return;
    const t = travelOf(live.raw[index], pedalSetup(app.values, pedal));
    dot.current.setAttribute('cx', String(X(t)));
    dot.current.setAttribute('cy', String(Y(live.out[index])));
  });
  const line = [`M${X(0)} ${Y(p.curve[0])}`, ...p.curve.map((c, i) => `L${X(inside(i))} ${Y(c)}`), `L${X(1)} ${Y(p.curve[4])}`].join('');
  return (
    <svg class="curve" ref={svg} viewBox="0 0 300 220" role="group" aria-label="Curva del pedale"
      onPointerMove={move} onPointerUp={() => (held.current = -1)} onPointerCancel={() => (held.current = -1)}>
      {[0, 0.25, 0.5, 0.75, 1].map((k) => <g><path class="grid" d={`M${X(0)} ${Y(k)}H${X(1)}M${X(k)} ${Y(0)}V${Y(1)}`} /><text x="28" y={Y(k) + 4} text-anchor="end">{k * 100}</text></g>)}
      <rect class="dead" x={X(0)} y={Y(1)} width={X(p.low) - X(0)} height={Y(0) - Y(1)} />
      <rect class="dead" x={X(1 - p.high)} y={Y(1)} width={X(1) - X(1 - p.high)} height={Y(0) - Y(1)} />
      <path class="line" d={line} />
      {p.curve.map((c, i) => (
        <circle class="knob" cx={X(inside(i))} cy={Y(c)} r="8" tabIndex={0} role="slider" aria-label={`Uscita al ${i * 25}% della corsa`}
          aria-valuemin={0} aria-valuemax={100} aria-valuenow={Math.round(c * 100)}
          onPointerDown={(e) => { held.current = i; svg.current!.setPointerCapture(e.pointerId); }}
          onKeyDown={(e) => { const d = { ArrowUp: 0.01, ArrowDown: -0.01, PageUp: 0.1, PageDown: -0.1 }[e.key]; if (d) { e.preventDefault(); set(i, curveAt(p.curve, i / 4) + d); } }} />
      ))}
      <circle class="live" ref={dot} cx={X(0)} cy={Y(0)} r="5" />
      <text x={X(0.5)} y="214" text-anchor="middle">{p.force ? `forza del piede, 100% = ${Math.round(p.maxKg)} kg` : 'corsa del pedale, %'}</text>
    </svg>
  );
}

export function SteerCurve() {
  const { values } = useApp();
  const range = values['steer.range_deg'], lin = values['steer.linearity'];
  const dot = useRef<SVGCircleElement>(null);
  const X = (k: number) => 150 + k * 136, Y = (k: number) => 62 - k * 50;
  useFrame(() => {
    if (!app.live || !dot.current) return;
    const k = Math.max(-1, Math.min(1, app.live.angle / (app.values['steer.range_deg'] / 2)));
    dot.current.setAttribute('cx', String(X(k)));
    dot.current.setAttribute('cy', String(Y(steerOutput(app.live.angle, app.values['steer.range_deg'], app.values['steer.linearity']))));
  });
  const pts = Array.from({ length: 41 }, (_, i) => i / 20 - 1);
  return (
    <svg class="curve" viewBox="0 0 300 140" role="img" aria-label="Sterzo nel gioco rispetto all'angolo del volante">
      <path class="grid" d={`M14 62H286M150 12V112`} />
      <path class="line" d={'M' + pts.map((k) => `${X(k).toFixed(1)} ${Y(steerOutput(k * range / 2, range, lin)).toFixed(1)}`).join('L')} />
      <circle class="live" ref={dot} r="5" cx="150" cy="62" />
      <text x="14" y="130">−{Math.round(range / 2)}°</text><text x="150" y="130" text-anchor="middle">angolo del volante</text><text x="286" y="130" text-anchor="end">{Math.round(range / 2)}°</text>
    </svg>
  );
}

/** Motor torque over the last seconds, against the limit. */
export function TorqueTrace() {
  const canvas = useRef<HTMLCanvasElement>(null), trail = useRef<number[]>([]), last = useRef(0), out = useRef<HTMLOutputElement>(null);
  useFrame(() => {
    const c = canvas.current, live = app.live;
    if (!c || !live || live.timeMs === last.current) return;
    last.current = live.timeMs;
    const t = trail.current;
    t.push(live.torque);
    if (t.length > 360) t.shift();
    const w = c.clientWidth * devicePixelRatio, h = c.clientHeight * devicePixelRatio;
    if (c.width !== w || c.height !== h) { c.width = w; c.height = h; }
    const g = c.getContext('2d')!, css = getComputedStyle(c), limit = Math.max(0.1, app.values['ffb.torque_limit_nm']);
    g.clearRect(0, 0, w, h);
    const y = (v: number) => h / 2 - (v / limit) * (h / 2 - 6);
    g.strokeStyle = css.getPropertyValue('--line'); g.lineWidth = devicePixelRatio;
    for (const v of [limit, 0, -limit]) { g.beginPath(); g.moveTo(0, y(v)); g.lineTo(w, y(v)); g.stroke(); }
    g.strokeStyle = css.getPropertyValue('--accent'); g.lineWidth = 2 * devicePixelRatio; g.lineJoin = 'round';
    g.beginPath(); t.forEach((v, i) => g.lineTo(w - ((t.length - i) / 360) * w, y(v))); g.stroke();
    if (out.current) out.current.textContent = `${live.torque.toFixed(1)} N·m`;
  });
  return <div class="trace"><canvas ref={canvas} role="img" aria-label="Coppia del motore negli ultimi secondi" /><p>Coppia al volante adesso <output ref={out}>0.0 N·m</output></p></div>;
}

export function DashPreview() {
  const canvas = useRef<HTMLCanvasElement>(null);
  useFrame(() => {
    const g = canvas.current?.getContext('2d');
    if (g) drawDash(g, app.telemetry, app.live, app.values, app.live?.page ?? 0);
  });
  return <canvas class="dash" ref={canvas} {...DASH} role="img" aria-label="Anteprima dello schermo da 5 pollici" />;
}
