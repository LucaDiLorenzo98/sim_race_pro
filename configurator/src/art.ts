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

/** The dial around a knob, in millimetres: the minus half, the plus half and ticks every 30 degrees.
 * No numbers: the knob has no fixed position they could point at. */
export function dialArt(look: KnobLook, inner: number, outer: number): Shape[] {
  if (!look.dial) return [];
  const wide = outer - inner, mid = (outer + inner) / 2, a = wide * 0.38, b = wide * 0.1;
  const left = inkOn(look.from), right = inkOn(look.to);
  return [
    { path: sector(inner, outer, 180, 360), fill: look.from },
    { path: sector(inner, outer, 0, 180), fill: look.to },
    ...[30, 60, 120, 150, 210, 240, 300, 330].map((deg): Shape => ({ path: sector(outer - wide * 0.5, outer, deg - 2, deg + 2), fill: deg < 180 ? right : left })),
    { path: `M${-a} ${-b}H${a}V${b}H${-a}Z`, fill: left, x: -mid },
    { path: `M${-a} ${-b}H${-b}V${-a}H${b}V${-b}H${a}V${b}H${b}V${a}H${-b}V${b}H${-a}Z`, fill: right, x: mid },
  ];
}

export const PLATE = { width: 15.6, height: 4.8 };
/** The small plate with a knob's name, in millimetres. */
export function plateArt(look: KnobLook): Shape[] {
  const { width: w, height: h } = PLATE;
  return [{ path: `M${-w / 2} ${-h / 2}H${w / 2}V${h / 2}H${-w / 2}Z`, fill: LIGHT }, line(look.text.trim(), 4.8, w - 1.6, DARK)];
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
