// test_delay_echoes.mjs — the Delay panel draws what the DSP does: the echoes delaycurve.js computes (their times
// and levels), against the delay measured on a burst (tests/tools/delay_measure.c: four settings, one in ping-pong),
// within 0.5 ms and 0.5 dB; where it draws no echo, the DSP has none (below -40 dB).
// node web/test_delay_echoes.mjs path/to/delay_measure
import { execFileSync } from 'node:child_process';
import { echoes } from './ui/src/lib/delaycurve.js';

const sets = [[0.25, 1, 0.5, 0], [0.3, 1.5, 0.6, 0], [0.2, 1, 0.7, 1], [0.5, 0.75, 0.3, 0]]
  .map(([time, ratio, feedback, pp]) => ({ time, ratio, feedback, tone: 16000, mix: 1, pingpong: !!pp }));
const points = JSON.parse(execFileSync(process.argv[2], { encoding: 'utf8' }));
let worstT = 0, worstD = 0, bad = [];
for (const p of points) {
  const e = echoes(sets[p.set], 48000, -80).find((x) => x.side === p.side && Math.abs(x.t - p.t) < 0.01);
  if (!e) { if (p.db > -40) bad.push(`set ${p.set} side ${p.side} at ${p.t.toFixed(3)} s: ${p.db.toFixed(1)} dB not drawn`); continue; }
  worstT = Math.max(worstT, Math.abs(e.t - p.t)), worstD = Math.max(worstD, Math.abs(e.db - p.db));
}
console.log(`delay echoes: ${points.length} windows, worst ${(worstT * 1000).toFixed(2)} ms, ${worstD.toFixed(2)} dB`);
if (bad.length || worstT > 0.0005 || worstD > 0.5) { console.error('FAIL: the drawn echoes do not match the DSP\n' + bad.join('\n')); process.exit(1); }
