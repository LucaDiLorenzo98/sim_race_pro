import type { ParamKey } from './device/params';
import { Act } from './device/protocol';

/** The wheel's inputs in the board's order: the index is the bit in Live.inputs. */
export const INPUTS: { id: string; name: string }[] = [
  ...Array.from({ length: 12 }, (_, i) => ({ id: `btn${i + 1}`, name: `Pulsante ${i + 1}` })),
  { id: 'paddle_left', name: 'Paletta sinistra' }, { id: 'paddle_right', name: 'Paletta destra' },
  ...[1, 2, 3].flatMap((n) => [
    { id: `enc${n}_cw`, name: `Manopola ${n}, a destra` }, { id: `enc${n}_ccw`, name: `Manopola ${n}, a sinistra` },
    { id: `enc${n}_push`, name: `Manopola ${n}, premuta` },
  ]),
];
export const inputKey = (id: string) => `input.${id}` as ParamKey;
export const inputBit = (id: string) => INPUTS.findIndex((i) => i.id === id);

export const COMMANDS: [number, string][] = [
  [Act.HatUp, 'Croce su'], [Act.HatRight, 'Croce destra'], [Act.HatDown, 'Croce giù'], [Act.HatLeft, 'Croce sinistra'],
];
export const INTERNAL: [number, string][] = [
  [Act.ForceUp, 'Forza +5%'], [Act.ForceDown, 'Forza −5%'], [Act.PageNext, 'Pagina schermo successiva'],
  [Act.PagePrev, 'Pagina schermo precedente'], [Act.Center, 'Raddrizza il volante'], [Act.TorqueToggle, 'Motore acceso/spento'],
];
export function actionName(action: number): string {
  if (action >= 1 && action <= 32) return `Tasto ${action}`;
  return [...COMMANDS, ...INTERNAL].find(([a]) => a === action)?.[1] ?? 'Nessuna';
}
