// velcurve.js — the Dynamics note effect's curve (dsp/mod/notefx.c, notefx_velocity): a key's velocity (0..1) in,
// the one the engine gets out: the touch's curve v^(2^(-1.58 curve)), the compression toward the middle (64), the
// gain in velocity steps, then the floor and the ceiling. Pure: drawn by StageViz.svelte for the Dynamics stage.
export function velocityOut({ curve = 0, compress = 0, gain = 0, min = 1, max = 127 }, v) {
  if (curve !== 0 && v > 0) v = Math.pow(v, Math.pow(2, -1.5849625 * curve));
  const mid = 64 / 127;
  v = mid + (v - mid) * (1 - compress) + gain / 127;
  const lo = min / 127, hi = Math.max(max, min) / 127;
  return Math.min(hi, Math.max(lo, v));
}
