// stages.js — the stages of the sound as rows: the instrument's (from its stage descriptors, in the order its signal
// flows) and the effect chain's (dsp/synth.c synth_fx_stages), each with its parameters, a role, a one-line summary
// of its main settings and its on / off switch. Shared by the tables of the Synth view and the side panel.
import { byStage, grouped, human } from './naming.js';
import { format } from './synth.js';
import { PART_PARAM, MOD_PARAM } from './synth.js';
import { ENGINE_UI } from './engineui.js';

export const ROLE = { source: 'Source', filter: 'Filter', amp: 'Amp', mod: 'Modulator', voice: 'Voice', fx: 'Effect', event: 'Note' };
const RANK = { source: 0, filter: 1, amp: 2, mod: 3, voice: 4 };

// the instrument's stages: [{key, title, ps: [{d, label}], st}] (st null for an engine without stage descriptors)
export function engineStages(s) {
  const e = s.engine;
  if (!e) return [];
  if (!e.stages?.length) // grouped by name: the sampler's "pad1_..." are its samplers ("Sampler 1"), its others its kit
    return grouped(e.params).map(([title, ps]) => ({ key: 'g:' + title, ps, st: null,
      title: e.name === 'sampler' ? title.replace(/^Pad (\d+)$/, 'Sampler $1').replace(/^Main$/, 'Kit') : title }));
  return byStage(e.stages, e.params).map(([title, ps, st], i) => ({ key: st?.id ?? 'g:' + title, title, ps, st, i }))
    .sort((a, b) => (RANK[a.st?.kind] ?? 5) - (RANK[b.st?.kind] ?? 5) || a.i - b.i);
}
// the effect chain's stages, in the order the signal goes through them now
export function fxStages(s) {
  const shared = s.shared.filter((d) => d.id < PART_PARAM);
  return byStage(s.fxStages, shared, false).map(([title, ps, st]) => ({ key: st.id, title, ps, st }));
}
// the way of a note before the engine (dsp/global_params.c synth_event_stages): the part's input, then the note effects
export function eventStages(s) {
  const part = s.shared.filter((d) => d.id >= PART_PARAM && d.id < MOD_PARAM);
  return byStage(s.catalog?.event ?? [], part, false)
    .map(([title, ps, st]) => ({ key: st.id, title, ps: ps.map((p) => ({ ...p, label: p.label.replace(/^Part (\w)/, (_, c) => c.toUpperCase()) })), st }))
    .map((r) => (r.key === 'input' ? { ...r, title: 'Keyboard', ps: [...r.ps, ...keyboardExtra(s)] } : r));
}
// the Keyboard: the part's input, then how the instrument plays (its voice stage: poly / mono / legato, glide, bend
// range...), then the tuning (temperament, root, A4, and the twelve degrees of a custom one)
function keyboardExtra(s) {
  const st = s.engine?.stages?.find((x) => x.kind === 'voice' && x.id === 'voice');
  const voice = st ? (s.engine.params ?? []).filter((d) => st.params.split(' ').some((t) => (t.endsWith('_') ? d.name.startsWith(t) : d.name === t)))
    .map((d) => ({ d, label: human(d.name) })) : [];
  const custom = s.byName.tuning?.labels?.[Math.round(s.getP('tuning'))] === 'custom';
  const tuning = s.shared.filter((d) => d.id < PART_PARAM && /^(tuning|a4_hz|tune_\d+)/.test(d.name) && (custom || !/^tune_\d+$/.test(d.name)))
    .map((d) => ({ d, label: d.name === 'a4_hz' ? 'A4' : /^tune_\d+$/.test(d.name) ? `Degree ${+d.name.slice(5)}` : human(d.name.replace(/^tuning_?/, '') || 'temperament') }));
  return [...voice, ...tuning];
}
// a stage of any, by key
export const stageByKey = (s, key) => [...engineStages(s), ...fxStages(s), ...eventStages(s)].find((x) => x.key === key);

// the settings a route or a macro can move, by module in the order of the sound (the instrument's stages, then the
// effects): [{value: d.id + off, label, group}], for a two-level menu (Select.svelte)
export function movableOptions(s, off = 0) {
  const ok = new Set([...s.macroTargets.engine, ...s.macroTargets.fx].map((d) => d.id)), out = [], seen = new Set();
  for (const r of [...engineStages(s), ...fxStages(s)])
    for (const { d, label } of r.ps) if (ok.has(d.id) && !seen.has(d.id)) { seen.add(d.id); out.push({ value: d.id + off, label, group: r.title }); }
  for (const id of ok) if (!seen.has(id)) { const d = s.paramById(id); out.push({ value: id + off, label: human(d.name), group: 'Other' }); }
  return out;
}

// how an engine presents a parameter (engineui.js): 'main', 'more' or 'hide', and its label
export const placeOf = (s, d) => ENGINE_UI[s.engine?.name]?.place?.(d, s) ?? 'main';
export const labelOf = (s, d, label) => ENGINE_UI[s.engine?.name]?.label?.(d, s) ?? label;

// the first main settings of a stage, as one line ("Mix 0.25 · Cutoff 1.2 kHz · Resonance 40 %"); its switch is left
// out when it is only on / off (a mix or a level that switches it says how much)
export function summary(s, row, n = 3, engine = true) {
  return summaryParams(s, row, n, engine).map(({ d, label }) => `${label} ${format(d, s.getP(d.name))}`).join(' · ');
}
// the same settings, as [{d, label}]: what a table's summary shows and lets be dragged (Scrub.svelte)
export function summaryParams(s, row, n = 3, engine = true) {
  // its switch is left out when it is only off / on; a switch with more choices (a mode) says which
  const onoff = (d) => d.name === row.st?.enable && (d.labels ? d.labels.length <= 2 : d.curve === 'int');
  const zone = (d) => /(_zone|_key_(low|high|fade))$/.test(d.name); // a source's MIDI filter: in its panel, not its summary
  const ps = (row.ps ?? []).filter(({ d }) => !onoff(d) && !zone(d) && (!engine || placeOf(s, d) === 'main'));
  return ps.slice(0, n).map(({ d, label }) => ({ d, label: engine ? labelOf(s, d, label) : label }));
}

// a stage's switch: on when its enabling parameter is away from its off value; off remembers the value to come back to
const lastOn = {};
// an instrument's own modulator with no switch of its own: the settings that carry what it does (its depths), all at 0
// when it is off; wt's envelope and LFOs act through the slots of its matrix that they feed
const DEPTHS = {
  va: { fenv: ['fenv_amount'], lfo: ['lfo_pitch', 'lfo_cutoff', 'lfo_pwm', 'wheel_vibrato'],
        motion: ['drift', 'tolerance', 'jitter', 'lfo2_detune', 'lfo3_detune', 'lfo4_detune', 'lfo2_depth_mod'] },
  mono: { fenv: ['contour'], mod: ['mod_pitch', 'mod_cutoff'] },
  wt: { matrix: [1, 2, 3, 4, 5, 6].map((k) => `mod${k}_amount`) },
  drone: { motion: ['depth'] },
  micro: { pitch_env: ['pitch_amount'] },
  kick: { pitch_env: ['pitch_range'] },
  modal: { motion: ['variation'] },
};
export function depthsOf(s, st) {
  if (!st || st.enable || st.kind !== 'mod') return null;
  const e = s.engine?.name;
  if (e === 'wt' && /^(env2|lfo1|lfo2)$/.test(st.id)) // the matrix slots this one feeds
    return [1, 2, 3, 4, 5, 6].filter((k) => { const d = s.byName[`mod${k}_source`]; return d?.labels?.[Math.round(s.getP(`mod${k}_source`) - d.min)] === st.id; })
      .map((k) => `mod${k}_amount`);
  return (DEPTHS[e]?.[st.id] ?? []).filter((n) => s.byName[n]);
}
export const stageOn = (s, st) => {
  if (st?.enable) return Math.abs(s.getP(st.enable) - st.off) > 1e-6;
  const ds = depthsOf(s, st);
  return !ds || !ds.length ? !ds : ds.some((n) => Math.abs(s.getP(n)) > 1e-9);
};
export function toggleStage(s, st) {
  const ds = depthsOf(s, st);
  if (ds) { // its depths to 0 and back (back to their defaults, or a quarter of the first one's range, when none was kept)
    const key = `${s.engine?.name}:${st.id}`;
    if (stageOn(s, st)) { lastOn[key] = ds.map((n) => [n, s.getP(n)]); ds.forEach((n) => s.setP(n, 0)); return; }
    const kept = lastOn[key]?.filter(([n, v]) => ds.includes(n) && v !== 0);
    if (kept?.length) kept.forEach(([n, v]) => s.setP(n, v));
    else {
      const defs = ds.map((n) => s.byName[n]).filter((d) => d.def !== 0);
      if (defs.length) defs.forEach((d) => s.setValue(d, d.def));
      else { const d = s.byName[ds[0]]; if (d) s.setValue(d, d.min + 0.25 * (d.max - d.min)); }
    }
    return;
  }
  if (stageOn(s, st)) { lastOn[st.enable] = s.getP(st.enable); s.setP(st.enable, st.off); }
  else s.setP(st.enable, lastOn[st.enable] ?? st.on);
}
