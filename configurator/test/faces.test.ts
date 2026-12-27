import { expect, test } from 'vitest';
import { PEDAL_LIMITS, maxOffset } from '../src/config';
import { faceGeometry } from '../src/scene/faces';

// Every edge of a closed solid is walked once in each direction.
function openEdges(style: 'ribbed' | 'drilled' | 'rally', w: number, h: number, up: number) {
  const p = faceGeometry(style, w, h, up).getAttribute('position');
  const ids = new Map<string, number>(), edges = new Map<string, number>();
  const id = (i: number) => {
    const k = [p.getX(i), p.getY(i), p.getZ(i)].map((x) => Math.round(x * 1e4)).join();
    return ids.get(k) ?? (ids.set(k, ids.size), ids.size - 1);
  };
  let volume = 0;
  for (let i = 0; i < p.count; i += 3) {
    const t = [id(i), id(i + 1), id(i + 2)];
    if (new Set(t).size < 3) continue;
    for (const [a, b] of [[0, 1], [1, 2], [2, 0]]) {
      const [x, y] = [t[a], t[b]], k = x < y ? `${x},${y}` : `${y},${x}`;
      edges.set(k, (edges.get(k) ?? 0) + (x < y ? 1 : -1));
    }
    const [a, b, c] = [0, 1, 2].map((n) => [p.getX(i + n), p.getY(i + n), p.getZ(i + n)]);
    volume += (a[0] * (b[1] * c[2] - b[2] * c[1]) - a[1] * (b[0] * c[2] - b[2] * c[0]) + a[2] * (b[0] * c[1] - b[1] * c[0])) / 6;
  }
  return { open: [...edges.values()].filter((n) => n !== 0).length, volume };
}

test.each(['ribbed', 'drilled', 'rally'] as const)('%s faces are closed solids at every size', (style) => {
  for (const w of [...PEDAL_LIMITS.width, 50]) for (const h of [...PEDAL_LIMITS.height, 95]) for (const up of [-maxOffset(h), 0, maxOffset(h)]) {
    const { open, volume } = openEdges(style, w, h, up);
    expect(open, `${w}x${h} ${up}`).toBe(0);
    expect(volume, `${w}x${h} ${up}`).toBeGreaterThan(0);
  }
});
