import { STLExporter } from 'three/addons/exporters/STLExporter.js';
import * as THREE from 'three';
import { ICONS } from './icons';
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

const escape = (s: string) => s.replace(/[&<>"]/g, (c) => `&#${c.charCodeAt(0)};`);
const luminance = (hex: string) => [1, 3, 5].reduce((sum, i, n) => sum + (parseInt(hex.slice(i, i + 2), 16) / 255) ** 2.2 * [0.2126, 0.7152, 0.0722][n], 0);

/** All the button graphics at true size, `mm` across, to print or cut. */
export function buttonSheet(looks: Looks, mm = 12): string {
  const gap = 4, cols = 4, w = cols * (mm + gap) + gap, h = Math.ceil(looks.buttons.length / cols) * (mm + gap) + gap;
  const cells = looks.buttons.map((b, i) => {
    const x = gap + (i % cols) * (mm + gap), y = gap + Math.floor(i / cols) * (mm + gap), ink = luminance(b.color) > 0.3 ? '#111' : '#fff';
    const icon = ICONS[b.icon], label = b.text.trim();
    const art = icon ? `<path transform="translate(${mm * 0.15} ${mm * 0.15}) scale(${(mm * 0.7) / 24})" fill="${ink}" fill-rule="evenodd" d="${icon.path}"/>`
      : `<text x="${mm / 2}" y="${mm * 0.66}" font-size="${mm * (label.length > 3 ? 0.32 : 0.42)}" font-family="Saira, Arial, sans-serif" font-weight="800" text-anchor="middle" fill="${ink}">${escape(label)}</text>`;
    return `<g transform="translate(${x} ${y})"><circle cx="${mm / 2}" cy="${mm / 2}" r="${mm / 2}" fill="${b.color}"/>${art}</g>`;
  });
  return `<svg xmlns="http://www.w3.org/2000/svg" width="${w}mm" height="${h}mm" viewBox="0 0 ${w} ${h}">${cells.join('')}</svg>`;
}
