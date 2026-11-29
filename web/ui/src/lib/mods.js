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

// every source of modulation as a row of the Synth table and of the side panel: the six above, Wander (it moves
// the macros), then the controllers a route can read (velocity, note, wheels, pressure...), each with the kinds of
// route it feeds: 'part' (the whole sound's 8) and / or 'voice' (each note's 4)
const CTL = ['velocity', 'note', 'random', 'mod_wheel', 'aftertouch', 'pitch_bend', 'pressure', 'slide'];
const CTL_LABEL = { velocity: 'Velocity', note: 'Key tracking', random: 'Random per note', mod_wheel: 'Mod wheel', aftertouch: 'Aftertouch',
  pitch_bend: 'Pitch bend', pressure: 'Note pressure', slide: 'Note slide' };
export function modRows() {
  const part = s.byName.route1_source?.labels ?? [], voice = s.byName.vroute1_source?.labels ?? [];
  return [
    ...MODS.map(([label, prefix, src, kind, ed], i) => ({ key: 'mod' + i, label, prefix, src, kinds: [kind], type: ed === 'env' ? 'Envelope' : ed === 'seq' ? 'Step sequencer' : 'LFO' })),
    ...(s.byName.wander ? [{ key: 'wander', label: 'Wander', src: 'wander', kinds: ['part'], type: 'Random walk' }] : []),
    ...CTL.map((src) => ({ key: 'ctl:' + src, label: CTL_LABEL[src], src, ctl: true, type: 'Controller',
                          kinds: [...(part.includes(src) ? ['part'] : []), ...(voice.includes(src) ? ['voice'] : [])] }))
      .filter((r) => r.kinds.length),
  ];
}
