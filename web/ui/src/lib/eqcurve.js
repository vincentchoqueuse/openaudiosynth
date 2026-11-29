// eqcurve.js — the frequency response of the rack's equalizer (dsp/fx/eq.c), computed as the DSP filters: each band a
// trapezoidal (TPT) state variable filter, whose response at f is its analog prototype's at the prewarped frequency
// tan(pi f / sr) / tan(pi fc / sr) (the bilinear transform is exact there), mixed into a bell or a shelf as eq.c
// mixes it (Simper's coefficients). Pure: shared by the EQ panel (EqView.svelte) and web/test_eq_curve.mjs.
export const SHELF_Q = Math.SQRT1_2;
const NYQ = 0.45; // eq.c clamps a band's frequency below 0.45 x the sample rate

// one band's complex response at w (normalized analog frequency, the SVF's): m0 + m1 BP + m2 LP, LP = 1/(s^2+ks+1),
// BP = s/(s^2+ks+1) (eq.c's v1 and v2 for a unit g)
function svfMix(w, k, m0, m1, m2) {
  // s = j w: den = (1 - w^2) + j k w
  const dr = 1 - w * w, di = k * w, dd = dr * dr + di * di;
  const lpR = dr / dd, lpI = -di / dd; // 1 / den
  const bpR = -w * lpI, bpI = w * lpR; // j w / den
  return [m0 + m1 * bpR + m2 * lpR, m1 * bpI + m2 * lpI];
}

// the gain in dB of band b (0 low shelf, 1 and 2 bells, 3 high shelf) at f Hz, its settings {freq, gain (dB), q}
export function bandDb(b, { freq, gain, q }, f, sr) {
  if (Math.abs(gain) <= 0.01) return 0; // skipped by the DSP
  const fc = Math.min(Math.max(freq, 10), NYQ * sr), A = Math.pow(10, gain / 40), sqA = Math.sqrt(A);
  let w = Math.tan((Math.PI * Math.min(f, 0.4999 * sr)) / sr) / Math.tan((Math.PI * fc) / sr), k, m;
  if (b === 0) { k = 1 / SHELF_Q; w *= sqA; m = [1, k * (A - 1), A * A - 1]; } // g / sqrt(A): the frequency x sqrt(A)
  else if (b === 3) { k = 1 / SHELF_Q; w /= sqA; m = [A * A, k * (1 - A) * A, 1 - A * A]; }
  else { k = 1 / (Math.min(Math.max(q, 0.1), 20) * A); m = [1, k * (A * A - 1), 0]; }
  const [re, im] = svfMix(w, k, ...m);
  return 10 * Math.log10(re * re + im * im);
}

// the whole equalizer's gain in dB at f: the sum of its bands' (they run in series)
export const eqDb = (bands, f, sr) => bands.reduce((sum, band, b) => sum + bandDb(b, band, f, sr), 0);

// the four bands as the session holds them (fx.eq.* settings by name)
export function eqBands(get) {
  return [
    { freq: get('eq_low_freq'), gain: get('eq_low_gain'), q: SHELF_Q },
    { freq: get('eq_mid1_freq'), gain: get('eq_mid1_gain'), q: get('eq_mid1_q') },
    { freq: get('eq_mid2_freq'), gain: get('eq_mid2_gain'), q: get('eq_mid2_q') },
    { freq: get('eq_high_freq'), gain: get('eq_high_gain'), q: SHELF_Q },
  ];
}
