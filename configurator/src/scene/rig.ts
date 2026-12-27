import * as THREE from 'three';
import { OrbitControls } from 'three/addons/controls/OrbitControls.js';
import { RoomEnvironment } from 'three/addons/environments/RoomEnvironment.js';
import type { Live, Telemetry } from '../device/protocol';
import type { Values } from '../device/board';
import { BUTTON_COUNT, FACES, PEDALS, type Looks, type PedalId, type PedalLook } from '../config';
import { BUTTON_RADIUS, PLATE, buttonArt, dialArt, paint, plateArt, type Shape } from '../art';
import { KNOBS, inputBit } from '../inputs';
import { DASH, LED_COUNT, drawDash, ledColor, revLights } from './dash';
import { faceGeometry } from './faces';
import { GEOMETRY as G, lumps, parts } from './model';

export type View = 'wheel' | 'pedals' | 'all';
/** What a click can land on: an input ('btn3', 'paddle_left') or a pedal. */
export type Target = { kind: 'input'; id: string } | { kind: 'pedal'; id: PedalId };

const material = (color: THREE.ColorRepresentation, rough = 0.55, metal = 0.05) =>
  new THREE.MeshStandardMaterial({ color, roughness: rough, metalness: metal });

/** A role's own part for one pedal, else the one all pedals share. */
const roleOf = (role: string, pedal: PedalId) => (parts(`${role}.${pedal}`).length ? `${role}.${pedal}` : role);

function solid(role: string, override?: THREE.Material): THREE.Group {
  const g = new THREE.Group();
  for (const p of parts(role)) {
    // The CAD's black is pure; lift it so its shape can be read.
    const c = p.color.clone();
    if (c.r + c.g + c.b < 0.05) c.setRGB(0.018, 0.019, 0.021);
    const grey = Math.abs(c.r - 0.35) < 0.01 && Math.abs(c.g - 0.35) < 0.01;
    g.add(new THREE.Mesh(p.geometry, override ?? material(c, grey ? 0.42 : 0.55, grey ? 0.35 : 0.05)));
  }
  return g;
}

/** A flat drawing laid on the wheel, `width` × `height` mm. */
function sticker(width: number, height: number, pixels: number) {
  const canvas = Object.assign(document.createElement('canvas'), { width: Math.round(width * pixels), height: Math.round(height * pixels) });
  const texture = new THREE.CanvasTexture(canvas);
  texture.colorSpace = THREE.SRGBColorSpace;
  texture.anisotropy = 8;
  const mesh = new THREE.Mesh(new THREE.PlaneGeometry(width, height),
    new THREE.MeshStandardMaterial({ map: texture, transparent: true, roughness: 0.6, polygonOffset: true, polygonOffsetFactor: -2 }));
  let key = '';
  return {
    mesh,
    /** Draws again only when `what` changed. */
    draw(what: string, shapes: () => Shape[], unit = pixels) {
      if (key === what) return;
      key = what;
      paint(canvas.getContext('2d')!, shapes(), unit);
      texture.needsUpdate = true;
    },
  };
}
type Sticker = ReturnType<typeof sticker>;

/** Where the CAD leaves room for a knob's dial and name; the name needs a place given by the manifest. */
interface DialPlace { centre?: number[]; inner?: number; outer: number; plate?: number[]; z?: number }
const DIALS = (G as { dials?: DialPlace[] }).dials;
const DIAL_OUTER = 11.2;
/** Diameters of the printed discs in the button caps; without them the whole cap takes the colour. */
export const DISCS = (G as { button_discs?: number[] }).button_discs;
/** Inner and outer radius of each dial, for the sheet to print. */
export const dialSizes = () => KNOBS.map((n) => {
  const box = new THREE.Box3();
  for (const p of parts(`knob.${n}`)) box.expandByObject(new THREE.Mesh(p.geometry));
  return { inner: DIALS?.[n - 1]?.inner ?? (box.isEmpty() ? 7.4 : (box.max.x - box.min.x) / 2 + 0.2), outer: DIALS?.[n - 1]?.outer ?? DIAL_OUTER };
});

interface ButtonNode { group: THREE.Group; cap: THREE.MeshStandardMaterial; art: Sticker; size: number; press: number }
interface KnobNode { group: THREE.Group; cap: THREE.MeshStandardMaterial; dial: Sticker; plate: Sticker | null; inner: number; outer: number; turn: number; shown: number; press: number }

interface PedalNode {
  root: THREE.Group; arm: THREE.Group; cylinder: THREE.Group; rod: THREE.Group; spring: THREE.Group;
  face: THREE.Group; faceMaterial: THREE.MeshStandardMaterial; built: string; travel: number; vibration: THREE.Group | null;
}

const vec = (yz: number[]) => new THREE.Vector2(yz[0], yz[1]); // (y, z)
const PIVOT = vec(G.pedal_pivot), ANCHOR = vec(G.piston_anchor), EYE = vec(G.piston_eye);
const RING = 10; // mm, radius of the mark around the selected control
const REST = EYE.clone().sub(ANCHOR);

export class RigScene {
  onPick: (t: Target) => void = () => {};
  onHold: (input: string | null) => void = () => {};
  readonly buttonsInModel: number;

  private renderer: THREE.WebGLRenderer;
  private scene = new THREE.Scene();
  private camera = new THREE.PerspectiveCamera(32, 1, 20, 8000);
  private controls: OrbitControls;
  private wheel = new THREE.Group();
  private shaft = new THREE.Group();
  private trim = material('#f4f4f2', 0.4);
  private grip = material('#17181a', 0.75);
  private wheelFace = material('#17181a', 0.5);
  private buttons: ButtonNode[] = [];
  private knobs: KnobNode[] = [];
  private font = 0;
  private leds: THREE.MeshStandardMaterial[] = [];
  private inputs = 0;
  private paddles: { id: string; group: THREE.Group; press: number }[] = [];
  private pedals = {} as Record<PedalId, PedalNode>;
  private pedalsRoot = new THREE.Group();
  private clutchBase!: THREE.Group;
  private targets = new Map<THREE.Object3D, Target>();
  private ring: THREE.Mesh;
  private selected = '';
  private flight: { from: THREE.Vector3; to: THREE.Vector3; look0: THREE.Vector3; look1: THREE.Vector3; t: number } | null = null;
  private view: View = 'all';
  private dash: CanvasRenderingContext2D;
  private dashTexture: THREE.CanvasTexture;
  private detach = 0;
  private last = 0;

  constructor(private canvas: HTMLCanvasElement) {
    this.renderer = new THREE.WebGLRenderer({ canvas, antialias: true, alpha: true });
    this.renderer.setPixelRatio(Math.min(2, devicePixelRatio));
    this.renderer.toneMapping = THREE.NeutralToneMapping;
    this.renderer.toneMappingExposure = 0.9;
    this.renderer.shadowMap.enabled = true;
    this.renderer.shadowMap.type = THREE.PCFShadowMap;
    this.scene.environment = new THREE.PMREMGenerator(this.renderer).fromScene(new RoomEnvironment(), 0.03).texture;
    this.scene.environmentIntensity = 0.75;
    const key = new THREE.DirectionalLight('#fff', 2.4);
    key.position.set(-420, 700, 900);
    key.castShadow = true;
    key.shadow.mapSize.set(2048, 2048);
    Object.assign(key.shadow.camera, { left: -420, right: 420, top: 420, bottom: -520, near: 100, far: 2200 });
    key.shadow.normalBias = 1.2;
    this.scene.add(key);

    this.controls = new OrbitControls(this.camera, canvas);
    this.controls.enableDamping = true;
    this.controls.enablePan = false;
    this.controls.minDistance = 220;
    this.controls.maxDistance = 2600;

    const dashCanvas = Object.assign(document.createElement('canvas'), DASH);
    this.dash = dashCanvas.getContext('2d')!;
    this.dashTexture = new THREE.CanvasTexture(dashCanvas);
    this.dashTexture.colorSpace = THREE.SRGBColorSpace;

    this.buildWheel();
    this.buildKnobs();
    this.buildLeds();
    this.buildPedals();
    this.buttonsInModel = this.buttons.length;
    this.buildFloor();
    this.ring = new THREE.Mesh(new THREE.TorusGeometry(RING, 0.9, 10, 48), new THREE.MeshBasicMaterial({ color: '#ffd21a' }));
    this.ring.visible = false;
    this.wheel.add(this.ring);
    this.scene.traverse((o) => { if (o instanceof THREE.Mesh && o !== this.ring) { o.castShadow = true; o.receiveShadow = true; } });
    this.bindPointer();
    this.setView('all', true);
    new ResizeObserver(() => { this.resize(); }).observe(canvas);
    this.resize();
    // Legends drawn before the font arrives would stay in the fallback face.
    document.fonts?.load('800 40px "Saira Variable"').then(() => { this.font++; });
    // Text on a canvas does not ask for its font by itself.
    for (const weight of [700, 800]) void document.fonts?.load(`${weight} 40px "Saira Semi Condensed"`);
  }

  private tag(o: THREE.Object3D, t: Target) { o.traverse((c) => this.targets.set(c, t)); }

  private buildWheel() {
    this.scene.add(solid('base'), this.shaft, this.wheel);
    this.shaft.add(solid('shaft'));
    this.wheel.add(solid('wheel'), solid('wheel.face', this.wheelFace), solid('wheel.trim', this.trim), solid('wheel.grip', this.grip));
    const screen = solid('wheel.screen');
    this.wheel.add(screen);
    const box = new THREE.Box3().setFromObject(screen);
    if (!box.isEmpty()) {
      const size = box.getSize(new THREE.Vector3()), mid = box.getCenter(new THREE.Vector3());
      // Where the CAD does not say, in front of the wheel's face, which covers the edge of the module.
      const at: { z: number; width: number } | undefined = (G as { screen?: { z: number; width: number } }).screen;
      const w = at?.width ?? size.x * 0.92;
      const glass = new THREE.Mesh(new THREE.PlaneGeometry(w, (w * DASH.height) / DASH.width),
        new THREE.MeshBasicMaterial({ map: this.dashTexture, toneMapped: false, polygonOffset: true, polygonOffsetFactor: -2 }));
      glass.position.set(mid.x, mid.y, at?.z ?? new THREE.Box3().setFromObject(solid('wheel.face')).max.z + 0.3);
      this.wheel.add(glass);
    }
    for (const id of ['paddle_left', 'paddle_right']) {
      const group = solid(id.replace('_', '.'));
      const holder = new THREE.Group();
      holder.add(group);
      this.wheel.add(holder);
      this.tag(holder, { kind: 'input', id });
      this.paddles.push({ id, group: holder, press: 0 });
    }
    for (let i = 1; i <= BUTTON_COUNT; i++) {
      if (!parts(`button.${i}`).length) continue;
      const cap = material(DISCS ? parts(`button.${i}`)[0].color : '#c4161c', 0.45);
      const group = solid(`button.${i}`, cap);
      const box = new THREE.Box3().setFromObject(group), mid = box.getCenter(new THREE.Vector3());
      const size = DISCS?.[i - 1] ?? (box.max.x - box.min.x) * 0.8;
      const art = sticker(size, size, 12), legend = art.mesh;
      legend.position.set(mid.x, mid.y, box.max.z + 0.08);
      group.add(legend);
      group.userData.radius = (box.max.x - box.min.x) / 2;
      group.userData.centre = new THREE.Vector3(mid.x, mid.y, box.max.z - 1.6);
      this.wheel.add(group);
      this.tag(group, { kind: 'input', id: `btn${i}` });
      this.buttons.push({ group, cap, art, size, press: 0 });
    }
  }

  private buildKnobs() {
    const sizes = dialSizes(), face = new THREE.Box3().setFromObject(solid('wheel.face')).max.z;
    for (const n of KNOBS) {
      if (!parts(`knob.${n}`).length) continue;
      const cap = material('#17181a', 0.45), group = new THREE.Group(), body = new THREE.Group();
      // The cap takes the chosen colour; a model without one colours the knob, but not the mark on it.
      const top = parts(`knob.${n}.cap`), all = [...parts(`knob.${n}`), ...top], corners = (p: (typeof all)[number]) => p.geometry.getAttribute('position').count;
      const main = top[0] ?? all.reduce((a, b) => (corners(b) > corners(a) ? b : a));
      for (const p of all) body.add(new THREE.Mesh(p.geometry, p === main ? cap : material(p.color, 0.5)));
      const box = new THREE.Box3().setFromObject(body), mid = box.getCenter(new THREE.Vector3());
      // The mark sticks out of some knobs, so the middle of the box is not always the axis.
      const axis = DIALS?.[n - 1]?.centre;
      if (axis) { mid.x = axis[0]; mid.y = axis[1]; }
      body.position.set(-mid.x, -mid.y, 0);
      group.position.set(mid.x, mid.y, 0);
      group.add(body);
      group.userData.radius = (box.max.x - box.min.x) / 2;
      group.userData.centre = new THREE.Vector3(mid.x, mid.y, box.min.z + 1.5);
      this.wheel.add(group);
      this.tag(group, { kind: 'input', id: `enc${n}_push` });
      const place = DIALS?.[n - 1], { inner, outer } = sizes[n - 1], z = (place?.z ?? face) + 0.1;
      const dial = sticker(outer * 2, outer * 2, 20);
      dial.mesh.position.set(mid.x, mid.y, z);
      this.wheel.add(dial.mesh);
      this.tag(dial.mesh, { kind: 'input', id: `enc${n}_push` });
      const plate = place?.plate ? sticker(PLATE.width, PLATE.height, 20) : null;
      if (plate) {
        plate.mesh.position.set(place!.plate![0], place!.plate![1], (place!.plate![2] ?? face) + 0.1);
        this.wheel.add(plate.mesh);
        this.tag(plate.mesh, { kind: 'input', id: `enc${n}_push` });
      }
      this.knobs[n - 1] = { group, cap, dial, plate, inner, outer, turn: 0, shown: 0, press: 0 };
    }
  }

  /** The rev lights, left to right, each with its own light. */
  private buildLeds() {
    const lights = lumps('wheel.leds');
    for (const g of lights.slice(0, LED_COUNT)) {
      const m = material('#2a2d30', 0.4);
      this.leds.push(m);
      this.wheel.add(new THREE.Mesh(g, m));
    }
  }

  private buildPedals() {
    this.pedalsRoot.position.fromArray(G.pedals_offset);
    this.pedalsRoot.add(solid('pedals.base'), (this.clutchBase = solid('pedals.clutch_base')));
    this.scene.add(this.pedalsRoot);
    for (const id of PEDALS) {
      const root = new THREE.Group();
      root.position.x = G.pedal_x[id];
      // Each moving group turns about its own pin; the geometry is moved back by it.
      const about = (pin: THREE.Vector2, ...children: THREE.Object3D[]) => {
        const g = new THREE.Group();
        g.position.set(0, pin.x, pin.y);
        for (const c of children) { c.position.y -= pin.x; c.position.z -= pin.y; g.add(c); }
        return g;
      };
      const face = new THREE.Group();
      const faceMaterial = material('#8d8f92', 0.35, 0.55);
      const vibration = id === 'clutch' ? null : solid(roleOf('pedal.vibration', id));
      const arm = about(PIVOT, solid(roleOf('pedal.arm', id)), face, ...(vibration ? [vibration] : []));
      const cylinder = about(ANCHOR, solid(roleOf('pedal.cylinder', id)));
      const rod = about(EYE, solid(roleOf('pedal.rod', id)));
      // The spring gets a frame whose y axis runs along the piston, to be squeezed.
      const spring = new THREE.Group(), coil = solid(roleOf('pedal.spring', id)), turn = new THREE.Group();
      coil.position.set(0, -ANCHOR.x, -ANCHOR.y);
      turn.rotation.x = -Math.atan2(REST.y, REST.x);
      turn.add(coil);
      const box = new THREE.Box3().setFromObject(turn, true);
      turn.position.y = -box.min.y;
      spring.position.set(0, box.min.y * Math.cos(Math.atan2(REST.y, REST.x)), box.min.y * Math.sin(Math.atan2(REST.y, REST.x)));
      spring.rotation.x = Math.atan2(REST.y, REST.x);
      spring.userData.length = box.max.y - box.min.y;
      spring.add(turn);
      cylinder.add(spring);
      root.add(solid(roleOf('pedal.fixed', id)), arm, cylinder, rod);
      this.pedalsRoot.add(root);
      this.tag(root, { kind: 'pedal', id });
      this.pedals[id] = { root, arm, cylinder, rod, spring, face, faceMaterial, built: '', travel: 0, vibration };
    }
  }

  /** A strip of race kerb around the rig. */
  private buildFloor() {
    const y = G.pedals_offset[1] - 24;
    const R = 520, n = 44;
    for (let i = 0; i < n; i++) {
      const seg = new THREE.Mesh(new THREE.RingGeometry(R, R + 58, 6, 1, (i / n) * Math.PI * 2, (Math.PI * 2) / n),
        new THREE.MeshStandardMaterial({ color: i % 2 ? '#f1f0ec' : '#c4161c', roughness: 0.9 }));
      seg.rotation.x = -Math.PI / 2;
      seg.position.y = y;
      this.scene.add(seg);
    }
    const shade = new THREE.Mesh(new THREE.CircleGeometry(R, 72), new THREE.ShadowMaterial({ opacity: 0.28 }));
    shade.rotation.x = -Math.PI / 2;
    shade.position.y = y;
    this.scene.add(shade);
  }

  private bindPointer() {
    const ray = new THREE.Raycaster(), at = new THREE.Vector2();
    const hit = (e: PointerEvent): Target | null => {
      const r = this.canvas.getBoundingClientRect();
      at.set(((e.clientX - r.left) / r.width) * 2 - 1, -((e.clientY - r.top) / r.height) * 2 + 1);
      ray.setFromCamera(at, this.camera);
      const first = ray.intersectObjects(this.scene.children, true).find((h) => {
        for (let o: THREE.Object3D | null = h.object; o; o = o.parent) if (!o.visible) return false;
        return h.object !== this.ring && !((h.object as THREE.Mesh).material instanceof THREE.ShadowMaterial);
      });
      return (first && this.targets.get(first.object)) ?? null;
    };
    let down: { x: number; y: number; target: Target | null } | null = null;
    this.canvas.addEventListener('pointerdown', (e) => {
      down = { x: e.clientX, y: e.clientY, target: hit(e) };
      if (down.target?.kind === 'input') { this.onHold(down.target.id); this.controls.enabled = false; }
      this.flight = null;
    }, true);
    const up = (e: PointerEvent) => {
      if (!down) return;
      this.onHold(null);
      this.controls.enabled = true;
      if (down.target && Math.hypot(e.clientX - down.x, e.clientY - down.y) < 6) this.onPick(down.target);
      down = null;
    };
    addEventListener('pointerup', up);
    addEventListener('pointercancel', () => { down = null; this.onHold(null); this.controls.enabled = true; });
    this.canvas.addEventListener('pointermove', (e) => { if (!down && e.pointerType === 'mouse') this.canvas.style.cursor = hit(e) ? 'pointer' : 'grab'; });
  }

  setView(view: View, now = false) {
    this.view = view;
    const spot = this.spot(view);
    if (now || matchMedia('(prefers-reduced-motion: reduce)').matches) {
      this.camera.position.copy(spot.eye);
      this.controls.target.copy(spot.look);
      this.flight = null;
    } else this.flight = { from: this.camera.position.clone(), to: spot.eye, look0: this.controls.target.clone(), look1: spot.look, t: 0 };
  }

  /** Eye and target that fit the view's box in the present window. */
  private spot(view: View) {
    const [px, py, pz] = G.pedals_offset;
    const f = {
      wheel: { look: [0, -5, -40], dir: [0.42, 0.24, 1], w: 370, h: 300 },
      pedals: { look: [px - 130, py + 70, pz - 40], dir: [0.55, 0.42, 1], w: 430, h: 290 },
      all: { look: [0, py / 2 + 5, -60], dir: [0.55, 0.3, 1], w: 520, h: 300 - py },
    }[view];
    const tan = Math.tan((this.camera.fov * Math.PI) / 360);
    const d = Math.max(f.h / 2 / tan, f.w / 2 / (tan * this.camera.aspect)) + 120;
    const look = new THREE.Vector3().fromArray(f.look);
    return { look, eye: new THREE.Vector3().fromArray(f.dir).normalize().multiplyScalar(d).add(look) };
  }

  private resize() {
    const { clientWidth: w, clientHeight: h } = this.canvas;
    if (!w || !h) return;
    this.renderer.setSize(w, h, false);
    this.camera.aspect = w / h;
    this.camera.updateProjectionMatrix();
    this.setView(this.view, true);
  }

  select(id: string) { this.selected = id; }

  setLooks(looks: Looks) {
    this.trim.color.set(looks.trim);
    this.grip.color.set(looks.grip);
    this.wheelFace.color.set(looks.face);
    this.buttons.forEach((b, i) => {
      const look = looks.buttons[i];
      if (!DISCS) b.cap.color.set(look.color);
      b.art.draw(JSON.stringify([look, this.font]), () => buttonArt(look), (b.size * 12) / 2 / BUTTON_RADIUS);
    });
    this.knobs.forEach((k, i) => {
      const look = looks.knobs[i], key = JSON.stringify([look, this.font]);
      k.cap.color.set(look.color);
      k.dial.mesh.visible = look.dial;
      k.dial.draw(key, () => dialArt(look, k.inner, k.outer));
      if (k.plate) { k.plate.mesh.visible = !!look.text.trim(); k.plate.draw(key, () => plateArt(look)); }
    });
    for (const id of PEDALS) this.setFace(id, looks.pedals[id]);
    this.clutchBase.visible = looks.pedals.clutch.installed;
  }

  private setFace(id: PedalId, look: PedalLook) {
    const node = this.pedals[id];
    node.root.visible = look.installed;
    node.faceMaterial.color.set(look.color);
    const key = [look.style, look.width, look.height, look.offset].join();
    if (node.built === key) return;
    node.built = key;
    for (const c of node.face.children) if (c.userData.own) (c as THREE.Mesh).geometry.dispose();
    node.face.clear();
    const [x, y, z] = G.face_seat;
    let mesh: THREE.Mesh;
    if (look.style !== 'ribbed' && look.style !== 'drilled' && look.style !== 'rally') {
      const g = parts(`face.${look.style}`)[0].geometry;
      g.computeBoundingBox();
      const box = g.boundingBox!, mid = box.getCenter(new THREE.Vector3());
      const std = FACES[look.style];
      mesh = new THREE.Mesh(g, node.faceMaterial);
      mesh.scale.set(look.width / std.width, look.height / std.height, 1);
      mesh.position.set(mid.x * (1 - mesh.scale.x), mid.y * (1 - mesh.scale.y) + look.offset, 0);
    } else {
      mesh = new THREE.Mesh(faceGeometry(look.style, look.width, look.height, look.offset), node.faceMaterial);
      mesh.userData.own = true;
      mesh.rotation.x = -(G.face_tilt_deg * Math.PI) / 180;
      mesh.position.set(x, y, z);
      mesh.translateY(look.offset);
    }
    mesh.castShadow = mesh.receiveShadow = true;
    node.face.add(mesh);
    this.targets.set(mesh, { kind: 'pedal', id });
  }

  render(live: Live | null, telemetry: Telemetry | null, values: Values, page: number, testVibration: number) {
    const now = performance.now(), dt = Math.min(0.1, (now - this.last) / 1000);
    this.last = now;
    const ease = 1 - Math.exp(-dt * 28);
    const angle = -((live?.angle ?? 0) * Math.PI) / 180;
    const attached = !live || (live.flags & 1) !== 0;
    this.detach += ((attached ? 0 : 1) - this.detach) * (1 - Math.exp(-dt * 7));
    this.wheel.position.z = this.detach * 85;
    this.wheel.rotation.z = angle;
    this.shaft.rotation.z = angle;
    const held = (i: number) => (live && live.inputs & (1 << i) ? 1 : 0);
    this.buttons.forEach((b, i) => { b.press += (held(i) - b.press) * ease; b.group.position.z = -1.8 * b.press; });
    this.paddles.forEach((p, i) => { p.press += (held(12 + i) - p.press) * ease; p.group.position.z = 5 * p.press; });

    // Knobs turn by the clicks seen in the inputs, 24 to a turn.
    const clicks = (live?.inputs ?? 0) & ~this.inputs;
    this.inputs = live?.inputs ?? 0;
    this.knobs.forEach((k, i) => {
      const bit = inputBit(`enc${i + 1}_cw`);
      if (clicks & (1 << bit)) k.turn -= Math.PI / 12;
      if (clicks & (2 << bit)) k.turn += Math.PI / 12;
      k.shown += (k.turn - k.shown) * ease;
      k.press += (held(bit + 2) - k.press) * ease;
      k.group.rotation.z = k.shown;
      k.group.position.z = -1.2 * k.press;
    });
    const lit = revLights(telemetry, values['leds.start'], values['leds.blink'], now);
    this.leds.forEach((m, i) => {
      m.emissive.set(lit[i] ? ledColor(i) : '#000');
      m.emissiveIntensity = 0.4 + 2 * values['leds.brightness'];
    });

    PEDALS.forEach((id, i) => {
      const p = this.pedals[id];
      p.travel += (this.travel(live, values, id, i) - p.travel) * ease;
      this.posePedal(p);
      const buzz = p.vibration && (testVibration === i || (telemetry && !telemetry.paused && i === 1 && telemetry.abs));
      if (p.vibration) p.vibration.position.x = buzz ? Math.sin(now / 6) * 0.7 : 0;
    });

    const at = /^(btn|enc)(\d+)/.exec(this.selected), node = at && (at[1] === 'btn' ? this.buttons : this.knobs)[Number(at[2]) - 1];
    this.ring.visible = !!node;
    if (node) {
      this.ring.position.copy(node.group.userData.centre as THREE.Vector3);
      this.ring.scale.setScalar(((node.group.userData.radius as number) + 1) / RING);
    }

    drawDash(this.dash, telemetry, live, values, page);
    this.dashTexture.needsUpdate = true;

    if (this.flight) {
      const f = this.flight;
      f.t = Math.min(1, f.t + dt / 0.7);
      const k = f.t * f.t * (3 - 2 * f.t);
      this.camera.position.lerpVectors(f.from, f.to, k);
      this.controls.target.lerpVectors(f.look0, f.look1, k);
      if (f.t >= 1) this.flight = null;
    }
    this.controls.update();
    this.renderer.render(this.scene, this.camera);
  }

  /** Mechanical travel 0..1, from the sensor before dead zones and curve. */
  private travel(live: Live | null, v: Values, id: PedalId, i: number): number {
    if (!live) return 0;
    const min = v[`${id}.raw_min`];
    // A load cell barely moves: 100 kg would close the pedal completely.
    const full = v[`${id}.mode`] === 1 ? min + 100 * v[`${id}.counts_per_kg`] : v[`${id}.raw_max`];
    return full === min ? 0 : Math.min(1, Math.max(0, (live.raw[i] - min) / (full - min)));
  }

  private posePedal(p: PedalNode) {
    const a = (-p.travel * G.pedal_travel_deg * Math.PI) / 180; // away from the driver
    p.arm.rotation.x = a;
    const c = Math.cos(a), s = Math.sin(a), y = EYE.x - PIVOT.x, z = EYE.y - PIVOT.y;
    const eye = new THREE.Vector2(PIVOT.x + y * c - z * s, PIVOT.y + y * s + z * c);
    const d = eye.clone().sub(ANCHOR);
    const turn = Math.atan2(d.y, d.x) - Math.atan2(REST.y, REST.x);
    p.cylinder.rotation.x = turn;
    p.rod.rotation.x = turn;
    p.rod.position.set(0, eye.x, eye.y);
    p.spring.scale.y = Math.max(0.2, 1 - (REST.length() - d.length()) / (p.spring.userData.length as number));
  }
}
