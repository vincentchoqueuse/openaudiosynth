// paramMenu.js — what a right-click offers on a setting, the same everywhere: back to the sound's value, to the
// default, copy and paste a value (between settings: as a position of their ranges), then, for a setting that can be
// moved live, a modulator to move it (a new route, at a quarter of its range) and a macro to move it (a target of
// the macro, over a third of its range, placed so that the sound does not change).
import { toNorm, fromNorm, format } from './synth.js';
import { human } from './naming.js';
import * as R from './routes.js';

let clip = null; // the value copied: {norm, text}

// the modulators a route can take, by their route source name
const SOURCES = [['mlfo1', 'Global LFO 1'], ['mlfo2', 'Global LFO 2'], ['mseg1', 'Global env 1'], ['mseg2', 'Global env 2'],
  ['mod_wheel', 'Mod wheel'], ['velocity', 'Velocity'], ['aftertouch', 'Aftertouch'], ['random', 'Random per note']];

// a route from source `src` (its name) to setting d; false when every route is in use
function modulate(s, d, src) {
  const k = R.addFrom(s, 'part', src);
  if (!k) { s.say('Every route of the sound is in use (8): remove one first.'); return false; }
  const { r } = R.parse(k);
  s.setP(`route${r}_destination`, d.id + 1);
  s.setP(`route${r}_amount`, 0.25);
  s.say(`${R.srcName(src)} now moves ${human(d.name)}: set how much in its row (Moved by).`);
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

export function paramMenu(s, d, base) {
  const value = s.values[d.id] ?? d.def;
  const items = [
    { label: `Back to the sound's value (${format(d, base)})`, run: () => s.setValue(d, base), disabled: Math.abs(value - base) < 1e-9 },
    { label: `Default (${format(d, d.def)})`, run: () => s.setValue(d, d.def), disabled: Math.abs(value - d.def) < 1e-9 },
    '-',
    { label: 'Copy the value', run: () => { clip = { norm: toNorm(d, value), text: format(d, value) }; } },
    { label: clip ? `Paste (${clip.text})` : 'Paste', run: () => s.setValue(d, fromNorm(d, clip.norm)), disabled: !clip },
  ];
  const live = [...s.macroTargets.engine, ...s.macroTargets.fx].some((x) => x.id === d.id);
  if (!live || d.labels) return items;
  const srcs = R.srcLabels(s, 'part');
  items.push('-', { heading: 'Modulate by' },
    ...SOURCES.filter(([n]) => srcs.includes(n)).map(([n, label]) => ({ label, run: () => modulate(s, d, n) })),
    { heading: 'Move with a macro' },
    ...s.macroNames.map((name, k) => ({ label: name ? `Macro ${k + 1} · ${name}` : `Macro ${k + 1}`, run: () => toMacro(s, d, k) })));
  return items;
}
