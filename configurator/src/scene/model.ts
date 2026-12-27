import * as THREE from 'three';
import { mergeGeometries, toCreasedNormals } from 'three/addons/utils/BufferGeometryUtils.js';
import data from '../assets/rig.json';

// Reads the geometry made by tools/build-model.py. The rest of the scene asks
// for parts by role and never knows which CAD file they came from.

const bytes = (b64: string) => Uint8Array.from(atob(b64), (c) => c.charCodeAt(0));

function geometry(mesh: (typeof data.meshes)[number]): THREE.BufferGeometry {
  const steps = new Int16Array(bytes(mesh.points).buffer);
  const raw = bytes(mesh.corners).buffer;
  const g = new THREE.BufferGeometry();
  g.setAttribute('position', new THREE.BufferAttribute(Float32Array.from(steps, (v) => v * data.unit), 3));
  g.setIndex(new THREE.BufferAttribute(mesh.wide ? new Uint32Array(raw) : new Uint16Array(raw), 1));
  return toCreasedNormals(g, 0.6);
}

export interface Part { geometry: THREE.BufferGeometry; color: THREE.Color }

const cache = new Map<string, Part[]>();

/** The bodies with that role, one per colour; none if the model lacks it. */
export function parts(role: string): Part[] {
  let list = cache.get(role);
  if (!list) {
    const byColor = new Map<string, THREE.BufferGeometry[]>();
    for (const m of data.meshes) {
      if (m.role !== role) continue;
      const key = m.color.join();
      byColor.set(key, [...(byColor.get(key) ?? []), geometry(m)]);
    }
    list = [...byColor].map(([key, gs]) => {
      const [r, g, b] = key.split(',').map(Number);
      return { geometry: mergeGeometries(gs), color: new THREE.Color(r, g, b) };
    });
    cache.set(role, list);
  }
  return list;
}

/** Each solid of a role by itself, left to right. */
export function lumps(role: string): THREE.BufferGeometry[] {
  const middle = (g: THREE.BufferGeometry) => { g.computeBoundingBox(); return g.boundingBox!.min.x + g.boundingBox!.max.x; };
  return data.meshes.filter((m) => m.role === role).map(geometry).sort((a, b) => middle(a) - middle(b));
}

export const has = (role: string) => data.meshes.some((m) => m.role === role);
export const GEOMETRY = data.geometry;
