import * as THREE from 'three';
import { mergeGeometries } from 'three/addons/utils/BufferGeometryUtils.js';

const THICK = 6, RELIEF = 2;
/** The two screws of the arm's plate, up and down from the middle of the face. */
export const SCREWS = [-7.5, 7.5];

function plate(w: number, h: number, r: number) {
  const s = new THREE.Shape();
  const x = w / 2, y = h / 2;
  s.moveTo(-x + r, -y).lineTo(x - r, -y).absarc(x - r, -y + r, r, -Math.PI / 2, 0, false)
    .lineTo(x, y - r).absarc(x - r, y - r, r, 0, Math.PI / 2, false)
    .lineTo(-x + r, y).absarc(-x + r, y - r, r, Math.PI / 2, Math.PI, false)
    .lineTo(-x, -y + r).absarc(-x + r, -y + r, r, Math.PI, Math.PI * 1.5, false);
  return s;
}
const hole = (x: number, y: number, r: number) => new THREE.Path().absarc(x, y, r, 0, Math.PI * 2, true) as THREE.Path;
const extrude = (s: THREE.Shape, depth: number, z = 0) => {
  const g = new THREE.ExtrudeGeometry(s, { depth, bevelEnabled: false, curveSegments: 10 });
  g.translate(0, 0, z);
  return g;
};

/**
 * A flat pedal face, in millimetres: back on z = 0, `up` of the middle where
 * the screws are. Each solid in it is closed, so it can go to a slicer as is.
 */
export function faceGeometry(style: 'ribbed' | 'drilled' | 'rally', w: number, h: number, up = 0): THREE.BufferGeometry {
  const body = plate(w, h, 8);
  const screws = SCREWS.map((y) => y - up);
  const nearScrew = (x: number, y: number, r: number) => screws.some((sy) => Math.hypot(x, y - sy) < r);
  for (const y of screws) body.holes.push(hole(0, y, 1.7));
  const parts: THREE.BufferGeometry[] = [];
  if (style === 'drilled') {
    const cols = Math.max(2, Math.round(w / 17)), rows = Math.max(3, Math.round(h / 17));
    for (let i = 0; i < cols; i++) {
      for (let j = 0; j < rows; j++) {
        const x = (i - (cols - 1) / 2) * ((w - 6) / cols), y = (j - (rows - 1) / 2) * ((h - 6) / rows);
        const r = Math.min(5.5, (w - 6) / cols / 2 - 1.5);
        if (!nearScrew(x, y, r + 5)) body.holes.push(hole(x, y, r));
      }
    }
  }
  parts.push(extrude(body, THICK));
  if (style === 'ribbed') {
    const n = Math.floor((h - 14) / 8);
    for (let i = 0; i <= n; i++) {
      const y = (i - n / 2) * 8;
      if (screws.some((sy) => Math.abs(sy - y) < 5.5)) {
        // Leave room for the screw heads.
        const half = (w - 10) / 2 - 7;
        if (half > 4) for (const side of [-1, 1]) parts.push(new THREE.BoxGeometry(half, 3.5, RELIEF + 0.5).translate(side * (7 + half / 2), y, THICK + RELIEF / 2 - 0.25));
      } else parts.push(new THREE.BoxGeometry(w - 10, 3.5, RELIEF + 0.5).translate(0, y, THICK + RELIEF / 2 - 0.25));
    }
  }
  if (style === 'rally') {
    const cols = Math.floor((w - 12) / 10), rows = Math.floor((h - 12) / 10);
    for (let i = 0; i <= cols; i++) {
      for (let j = 0; j <= rows; j++) {
        const x = (i - cols / 2) * 10, y = (j - rows / 2) * 10;
        if (nearScrew(x, y, 8)) continue;
        parts.push(new THREE.CylinderGeometry(1.4, 3.2, 3, 4).rotateX(Math.PI / 2).translate(x, y, THICK + 1));
      }
    }
  }
  const merged = mergeGeometries(parts.map((p) => { const g = p.index ? p.toNonIndexed() : p; g.deleteAttribute('uv'); return g; }));
  merged.computeVertexNormals();
  return merged;
}
