// drivecurve.js — the static curve of the rack's distortion (dsp/fx/dist.c, rack.c): output against input, as the DSP
// shapes it: the drive into the mode's curve (soft: tanh, tube: biased tanh, hard: cubic clip, fold: sine fold), the
// level compensation at a peak of 0.7, the dry / wet mix and the output level. The tone's low-pass and the
// oversampling's filters are left out (they act on time, not on the curve). Pure: shared by DriveView.svelte and
// web/test_drive_curve.mjs, which holds it to the DSP measured on a slow sine.
const TUBE_BIAS = 0.3;
// fastmath.h's tanh: a (3,2) Pade, flat past |x| = 3
export const fmTanh = (x) => (x > 3 ? 1 : x < -3 ? -1 : Math.max(-1, Math.min(1, (x * (27 + x * x)) / (27 + 9 * x * x))));
const B0 = fmTanh(TUBE_BIAS);
export const MODES = ['soft', 'tube', 'hard', 'fold'];

function shape(mode, u) {
  if (mode === 'soft') return fmTanh(u);
  if (mode === 'tube') return fmTanh(u + TUBE_BIAS) - B0;
  if (mode === 'hard') { const c = Math.max(-1.5, Math.min(1.5, u)); return c - (c * c * c) / 6.75; }
  if (mode === 'fold') return Math.sin((Math.PI / 2) * u);
  return u;
}

// {mode, amount (dB), mix (0..1), level (dB)} -> the output for an input x
export function driveOut({ mode, amount, mix, level }, x) {
  const g = Math.pow(10, Math.max(0, Math.min(36, amount)) / 20);
  let comp = 0.7;
  if (mode !== 'fold') {
    const ref = mode === 'hard' ? shape('hard', 0.7 * g) : fmTanh(0.7 * g);
    comp = 0.7 / Math.max(Math.abs(ref), 0.35);
  }
  const wet = comp * shape(mode, g * x), m = Math.max(0, Math.min(1, mix));
  const lev = 1 + m * (Math.pow(10, level / 20) - 1);
  return (x + m * (wet - x)) * lev;
}

// the distortion as the session holds it (fx.drive.* by name)
export const driveSettings = (get, labelOf) => ({ mode: labelOf('drive_mode') ?? 'soft', amount: get('drive_amount'), mix: get('drive_mix'),
  level: get('drive_level') ?? 0 });
