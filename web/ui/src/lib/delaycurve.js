// delaycurve.js — the echoes of the rack's tape delay (dsp/fx/delay.c) as it is set: echo k comes k times the time
// later on the left, k times the time x the stereo ratio on the right (ping-pong: the mono sum on the left first, then
// right, left...), at the mix times (the feedback x the loop's filters at 1 kHz) to the power k - 1, each one darker:
// it went k - 1 times through the loop's low-pass (the tone), measured as the level left at 4 kHz. The wow and the
// loop's saturation (a loud sound's repeats come a little softer) are left out. Pure: shared by DelayView.svelte and web/test_delay_echoes.mjs.
const REF = 4000; // Hz: how bright an echo still is, read here
const LEVEL = 1000; // Hz: an echo's level, read here
const HP = 80; // Hz: the loop's high-pass (delay.c HP_HZ)

// the loop's one-pole low-pass (lp += (x - lp) a, a = 1 - exp(-2 pi fc / sr)): its gain at f
function lpGain(fc, f, sr) {
  const a = 1 - Math.exp((-2 * Math.PI * Math.min(Math.max(fc, 200), 0.45 * sr)) / sr), w = (2 * Math.PI * f) / sr;
  return a / Math.hypot(1 - (1 - a) * Math.cos(w), (1 - a) * Math.sin(w));
}

// the loop's one-pole high-pass (x minus the low-pass at HP): its gain at f
function hpGain(f, sr) {
  const a = 1 - Math.exp((-2 * Math.PI * HP) / sr), w = (2 * Math.PI * f) / sr;
  const re = 1 - (1 - a) * Math.cos(w), im = (1 - a) * Math.sin(w), d = re * re + im * im; // 1 - a / (1 - (1-a) e^-jw)
  const lr = (a * re) / d, li = (-a * im) / d;
  return Math.hypot(1 - lr, -li);
}

// {time (s), ratio, feedback, tone (Hz), mix, pingpong} -> [{side 0 | 1, t (s), db (re the dry), bright (0..1)}],
// down to `floor` dB or `max` echoes per side
export function echoes({ time, ratio, feedback, tone, mix, pingpong }, sr = 48000, floor = -48, max = 32) {
  const out = [], lp = lpGain(tone, REF, sr), fb = Math.min(Math.max(feedback, 0), 0.98) * lpGain(tone, LEVEL, sr) * hpGain(LEVEL, sr);
  const r = pingpong ? 1 : Math.min(Math.max(ratio, 0.25), 2);
  for (let k = 1; k <= max; k++) {
    const db = 20 * Math.log10(Math.max(mix, 1e-6) * Math.pow(Math.max(fb, 1e-9), k - 1));
    if (db < floor) break;
    const bright = Math.pow(lp, k - 1);
    if (pingpong) out.push({ side: (k - 1) % 2, t: k * time, db, bright });
    else out.push({ side: 0, t: k * time, db, bright }, { side: 1, t: k * time * r, db, bright });
  }
  return out;
}
