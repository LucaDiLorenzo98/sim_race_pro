import { ICONS } from './icons';
import type { ButtonLook, KnobLook } from './config';

// The graphics on the wheel's controls. The 3D preview, the panels and the sheet
// to print all draw these shapes, so what is printed is what was seen.
// x goes right, y goes down, and 0,0 is the middle of the control.

type Place = { x?: number; y?: number; scale?: number; turn?: number };
export type Shape = Place & { fill: string } & ({ path: string } | { text: string; size: number });

const DARK = '#111111', LIGHT = '#ffffff';
const luminance = (hex: string) => [1, 3, 5].reduce((sum, i, n) => sum + (parseInt(hex.slice(i, i + 2), 16) / 255) ** 2.2 * [0.2126, 0.7152, 0.0722][n], 0);
export const inkOn = (hex: string) => (luminance(hex) > 0.3 ? DARK : LIGHT);

const disc = (r: number) => `M${-r} 0A${r} ${r} 0 1 0 ${r} 0A${r} ${r} 0 1 0 ${-r} 0Z`;
/** Part of a ring, between two angles in degrees clockwise from the top. */
function sector(inner: number, outer: number, from: number, to: number): string {
  const at = (r: number, deg: number) => `${(r * Math.sin((deg * Math.PI) / 180)).toFixed(3)} ${(-r * Math.cos((deg * Math.PI) / 180)).toFixed(3)}`;
  const big = to - from > 180 ? 1 : 0;
  return `M${at(outer, from)}A${outer} ${outer} 0 ${big} 1 ${at(outer, to)}L${at(inner, to)}A${inner} ${inner} 0 ${big} 0 ${at(inner, from)}Z`;
}
/** Text no wider than `width`; capitals of the wheel's typeface are about 0.68 of its size. */
const line = (text: string, size: number, width: number, fill: string, place: Place = {}): Shape =>
  ({ text, size: Math.min(size, width / (0.68 * Math.max(1, text.length))), fill, ...place });

export const BUTTON_RADIUS = 12;
/** A button's disc, 12 units in radius. */
export function buttonArt(look: ButtonLook): Shape[] {
  const ink = look.ink || inkOn(look.color), low = look.split ? inkOn(look.split) : ink;
  const icon = ICONS[look.icon]?.path, text = look.text.trim();
  const symbol = (scale: number, y: number, fill: string): Shape => ({ path: icon!, fill, scale, x: -12 * scale, y: y - 12 * scale });
  const out: Shape[] = [{ path: disc(BUTTON_RADIUS), fill: look.color }];
  if (look.split) out.push({ path: `M-12 0A12 12 0 0 0 12 0Z`, fill: look.split });
  if (icon && text && look.split) out.push(line(text, 11, 17, ink, { y: -4.8 }), symbol(0.42, 5.4, low));
  else if (icon && text) out.push(symbol(0.54, -3.7, ink), line(text, 7.6, 16, ink, { y: 6.2 }));
  else if (icon) out.push(symbol(0.72, 0, ink));
  else if (text) out.push(line(text, 14, 20.5, ink));
  return out;
}

function hsl(hex: string): [number, number, number] {
  const [r, g, b] = [1, 3, 5].map((i) => parseInt(hex.slice(i, i + 2), 16) / 255);
  const hi = Math.max(r, g, b), lo = Math.min(r, g, b), d = hi - lo, l = (hi + lo) / 2;
  if (!d) return [0, 0, l];
  const h = hi === r ? ((g - b) / d + 6) % 6 : hi === g ? (b - r) / d + 2 : (r - g) / d + 4;
  return [h * 60, d / (1 - Math.abs(2 * l - 1)), l];
}
/** A colour between two, going around the colour wheel as the dials of real cars do. */
export function between(a: string, b: string, k: number): string {
  const [h0, s0, l0] = hsl(a), [h1, s1, l1] = hsl(b);
  const from = s0 ? h0 : h1, to = s1 ? h1 : h0;
  const h = (from + (((to - from + 540) % 360) - 180) * k + 360) % 360, s = s0 + (s1 - s0) * k, l = l0 + (l1 - l0) * k;
  const channel = (n: number) => { const x = (n + h / 30) % 12; return l - s * Math.min(l, 1 - l) * Math.max(-1, Math.min(x - 3, 9 - x, 1)); };
  return `#${[channel(0), channel(8), channel(4)].map((v) => Math.round(v * 255).toString(16).padStart(2, '0')).join('')}`;
}

/** The dial around a knob, in millimetres. */
export function dialArt(look: KnobLook, inner: number, outer: number): Shape[] {
  if (look.scale === 'none') return [];
  const wide = outer - inner, mid = (outer + inner) / 2;
  const out: Shape[] = [{ path: disc(outer), fill: '#0b0c0d' }];
  const edge = 0.35;
  if (look.scale === 'numbers') {
    for (let i = 0; i < 12; i++) {
      const fill = between(look.from, look.to, i / 11), deg = i * 30, rad = (deg * Math.PI) / 180;
      out.push({ path: sector(inner, outer - edge, deg - 14.4, deg + 14.4), fill });
      out.push(line(String(i + 1), wide * 0.82, 0.42 * mid, inkOn(fill), { x: mid * Math.sin(rad), y: -mid * Math.cos(rad), turn: deg }));
    }
    return out;
  }
  // From minus to plus, open at the bottom.
  for (let i = 0; i < 20; i++) out.push({ path: sector(inner, inner + wide * 0.45, -130 + i * 13, -117 + i * 13 + (i < 19 ? 0.4 : 0)), fill: between(look.from, look.to, i / 19) });
  for (let i = 0; i <= 10; i++) out.push({ path: sector(inner + wide * 0.55, outer - edge, -130 + i * 26 - (i % 5 ? 1 : 2), -130 + i * 26 + (i % 5 ? 1 : 2)), fill: LIGHT });
  for (const side of [-1, 1]) {
    const x = side * mid * Math.sin((156 * Math.PI) / 180), y = -mid * Math.cos((156 * Math.PI) / 180), a = wide * 0.36, b = wide * 0.1;
    out.push({ path: side < 0 ? `M${-a} ${-b}H${a}V${b}H${-a}Z` : `M${-a} ${-b}H${-b}V${-a}H${b}V${-b}H${a}V${b}H${b}V${a}H${-b}V${b}H${-a}Z`, fill: LIGHT, x, y });
  }
  return out;
}

export const PLATE = { width: 16, height: 5 };
/** The small plate with a knob's name, in millimetres. */
export function plateArt(look: KnobLook): Shape[] {
  const { width: w, height: h } = PLATE;
  return [{ path: `M${-w / 2} ${-h / 2}H${w / 2}V${h / 2}H${-w / 2}Z`, fill: '#0b0c0d' }, line(look.text.trim(), 4.8, w - 1.6, LIGHT)];
}

/** Draws the shapes with `unit` pixels per unit, 0,0 in the middle of the canvas. */
export function paint(ctx: CanvasRenderingContext2D, shapes: Shape[], unit: number) {
  const { width, height } = ctx.canvas;
  ctx.clearRect(0, 0, width, height);
  ctx.textAlign = 'center';
  for (const s of shapes) {
    ctx.save();
    ctx.translate(width / 2, height / 2);
    ctx.scale(unit, unit);
    ctx.translate(s.x ?? 0, s.y ?? 0);
    ctx.rotate(((s.turn ?? 0) * Math.PI) / 180);
    ctx.scale(s.scale ?? 1, s.scale ?? 1);
    ctx.fillStyle = s.fill;
    if ('path' in s) ctx.fill(new Path2D(s.path), 'evenodd');
    else { ctx.font = `800 ${s.size}px "Saira Variable", sans-serif`; ctx.fillText(s.text, 0, s.size * 0.355); }
    ctx.restore();
  }
}

const escape = (s: string) => s.replace(/[&<>"]/g, (c) => `&#${c.charCodeAt(0)};`);
/** The shapes as SVG elements. */
export function svg(shapes: Shape[]): string {
  return shapes.map((s) => {
    const place = `transform="translate(${s.x ?? 0} ${s.y ?? 0}) rotate(${s.turn ?? 0}) scale(${s.scale ?? 1})" fill="${s.fill}"`;
    return 'path' in s ? `<path ${place} fill-rule="evenodd" d="${s.path}"/>`
      : `<text ${place} y="${(s.size * 0.355).toFixed(3)}" font-size="${s.size.toFixed(3)}" font-family="Saira Variable, Saira, Arial, sans-serif" font-weight="800" text-anchor="middle">${escape(s.text)}</text>`;
  }).join('');
}
