// test_eq_curve.mjs — the EQ panel draws what the DSP does: the response eqcurve.js computes, against the rack's
// equalizer measured with sines (tests/tools/eq_measure.c: five settings, 48 and 44.1 kHz, 25 Hz .. 20 kHz), within
// 0.1 dB everywhere.  node web/test_eq_curve.mjs path/to/eq_measure
import { execFileSync } from 'node:child_process';
import { eqDb } from './ui/src/lib/eqcurve.js';

const sets = [ // as in eq_measure.c: [freq, gain dB, q] per band (low shelf, bell, bell, high shelf)
  [[100, 6, 0.7], [1000, 12, 1], [2500, 0, 1], [8000, 0, 1]],
  [[200, -9, 0.7], [400, 6, 0.5], [3000, -12, 8], [6000, 9, 1]],
  [[60, 12, 0.7], [150, -18, 3], [12000, 18, 2], [16000, -6, 1]],
  [[900, 18, 0.7], [30, 10, 0.3], [15000, -10, 12], [1200, 4, 1]],
  [[20, -18, 0.7], [5000, 0.005, 1], [800, 3, 0.7], [20000, -18, 1]],
].map((s) => s.map(([freq, gain, q]) => ({ freq, gain, q })));

const points = JSON.parse(execFileSync(process.argv[2], { encoding: 'utf8' }));
let worst = { e: 0 };
for (const p of points) {
  const js = eqDb(sets[p.set], p.f, p.sr), e = Math.abs(js - p.db);
  if (e > worst.e) worst = { e, ...p, js };
}
console.log(`eq curve: ${points.length} points, worst ${worst.e.toFixed(3)} dB` + (worst.f ? ` (set ${worst.set}, ${worst.sr} Hz, ${worst.f.toFixed(0)} Hz: drawn ${worst.js.toFixed(2)}, measured ${worst.db.toFixed(2)})` : ''));
if (points.length < 250 || worst.e > 0.1) { console.error('FAIL: the drawn EQ response does not match the DSP'); process.exit(1); }
