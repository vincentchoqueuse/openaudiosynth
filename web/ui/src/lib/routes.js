// routes.js — the modulation routes of a sound, read and written by key: 'p1'..'p8' the whole sound's (source,
// destination: any live setting of the instrument, the master or the effects, amount, via) and 'v1'..'v4' each
// note's (source, one of the note's destinations, amount). Shared by the Modulation page's tables and the side panel.
import { human } from './naming.js';
import { toNorm, fromNorm, format } from './synth.js';

const LABEL = { mlfo1: 'Global LFO 1', mlfo2: 'Global LFO 2', mseg1: 'Global env 1', mseg2: 'Global env 2', vmseg: 'Note env', vlfo: 'Note LFO',
  mod_wheel: 'Mod wheel', pitch_bend: 'Pitch bend', wander: 'Wander' };
export const srcName = (l) => (!l || l === 'none' ? '—' : LABEL[l] ?? l.replace(/^macro(\d)$/, 'Macro $1').replace(/^./, (c) => c.toUpperCase()));

export const parse = (key) => ({ kind: key[0] === 'p' ? 'part' : 'voice', r: +key.slice(1), pre: key[0] === 'p' ? 'route' : 'vroute' });
export const keys = (kind) => Array.from({ length: kind === 'part' ? 8 : 4 }, (_, i) => (kind === 'part' ? 'p' : 'v') + (i + 1));
export const srcLabels = (s, kind) => s.byName[(kind === 'part' ? 'route' : 'vroute') + '1_source']?.labels ?? [];

export function get(s, key) {
  const { kind, r, pre } = parse(key);
  const src = Math.round(s.getP(`${pre}${r}_source`)), dst = Math.round(s.getP(`${pre}${r}_destination`));
  return { key, kind, r, pre, src, srcLabel: srcLabels(s, kind)[src], dst, amount: s.getP(`${pre}${r}_amount`),
           via: kind === 'part' ? Math.round(s.getP(`${pre}${r}_via`)) : 0 };
}
// the destination's name
export function dstName(s, x) {
  if (x.kind === 'voice') return human(s.byName.vroute1_destination?.labels?.[x.dst] ?? '');
  const d = s.paramById(x.dst - 1);
  return d ? human(d.name) : '—';
}
// the amount in the destination's units
export function inUnits(s, x) {
  const a = x.amount, sign = (v) => (v >= 0 ? '+' : '');
  if (x.kind === 'voice') { // per-note destinations: pitch +/-12 st, level +/-24 dB, pan, brightness +/-4 oct, timbre
    if (x.dst === 0) return Math.abs(a * 12) < 1 ? `${sign(a)}${(a * 1200).toFixed(0)} ct` : `${sign(a)}${(a * 12).toFixed(2)} st`;
    if (x.dst === 1) return `${sign(a)}${(a * 24).toFixed(1)} dB`;
    if (x.dst === 3) return `${sign(a)}${(a * 4).toFixed(2)} oct`;
    return `${sign(a)}${(a * 100).toFixed(0)} %`;
  }
  const d = s.paramById(x.dst - 1);
  if (!d) return '';
  const v = d.curve === 'exp' ? a * Math.log2(d.max / d.min) : a * (d.max - d.min);
  return `${sign(v)}${+v.toPrecision(3)} ${d.curve === 'exp' ? 'oct' : d.unit || ''}`.trim();
}
export const inUse = (s, key) => get(s, key).src > 0;
export const free = (s, kind) => keys(kind).find((k) => !inUse(s, k));

export function setSource(s, key, v) {
  const { kind, r, pre } = parse(key);
  if (!v) return clear(s, key);
  s.setP(`${pre}${r}_source`, v);
  const dests = s.macroTargets.engine;
  if (kind === 'part' && !Math.round(s.getP(`${pre}${r}_destination`)) && dests.length) s.setP(`${pre}${r}_destination`, dests[0].id + 1);
}
export function clear(s, key) {
  const { kind, r, pre } = parse(key);
  s.setP(`${pre}${r}_amount`, 0);
  s.setP(`${pre}${r}_source`, 0);
  if (kind === 'part') { s.setP(`${pre}${r}_destination`, 0); s.setP(`${pre}${r}_via`, 0); }
}
// a new route from a source (by its name): the first free slot of its kind, or null
export function addFrom(s, kind, srcName_) {
  const k = free(s, kind);
  if (!k) return null;
  const i = srcLabels(s, kind).indexOf(srcName_);
  if (i > 0) setSource(s, k, i);
  return k;
}

// ---- what a modulation does, said plainly: the sources that swing either way (LFOs, bend, key, random, wander)
// move a setting around its value; the others (envelopes, macros, wheel, velocity...) move it one way from it ----
export const bipolar = (label) => /^(mlfo|vlfo|pitch_bend|note|random|wander)/.test(label ?? '');
// a route's amount in words and in the setting's own values: "up to 4.80 kHz", "swings 600 Hz – 2.40 kHz",
// saying when it runs into an end of the setting (the rest of its travel is lost)
export function say(s, x) {
  if (!x.amount) return 'nothing yet';
  const bi = bipolar(x.srcLabel), a = x.amount;
  if (x.kind === 'voice') {
    const u = inUnits(s, { ...x, amount: Math.abs(a) }).replace(/^\+/, '');
    return bi ? `swings ± ${u}` : `${a > 0 ? 'up' : 'down'} by ${u}`;
  }
  const d = s.paramById(x.dst - 1);
  if (!d || d.labels) return inUnits(s, x);
  const b = toNorm(d, s.values[d.id] ?? d.def), at = (n) => format(d, fromNorm(d, Math.min(1, Math.max(0, n))));
  if (bi) {
    const lo = b - Math.abs(a), hi = b + Math.abs(a);
    return `swings ${at(lo)} – ${at(hi)}${lo < -1e-6 || hi > 1 + 1e-6 ? ', cut at an end' : ''}`;
  }
  const e = b + a;
  return `${a > 0 ? 'up' : 'down'} to ${at(e)}${e > 1 + 1e-6 ? ', cut at its top' : e < -1e-6 ? ', cut at its bottom' : ''}`;
}
// every setting moved by a route or a macro: id -> {lo, hi, live} in its normalized range (0..1, the slider's), the
// travel the modulation can take it over from where it is set, and where it is now (live: null when unknown)
export function bands(s) {
  const out = {};
  const at = (d) => (out[d.id] ??= { base: toNorm(d, s.values[d.id] ?? d.def), lo: 0, hi: 0, live: 0 });
  for (const key of keys('part')) {
    const x = get(s, key), d = x.src && x.amount ? s.paramById(x.dst - 1) : null;
    if (!d || d.labels) continue;
    const b = at(d), a = x.amount, lo = bipolar(x.srcLabel) ? -Math.abs(a) : Math.min(0, a);
    b.lo += lo, b.hi += lo < 0 && !bipolar(x.srcLabel) ? 0 : Math.abs(a);
    b.live += a * (s.srcNow[x.src] ?? 0) * (x.via ? s.srcNow[x.via] ?? 0 : 1);
  }
  for (const m of s.macroMaps) {
    if (m.macro < 0 || !m.dst || m.dst.labels) continue;
    const b = at(m.dst), v = s.getP(`macro${m.macro + 1}`);
    b.lo += Math.min(m.from, m.to) - b.base, b.hi += Math.max(m.from, m.to) - b.base;
    b.live += m.from + v * (m.to - m.from) - b.base;
  }
  const clamp = (n) => Math.min(1, Math.max(0, n));
  for (const b of Object.values(out)) Object.assign(b, { lo: clamp(b.base + b.lo), hi: clamp(b.base + b.hi), live: clamp(b.base + b.live) });
  return out;
}
