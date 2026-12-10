// wavExport.js — a sound rendered to a WAV file, off line: a second instance of synth.wasm (the same engine as the
// one that plays, apart from it: what is heard goes on) loads the sound's patch and its kit, plays a clip once, and
// renders until the sound has died away. Pure functions, shared by the page and web/test_wasm.mjs.

const QUANTUM = 128;
const SILENCE = 10 ** (-90 / 20); // the sound has died away once it stays under this for QUIET_S
const QUIET_S = 0.25;

const cstr = (w, s) => {
  const e = new TextEncoder().encode(s), p = w.w_alloc(e.length + 1);
  const b = new Uint8Array(w.memory.buffer, p, e.length + 1);
  b.set(e);
  b[e.length] = 0;
  return p;
};
const str = (w, p) => { const b = new Uint8Array(w.memory.buffer, p); let n = 0; while (b[n]) n++; return new TextDecoder().decode(b.slice(0, n)); };

// Renders `clip` ({notes: [{pitch, start, length, velocity}] in beats, bpm, length in beats, pedal: [{start, length}]})
// on the sound `patchText` (a patch file's text; `kit`: the bytes of its sample kit or null), at sampleRate. The clip
// plays `loops` times, then the render goes on until the output has stayed silent for a quarter of a second, at most
// maxTail seconds after the clip's end (then it fades out over 20 ms). `pause` (optional, async) is awaited every
// second of audio so that a page stays alive. Returns {left, right (Float32Array), seconds, peak, cut (the tail was
// still sounding at maxTail)}; throws with the engine's message when the patch or the clip is refused.
export async function renderOffline(module, { patchText, kit = null, clip, sampleRate = 48000, loops = 1, maxTail = 30, pause = null }) {
  const stub = new Proxy({}, { get: () => () => 52 });
  const { exports: w } = new WebAssembly.Instance(module, { wasi_snapshot_preview1: stub, env: stub });
  w._initialize?.();
  w.w_init(sampleRate);
  const p = cstr(w, patchText), rc = w.w_patch(p);
  w.w_free(p);
  if (rc) throw new Error(str(w, w.w_error()));
  if (kit?.byteLength) {
    const bytes = new Uint8Array(kit), k = w.w_alloc(bytes.length);
    new Uint8Array(w.memory.buffer, k, bytes.length).set(bytes);
    if (w.w_kit(k, bytes.length) <= 0) throw new Error('the sample kit was refused');
  }
  const all = [];
  for (let r = 0; r < loops; r++) {
    for (const n of clip.notes) all.push([n.pitch, n.start + r * clip.length, n.length, n.velocity]);
    for (const q of clip.pedal ?? []) all.push([128, q.start + r * clip.length, q.length, 127]);
  }
  all.sort((a, b) => a[1] - b[1]);
  const data = new Float32Array(all.flat()), d = w.w_alloc(Math.max(4, data.byteLength));
  new Float32Array(w.memory.buffer, d, data.length).set(data);
  const len = w.w_notes(d, all.length, clip.bpm, clip.length * loops, 0);
  w.w_free(d);
  if (len < 0) throw new Error(str(w, w.w_error()));
  if (len === 0) throw new Error('nothing to render: the clip is empty');

  const body = Math.ceil(len * sampleRate), most = body + Math.ceil(maxTail * sampleRate);
  const left = new Float32Array(most), right = new Float32Array(most);
  let pos = 0, quiet = 0, peak = 0, last = 0;
  while (pos < most && !(pos >= body && quiet >= QUIET_S * sampleRate)) {
    const n = Math.min(QUANTUM, most - pos);
    w.w_render(n);
    const L = new Float32Array(w.memory.buffer, w.w_buf_l(), n), R = new Float32Array(w.memory.buffer, w.w_buf_r(), n);
    left.set(L, pos);
    right.set(R, pos);
    let top = 0;
    for (let i = 0; i < n; i++) top = Math.max(top, Math.abs(L[i]), Math.abs(R[i]));
    peak = Math.max(peak, top);
    quiet = top < SILENCE ? quiet + n : 0;
    pos += n;
    if (pause && pos - last >= sampleRate) { last = pos; await pause(pos / sampleRate); }
  }
  const cut = pos >= most && quiet < QUIET_S * sampleRate;
  const end = cut ? pos : Math.max(body, pos - quiet + Math.round(0.02 * sampleRate)); // the silence waited for is not kept
  if (cut) {
    const f = Math.round(0.02 * sampleRate);
    for (let i = 0; i < f; i++) { const g = i / f; left[end - 1 - i] *= g; right[end - 1 - i] *= g; }
  }
  return { left: left.subarray(0, end), right: right.subarray(0, end), seconds: end / sampleRate, peak, cut };
}

// A stereo WAV file (PCM, 16 or 24 bits; 32: IEEE float) from two channels in -1..1; values beyond are clipped in PCM.
export function encodeWav(left, right, sampleRate, bits = 24) {
  const n = left.length, bytes = bits / 8, size = n * 2 * bytes;
  const buf = new ArrayBuffer(44 + size), v = new DataView(buf);
  const tag = (o, s) => { for (let i = 0; i < 4; i++) v.setUint8(o + i, s.charCodeAt(i)); };
  tag(0, 'RIFF'); v.setUint32(4, 36 + size, true); tag(8, 'WAVE'); tag(12, 'fmt ');
  v.setUint32(16, 16, true); v.setUint16(20, bits === 32 ? 3 : 1, true); v.setUint16(22, 2, true);
  v.setUint32(24, sampleRate, true); v.setUint32(28, sampleRate * 2 * bytes, true);
  v.setUint16(32, 2 * bytes, true); v.setUint16(34, bits, true); tag(36, 'data'); v.setUint32(40, size, true);
  const full = bits === 16 ? 32767 : 8388607;
  let o = 44;
  for (let i = 0; i < n; i++) {
    for (const x of [left[i], right[i]]) {
      if (bits === 32) v.setFloat32(o, x, true);
      else {
        const q = Math.round(Math.min(1, Math.max(-1, x)) * full);
        if (bits === 16) v.setInt16(o, q, true);
        else { v.setUint8(o, q & 255); v.setUint8(o + 1, (q >> 8) & 255); v.setUint8(o + 2, (q >> 16) & 255); }
      }
      o += bytes;
    }
  }
  return buf;
}
