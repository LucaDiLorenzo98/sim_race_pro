import { STLExporter } from 'three/addons/exporters/STLExporter.js';
import * as THREE from 'three';
import { BUTTON_RADIUS, PLATE, buttonArt, dialArt, plateArt, svg, type Shape } from './art';
import type { Looks } from './config';
import { faceGeometry } from './scene/faces';

/** False inside a page viewer that blocks downloads: there we offer a copy instead. */
export const canDownload = typeof window !== 'undefined' && window.self === window.top;

export function download(name: string, data: BlobPart, type: string) {
  const url = URL.createObjectURL(new Blob([data], { type }));
  Object.assign(document.createElement('a'), { href: url, download: name }).click();
  setTimeout(() => URL.revokeObjectURL(url), 1000);
}

export function faceStl(style: 'ribbed' | 'drilled' | 'rally', width: number, height: number, offset: number): DataView {
  return new STLExporter().parse(new THREE.Mesh(faceGeometry(style, width, height, offset)), { binary: true });
}

/** The graphics of the wheel at true size, to print or cut: a disc of each diameter, dials, plates. */
export function wheelSheet(looks: Looks, dial: { inner: number; outer: number }[], discs?: number[]): string {
  const gap = 4, cols = 4;
  const mm = Math.max(12, ...(discs ?? []));
  const cells: string[] = [];
  const put = (shapes: Shape[], x: number, y: number, scale = 1) => cells.push(`<g transform="translate(${x} ${y}) scale(${scale})">${svg(shapes)}</g>`);
  const wide = Math.max(PLATE.width, ...dial.map((d) => d.outer * 2)) + gap;
  let y = gap;
  looks.buttons.forEach((b, i) => put(buttonArt(b), gap + (i % cols) * wide + mm / 2, y + Math.floor(i / cols) * (mm + gap) + mm / 2, (discs?.[i] ?? 12) / 2 / BUTTON_RADIUS));
  y += Math.ceil(looks.buttons.length / cols) * (mm + gap);
  const outer = Math.max(...dial.map((d) => d.outer));
  looks.knobs.forEach((k, i) => {
    const x = gap + i * wide + outer;
    if (k.scale !== 'none') {
      put(dialArt(k, dial[i].inner, dial[i].outer), x, y + outer);
      // The hole for the shaft of the knob.
      cells.push(`<circle cx="${x}" cy="${y + outer}" r="${dial[i].inner - 0.4}" fill="#fff"/>`);
    }
    if (k.text.trim()) put(plateArt(k), x, y + outer * 2 + gap + PLATE.height / 2);
  });
  const w = gap + cols * wide, h = y + outer * 2 + gap * 2 + PLATE.height;
  return `<svg xmlns="http://www.w3.org/2000/svg" width="${w}mm" height="${h}mm" viewBox="0 0 ${w} ${h}">${cells.join('')}</svg>`;
}
