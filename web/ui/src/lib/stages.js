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
    .map(([title, ps, st]) => ({ key: st.id, title, ps: ps.map((p) => ({ ...p, label: p.label.replace(/^Part (\w)/, (_, c) => c.toUpperCase()) })), st }));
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
export const stageOn = (s, st) => !st?.enable || Math.abs(s.getP(st.enable) - st.off) > 1e-6;
export function toggleStage(s, st) {
  if (stageOn(s, st)) { lastOn[st.enable] = s.getP(st.enable); s.setP(st.enable, st.off); }
  else s.setP(st.enable, lastOn[st.enable] ?? st.on);
}
