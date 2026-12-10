// routes.js — the modulation routes of a sound, read and written by key: 'p1'..'p8' the whole sound's (source,
// destination: any live setting of the instrument, the master or the effects, a range from..to, via) and 'v1'..'v4'
// each note's (source, one of the note's destinations, a range). A route is a range: its source is read 0..1 (the
// LFOs, the bend, the key, random, wander and slip folded from -1..1) and takes its setting from `from` (source at 0) to
// `to` (source at 1), in the setting's normalized range for the whole sound's, in fractions of the destination's full
// scale for each note's (dsp/mod/partmod.h). Shared by the Modulation page's tables, the side panel and the setting
// rows (their lanes: lanes()).
import { human } from './naming.js';
import { toNorm, fromNorm, format } from './synth.js';

const LABEL = { mlfo1: 'Global LFO 1', mlfo2: 'Global LFO 2', mseg1: 'Global env 1', mseg2: 'Global env 2', vmseg: 'Note env', vlfo: 'Note LFO',
  mod_wheel: 'Mod wheel', pitch_bend: 'Pitch bend', wander: 'Wander', seq1: 'Step seq 1', seq2: 'Step seq 2', slip: 'Slip' };
export const srcName = (l) => (!l || l === 'none' ? '—' : LABEL[l] ?? l.replace(/^macro(\d)$/, 'Macro $1').replace(/^./, (c) => c.toUpperCase()));
// the same, short enough for the chip at the end of a setting's row
const SHORT = { mlfo1: 'LFO 1', mlfo2: 'LFO 2', mseg1: 'Env 1', mseg2: 'Env 2', vmseg: 'N env', vlfo: 'N LFO', mod_wheel: 'Wheel',
  pitch_bend: 'Bend', aftertouch: 'Touch', velocity: 'Vel', note: 'Key', random: 'Rand', wander: 'Wand', pressure: 'Press', slide: 'Slide',
  seq1: 'Seq 1', seq2: 'Seq 2', slip: 'Slip' };
export const srcShort = (l) => SHORT[l] ?? l?.replace(/^macro(\d)$/, 'M $1') ?? '';

// the color of each kind of modulator, the same wherever it shows: envelopes, LFOs, step sequencers, macros,
// controllers, chance
const COLOR = { env: '#22a67a', lfo: '#7f6ff0', seq: '#1fa6b8', macro: '#e09422', ctl: '#3b8fd9', rnd: '#d6588c' };
export const srcKind = (l) => (/^(mseg|vmseg)/.test(l) ? 'env' : /^(mlfo|vlfo)/.test(l) ? 'lfo' : /^seq/.test(l) ? 'seq' : /^macro/.test(l) ? 'macro'
  : /^(random|wander|slip)$/.test(l) ? 'rnd' : 'ctl');
export const srcColor = (l) => COLOR[srcKind(l)];

export const parse = (key) => ({ kind: key[0] === 'p' ? 'part' : 'voice', r: +key.slice(1), pre: key[0] === 'p' ? 'route' : 'vroute' });
export const keys = (kind) => Array.from({ length: kind === 'part' ? 8 : 4 }, (_, i) => (kind === 'part' ? 'p' : 'v') + (i + 1));
export const srcLabels = (s, kind) => s.byName[(kind === 'part' ? 'route' : 'vroute') + '1_source']?.labels ?? [];

export function get(s, key) {
  const { kind, r, pre } = parse(key);
  const src = Math.round(s.getP(`${pre}${r}_source`)), dst = Math.round(s.getP(`${pre}${r}_destination`));
  const from = s.getP(`${pre}${r}_from`), to = s.getP(`${pre}${r}_to`);
  return { key, kind, r, pre, src, srcLabel: srcLabels(s, kind)[src], dst, from, to,
           via: kind === 'part' ? Math.round(s.getP(`${pre}${r}_via`)) : 0 };
}
// does it move anything? a source, a destination and a range
export const active = (x) => !!x.src && (x.kind === 'voice' || x.dst > 0) && x.from !== x.to;
// the destination's name
export function dstName(s, x) {
  if (x.kind === 'voice') return human(s.byName.vroute1_destination?.labels?.[x.dst] ?? '');
  const d = s.paramById(x.dst - 1);
  return d ? human(d.name) : '—';
}
export const dstParam = (s, x) => (x.kind === 'part' && x.dst > 0 ? s.paramById(x.dst - 1) : null);

// each note's destinations: their full scale and unit
const VSCALE = [[12, 'st'], [24, 'dB'], [100, '%'], [4, 'oct'], [100, '%']];
const fix = (v) => +v.toPrecision(3);
// a range end in its setting's own values: past an end of the setting, the end itself (where it is cut)
export function atNorm(d, n) { return format(d, fromNorm(d, Math.min(1, Math.max(0, n)))); }
// the range in the destination's units: "400 Hz → 2.40 kHz", "-0.12 → +0.12 st"
export function inUnits(s, x) {
  if (x.kind === 'voice') {
    const [k, u] = VSCALE[x.dst] ?? [100, '%'], sg = (v) => (v > 0 ? '+' : '');
    return `${sg(x.from)}${fix(x.from * k)} → ${sg(x.to)}${fix(x.to * k)} ${u}`;
  }
  const d = dstParam(s, x);
  return d ? `${atNorm(d, x.from)} → ${atNorm(d, x.to)}` : '';
}
export const inUse = (s, key) => get(s, key).src > 0;
export const free = (s, kind) => keys(kind).find((k) => !inUse(s, k));

// a new range for a route to d from a source: around where the setting is for one that swings either way, from
// there up (down near its top) for the others, a quarter of its travel
export function startRange(s, d, srcLabel) {
  const v = toNorm(d, s.values[d.id] ?? d.def), span = 0.25;
  if (/^(mlfo|vlfo|pitch_bend|note|random|wander|slip)/.test(srcLabel ?? '')) {
    const lo = Math.min(1 - span, Math.max(0, v - span / 2));
    return [lo, lo + span];
  }
  return v + span <= 1 ? [v, v + span] : [v, v - span];
}
export function setRange(s, x, from, to) {
  s.setP(`${x.pre}${x.r}_from`, from);
  s.setP(`${x.pre}${x.r}_to`, to);
}
export function setSource(s, key, v) {
  const { kind, r, pre } = parse(key);
  if (!v) return clear(s, key);
  s.setP(`${pre}${r}_source`, v);
  const x = get(s, key);
  if (kind === 'voice') { if (x.from === x.to) setRange(s, x, 0, 0.1); return; }
  const dests = s.macroTargets.engine;
  if (!x.dst && dests.length) setDestination(s, key, dests[0].id + 1);
}
// a new destination: the range starts again from where that setting is
export function setDestination(s, key, v) {
  const x = get(s, key);
  s.setP(`${x.pre}${x.r}_destination`, v);
  if (x.kind === 'voice') return;
  const d = s.paramById(v - 1);
  if (d) setRange(s, x, ...startRange(s, d, x.srcLabel));
}
export function clear(s, key) {
  const { kind, r, pre } = parse(key);
  s.setP(`${pre}${r}_from`, 0);
  s.setP(`${pre}${r}_to`, 0);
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
// a new route from a source (its name) to setting d, with its first range; null when every route is in use
export function addTo(s, d, srcName_) {
  const k = free(s, 'part'), i = srcLabels(s, 'part').indexOf(srcName_);
  if (!k || i <= 0) return null;
  const x = get(s, k);
  s.setP(`${x.pre}${x.r}_source`, i);
  s.setP(`${x.pre}${x.r}_destination`, d.id + 1);
  setRange(s, get(s, k), ...startRange(s, d, srcName_));
  return k;
}

// a route in words, in the setting's own values: "from 400 Hz to 2.40 kHz", saying when its range passes an end of
// the setting (the part beyond is lost)
export function say(s, x) {
  if (x.from === x.to) return 'nothing yet';
  if (x.kind === 'voice') return `from ${inUnits(s, x).replace(' → ', ' to ')}`;
  const d = dstParam(s, x);
  if (!d) return '';
  const cut = Math.min(x.from, x.to) < -1e-6 || Math.max(x.from, x.to) > 1 + 1e-6;
  return `from ${atNorm(d, x.from)} to ${atNorm(d, x.to)}${cut ? ', cut at an end' : ''}`;
}

// what moves each setting, for its row: id -> {base, live, lanes}; base its value (normalized), live where the
// modulation has it now (null while no source is read), lanes one per route or macro target on it {type 'route' |
// 'macro', key (the route's) or slot (the target's), src (the source's name), color, from, to (normalized)}
export function lanes(s) {
  const out = {};
  const at = (d) => (out[d.id] ??= { base: toNorm(d, s.values[d.id] ?? d.def), live: null, move: 0, maps: null, lanes: [] });
  const now = s.srcNow?.length ? s.srcNow : null;
  const bi = (l) => /^(mlfo|pitch_bend|note|random|wander|slip)/.test(l ?? '');
  for (const key of keys('part')) {
    const x = get(s, key), d = active(x) ? dstParam(s, x) : null;
    if (!d || d.labels) continue;
    const b = at(d);
    b.lanes.push({ type: 'route', key, src: x.srcLabel, color: srcColor(x.srcLabel), from: x.from, to: x.to });
    if (now) {
      const v = now[x.src] ?? 0, u = bi(x.srcLabel) ? 0.5 + 0.5 * v : v;
      b.move += (x.from - b.base + (x.to - x.from) * u) * (x.via ? now[x.via] ?? 0 : 1);
    }
  }
  for (const m of s.macroMaps) {
    if (m.macro < 0 || !m.dst || m.dst.labels) continue;
    const b = at(m.dst), name = `macro${m.macro + 1}`, v = s.getP(name);
    b.lanes.push({ type: 'macro', slot: m.slot, src: name, color: srcColor(name), from: m.from, to: m.to });
    b.maps = (b.maps ?? m.from) + (m.to - m.from) * v; // the first target's from starts the sum (dsp/mod/partmod.c)
  }
  for (const b of Object.values(out)) {
    const routed = b.lanes.some((l) => l.type === 'route');
    if (routed && !now) continue; // nothing read: no dot
    b.live = Math.min(1, Math.max(0, (b.maps ?? b.base) + b.move));
  }
  return out;
}
