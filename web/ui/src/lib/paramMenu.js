// paramMenu.js — what can be done with a setting, the same everywhere. paramMenu: its right-click menu (back to the
// sound's value, to the default, copy and paste a value between settings as a position of their ranges, then the
// modulators that can move it). modMenu: what the "mod" button at the end of its row offers (a modulator to move
// it: an envelope, an LFO, a macro, a controller). laneMenu: what the chip of one of its lanes offers (swap its two
// ends, remove it, another modulator). A route starts with a range of a quarter of the setting's travel
// (routes.startRange); a macro over a third of it, placed so that the sound does not change.
import { toNorm, fromNorm, format } from './synth.js';
import { human } from './naming.js';
import * as R from './routes.js';

let clip = null; // the value copied: {norm, text}

// the modulators that can move a setting, by their route source name
const SOURCES = [['mseg1', 'Global env 1'], ['mseg2', 'Global env 2'], ['mlfo1', 'Global LFO 1'], ['mlfo2', 'Global LFO 2'],
  ['seq1', 'Step seq 1'], ['seq2', 'Step seq 2'], ['slip', 'Slip'], ['mod_wheel', 'Mod wheel'], ['velocity', 'Velocity'], ['aftertouch', 'Aftertouch'], ['note', 'Key tracking'], ['random', 'Random per note']];

// a route from source `src` (its name) to setting d; false when every route is in use
function modulate(s, d, src) {
  if (!R.addTo(s, d, src)) { s.say('Every route of the sound is in use (8): remove one first.'); return false; }
  s.say(`${R.srcName(src)} now moves ${human(d.name)}: drag the two ends of its range.`);
  return true;
}

// macro k moves d over a third of its range, from where the macro and the setting are now
function toMacro(s, d, k) {
  if (s.macroMaps.some((m) => m.macro === k && m.dst?.id === d.id)) { s.say(`${s.macroName(k)} already moves ${human(d.name)}.`); return; }
  const m = s.macroMaps.find((x) => !x.dst) ?? s.macroMaps.find((x) => x.macro < 0);
  if (!m) { s.say('Every macro target is in use (32): remove one in a macro first.'); return; }
  const now = toNorm(d, s.values[d.id] ?? d.def), v = s.getP(`macro${k + 1}`), span = 1 / 3;
  const from = Math.max(0, Math.min(1 - span, now - v * span));
  s.setP(`map${m.slot}_destination`, d.id + 1);
  s.setP(`map${m.slot}_from`, from);
  s.setP(`map${m.slot}_to`, from + span);
  s.setP(`map${m.slot}_macro`, k + 1);
  s.say(`${s.macroName(k)} now moves ${human(d.name)}.`);
}

// can a modulator move it? a live setting of the instrument or of the effects, not a choice
export const movable = (s, d) => !d.labels && [...s.macroTargets.engine, ...s.macroTargets.fx].some((x) => x.id === d.id);

// the modulators, as menu items: envelopes, LFOs and controllers (a route), then the macros
export function modMenu(s, d) {
  const srcs = R.srcLabels(s, 'part');
  return [{ heading: 'Move it with' },
    ...SOURCES.filter(([n]) => srcs.includes(n)).map(([n, label]) => ({ label, color: R.srcColor(n), run: () => modulate(s, d, n) })),
    { heading: 'A macro' },
    ...s.macroNames.map((name, k) => ({ label: name ? `Macro ${k + 1} · ${name}` : `Macro ${k + 1}`, color: R.srcColor('macro1'), run: () => toMacro(s, d, k) }))];
}

// a lane's ends set (normalized): a route's range, or a macro target's (within the setting)
export function setLane(s, lane, from, to) {
  if (lane.type === 'route') return R.setRange(s, R.get(s, lane.key), from, to);
  const c = (v) => Math.min(1, Math.max(0, v));
  s.setP(`map${lane.slot}_from`, c(from));
  s.setP(`map${lane.slot}_to`, c(to));
}
export function removeLane(s, lane) {
  if (lane.type === 'route') return R.clear(s, lane.key);
  s.setP(`map${lane.slot}_macro`, 0);
  s.setP(`map${lane.slot}_destination`, 0);
}
export function laneMenu(s, d, lane) {
  const name = lane.type === 'macro' ? s.macroName(+lane.src.slice(5) - 1) : R.srcName(lane.src);
  return [{ heading: name },
    { label: 'Swap the two ends (the other way)', run: () => setLane(s, lane, lane.to, lane.from) },
    { label: `Remove ${name} from it`, run: () => removeLane(s, lane) },
    '-', ...modMenu(s, d).map((it) => (it.heading === 'Move it with' ? { heading: 'Add another' } : it))];
}

export function paramMenu(s, d, base) {
  const value = s.values[d.id] ?? d.def;
  const items = [
    { label: `Back to the sound's value (${format(d, base)})`, run: () => s.setValue(d, base), disabled: Math.abs(value - base) < 1e-9 },
    { label: `Default (${format(d, d.def)})`, run: () => s.setValue(d, d.def), disabled: Math.abs(value - d.def) < 1e-9 },
    '-',
    { label: 'Copy the value', run: () => { clip = { norm: toNorm(d, value), text: format(d, value) }; } },
    { label: clip ? `Paste (${clip.text})` : 'Paste', run: () => s.setValue(d, fromNorm(d, clip.norm)), disabled: !clip },
  ];
  return movable(s, d) ? [...items, '-', ...modMenu(s, d)] : items;
}
