// midifile.js — the clip as a Standard MIDI File and back, pure functions shared by the page and
// web/test_seq_export.mjs. Written: format 0, 480 ticks a quarter note, the tempo, a 4/4 signature, the clip's name
// and its notes on channel 1. Read: format 0 or 1, every track and channel merged into one clip, the first tempo
// (120 bpm without one; later tempo changes are kept by moving the notes, so a played rubato survives), the sustain
// pedal (CC 64, down at 64 and above) as presses {start, length}, running status, a note-on of velocity 0 as a note-off, a note-off ending the oldest note of
// its pitch; its length is the end of its tracks (or of its last note) rounded up to a bar. Reference: the MIDI 1.0 Detailed Specification,
// Standard MIDI Files 1.0 (MIDI Manufacturers Association), public.
const PPQ = 480;

const vlq = (n) => { // variable-length quantity, 7 bits a byte, most significant first
  const out = [n & 0x7f];
  while ((n >>= 7) > 0) out.unshift((n & 0x7f) | 0x80);
  return out;
};
const u32 = (n) => [(n >>> 24) & 255, (n >>> 16) & 255, (n >>> 8) & 255, n & 255];
const u16 = (n) => [(n >>> 8) & 255, n & 255];

// clip {name?, bpm, notes: [{pitch, start, length (beats), velocity}], pedal?: [{start, length}]} -> Uint8Array
export function toMidi(clip) {
  const ev = [];
  for (const n of clip.notes) {
    const on = Math.round(n.start * PPQ), off = Math.max(on + 1, Math.round((n.start + n.length) * PPQ));
    const p = Math.max(0, Math.min(127, Math.round(n.pitch))), v = Math.max(1, Math.min(127, Math.round(n.velocity ?? 100)));
    ev.push([on, 1, [0x90, p, v]], [off, 0, [0x80, p, 0]]); // at one tick, an end before a start
  }
  for (const q of clip.pedal ?? []) { // the sustain pedal: CC 64 down, then up
    const on = Math.round(q.start * PPQ), off = Math.max(on + 1, Math.round((q.start + q.length) * PPQ));
    ev.push([on, 1, [0xb0, 64, 127]], [off, 0, [0xb0, 64, 0]]);
  }
  ev.sort((a, b) => a[0] - b[0] || a[1] - b[1]);
  const us = Math.round(60e6 / Math.max(20, Math.min(300, clip.bpm || 120)));
  const name = [...new TextEncoder().encode(clip.name || 'clip')].slice(0, 120);
  const track = [0, 0xff, 0x03, ...vlq(name.length), ...name,
    0, 0xff, 0x51, 3, (us >> 16) & 255, (us >> 8) & 255, us & 255,
    0, 0xff, 0x58, 4, 4, 2, 24, 8];
  let t = 0;
  for (const [at, , msg] of ev) { track.push(...vlq(at - t), ...msg); t = at; }
  const end = Math.max(t, Math.round((clip.length ?? 0) * PPQ));
  track.push(...vlq(end - t), 0xff, 0x2f, 0);
  return new Uint8Array([0x4d, 0x54, 0x68, 0x64, ...u32(6), ...u16(0), ...u16(1), ...u16(PPQ),
    0x4d, 0x54, 0x72, 0x6b, ...u32(track.length), ...track]);
}

// Uint8Array (an ArrayBuffer too) -> {bpm, length, notes}; throws an Error that says what is wrong
export function fromMidi(data) {
  const b = data instanceof Uint8Array ? data : new Uint8Array(data);
  let i = 0;
  const need = (k) => { if (i + k > b.length) throw new Error('the file ends too early'); };
  const r32 = () => { need(4); const v = (b[i] << 24 >>> 0) + (b[i + 1] << 16) + (b[i + 2] << 8) + b[i + 3]; i += 4; return v; };
  const r16 = () => { need(2); const v = (b[i] << 8) | b[i + 1]; i += 2; return v; };
  const tag = () => { need(4); const s = String.fromCharCode(b[i], b[i + 1], b[i + 2], b[i + 3]); i += 4; return s; };
  if (tag() !== 'MThd') throw new Error('not a MIDI file (no MThd header)');
  const hlen = r32(), format = r16(), ntracks = r16(), div = r16();
  i += hlen - 6;
  if (format > 1) throw new Error(`MIDI format ${format} (one pattern per track) is not read: only formats 0 and 1`);
  if (div & 0x8000) throw new Error('timecode (SMPTE) timing is not read: only ticks per quarter note');
  const ppq = div;
  const tempos = [], raw = []; // [tick, microseconds a quarter]; [tick, status, d1, d2] of the channel messages
  let last = 0; // the latest end of a track (its end-of-track event), in ticks
  for (let k = 0; k < ntracks && i < b.length; k++) {
    if (tag() !== 'MTrk') throw new Error(`track ${k + 1}: no MTrk header`);
    const len = r32(), stop = i + len;
    if (stop > b.length) throw new Error(`track ${k + 1} is cut short`);
    let tick = 0, status = 0;
    const rv = () => { let v = 0, c; do { need(1); c = b[i++]; v = (v << 7) | (c & 0x7f); } while (c & 0x80); return v; };
    while (i < stop) {
      tick += rv();
      need(1);
      let st = b[i];
      if (st & 0x80) i++; else st = status; // running status: the last one again
      if (st === 0xff) { // meta: the tempo changes are read, the others skipped
        need(1);
        const type = b[i++], n = rv();
        need(n);
        if (type === 0x51 && n === 3) tempos.push([tick, (b[i] << 16) | (b[i + 1] << 8) | b[i + 2]]);
        i += n;
        continue;
      }
      if (st === 0xf0 || st === 0xf7) { i += rv(); continue; } // sysex
      if (!(st & 0x80)) throw new Error(`track ${k + 1}: a data byte where a status was expected`);
      status = st;
      const hi = st & 0xf0, d = hi === 0xc0 || hi === 0xd0 ? 1 : 2;
      need(d);
      raw.push([tick, hi, b[i], d > 1 ? b[i + 1] : 0]);
      i += d;
    }
    last = Math.max(last, tick);
    i = stop;
  }
  // the tempo changes (a played piece's rubato) kept: every tick to seconds, then to beats at the first tempo
  tempos.sort((x, y) => x[0] - y[0]);
  const us0 = tempos.length ? tempos[0][1] : 500000, bpm = 60e6 / us0;
  const beatOf = (tick) => {
    let t = 0, sec = 0, us = us0;
    for (const [at, u] of tempos) {
      if (at >= tick) break;
      sec += (at - t) * us / 1e6 / ppq; t = at; us = u;
    }
    return (sec + (tick - t) * us / 1e6 / ppq) * 1e6 / us0;
  };
  raw.sort((x, y) => x[0] - y[0]);
  const open = new Map(), notes = [], pedal = []; // pitch -> [{start, velocity}] waiting for their end
  let down = null; // where the sustain pedal went down
  for (const [tick, hi, p, v] of raw) {
    const beat = beatOf(tick);
    if (hi === 0x90 && v > 0) {
      if (!open.has(p)) open.set(p, []);
      open.get(p).push({ start: beat, velocity: v });
    } else if (hi === 0x80 || hi === 0x90) {
      const o = open.get(p)?.shift();
      if (o) notes.push({ pitch: p, start: o.start, length: Math.max(beat - o.start, 1 / 64), velocity: o.velocity });
    } else if (hi === 0xb0 && p === 64) { // the sustain pedal: down at 64 and above
      if (v >= 64 && down === null) down = beat;
      else if (v < 64 && down !== null) { pedal.push({ start: down, length: Math.max(beat - down, 1 / 64) }); down = null; }
    }
  }
  last = beatOf(last) * ppq;
  if (down !== null) pedal.push({ start: down, length: Math.max(last / ppq - down, 1 / 64) });
  const r = (x) => Math.round(x * 1e6) / 1e6; // tick fractions kept exact enough, no float dust
  const out = notes.map((n) => ({ pitch: n.pitch, start: r(n.start), length: r(n.length), velocity: n.velocity }))
    .sort((a, b2) => a.start - b2.start || a.pitch - b2.pitch);
  const end = Math.max(last / ppq, out.reduce((m, n) => Math.max(m, n.start + n.length), 0)); // the tracks' end keeps a silent bar
  return { bpm: Math.round(bpm * 100) / 100, length: Math.max(4, Math.ceil(end / 4 - 1e-9) * 4), notes: out,
    pedal: pedal.map((q) => ({ start: r(q.start), length: r(q.length) })) };
}
