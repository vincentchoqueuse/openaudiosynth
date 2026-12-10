// mods.js — the modulators of a sound, in the order of their tabs in the Synth view's Modulation pill:
// [label, parameter prefix, route source name, kind ('part' | 'voice': per note), editor ('env' | 'lfo')].
import { session as s } from './session.svelte.js';
import * as R from './routes.js';

export const MODS = [
  ['Global env 1', 'mseg1_', 'mseg1', 'part', 'env'], ['Global env 2', 'mseg2_', 'mseg2', 'part', 'env'], ['Note env', 'vmseg_', 'vmseg', 'voice', 'env'],
  ['Global LFO 1', 'mlfo1_', 'mlfo1', 'part', 'lfo'], ['Global LFO 2', 'mlfo2_', 'mlfo2', 'part', 'lfo'], ['Note LFO', 'vlfo_', 'vlfo', 'voice', 'lfo'],
  ['Step seq 1', 'seq1_', 'seq1', 'part', 'seq'], ['Step seq 2', 'seq2_', 'seq2', 'part', 'seq'],
];

// does a modulator drive anything? (a route from it with a range)
export const drives = (src, kind) => R.keys(kind).some((k) => { const x = R.get(s, k); return x.srcLabel === src && R.active(x); });

// every source of modulation as a row of the Synth table and of the side panel: the eight above, Wander (it moves
// the macros), Slip (at rest, then a movement now and then), then the controllers a route can read (velocity, note, wheels, pressure...), each with the kinds of
// route it feeds: 'part' (the whole sound's 8) and / or 'voice' (each note's 4)
const CTL = ['velocity', 'note', 'random', 'mod_wheel', 'aftertouch', 'pitch_bend', 'pressure', 'slide'];
const CTL_LABEL = { velocity: 'Velocity', note: 'Key tracking', random: 'Random per note', mod_wheel: 'Mod wheel', aftertouch: 'Aftertouch',
  pitch_bend: 'Pitch bend', pressure: 'Note pressure', slide: 'Note slide' };
export function modRows() {
  const part = s.byName.route1_source?.labels ?? [], voice = s.byName.vroute1_source?.labels ?? [];
  return [
    ...MODS.map(([label, prefix, src, kind, ed], i) => ({ key: 'mod' + i, label, prefix, src, kinds: [kind], type: ed === 'env' ? 'Envelope' : ed === 'seq' ? 'Step sequencer' : 'LFO' })),
    ...(s.byName.wander ? [{ key: 'wander', label: 'Wander', src: 'wander', kinds: ['part'], type: 'Random walk' }] : []),
    ...(s.byName.slip_pause ? [{ key: 'slip', label: 'Slip', prefix: 'slip_', src: 'slip', kinds: ['part'], type: 'Slip' }] : []),
    ...CTL.map((src) => ({ key: 'ctl:' + src, label: CTL_LABEL[src], src, ctl: true, type: 'Controller',
                          kinds: [...(part.includes(src) ? ['part'] : []), ...(voice.includes(src) ? ['voice'] : [])] }))
      .filter((r) => r.kinds.length),
  ];
}

// ---- whether a modulator is in use (moving something, or set apart from its defaults, or just put to work): the
// Modulation tab lists a controller only then; the eight modulators of the sound are always there ----
let added = { gen: -1, keys: new Set() };
const addedNow = () => { if (added.gen !== s.patchGen) added = { gen: s.patchGen, keys: new Set() }; return added.keys; };
export const ownSettings = (m) => (m.prefix ? s.shared.filter((d) => d.name.startsWith(m.prefix)) : m.key === 'wander' ? [s.byName.wander, s.byName.wander_rate].filter(Boolean) : []);
export function inUse(m) {
  if (m.key === 'wander') return s.getP('wander') > 0 || addedNow().has(m.key);
  if (addedNow().has(m.key) || (m.ctl && m.moves)) return true; /* a controller: feeding the instrument's matrix too */
  if (m.kinds.some((kind) => R.keys(kind).some((k) => { const x = R.get(s, k); return x.srcLabel === m.src && R.active(x); }))) return true;
  return ownSettings(m).some((d) => Math.abs((s.values[d.id] ?? d.def) - d.def) > 1e-9);
}
export function addMod(m) { addedNow().add(m.key); s.modsGen++; }
// back to its defaults: what it moves let go, its settings as new (Undo brings it back)
export function removeMod(m) {
  for (const kind of m.kinds) for (const k of R.keys(kind)) if (R.get(s, k).srcLabel === m.src) R.clear(s, k);
  for (const d of ownSettings(m)) if (Math.abs((s.values[d.id] ?? d.def) - d.def) > 1e-9) s.setValue(d, d.def);
  addedNow().delete(m.key);
  s.modsGen++;
}

// ---- the sound's eight places of modulators: which modulator each shows ('' None), by default the eight in order;
// another sound starts again from the default ----
let places = { gen: -1, keys: [] };
const pool = () => MODS.map((_, i) => 'mod' + i);
export function modPlaces() {
  if (places.gen !== s.patchGen) places = { gen: s.patchGen, keys: pool() };
  return places.keys;
}
// place k shows modulator `key` ('' None): one shown elsewhere swaps with it; the one leaving for None goes back to its
// defaults (what it moved let go)
export function setModPlace(k, key) {
  const keys = [...modPlaces()], was = keys[k];
  if (was === key) return;
  const j = key ? keys.indexOf(key) : -1;
  if (j >= 0) keys[j] = was;
  else if (was) { const m = modRows().find((r) => r.key === was); if (m) removeMod(m); }
  keys[k] = key;
  places = { gen: s.patchGen, keys };
  s.modsGen++;
}
