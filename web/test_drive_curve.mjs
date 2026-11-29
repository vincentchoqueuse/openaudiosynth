// test_drive_curve.mjs — the Drive panel draws what the DSP does: the curve drivecurve.js computes, against the
// distortion measured on a slow sine (tests/tools/drive_measure.c: four modes, three drives, all wet and half), within
// 0.03 of full scale.  node web/test_drive_curve.mjs path/to/drive_measure
import { execFileSync } from 'node:child_process';
import { driveOut } from './ui/src/lib/drivecurve.js';

const points = JSON.parse(execFileSync(process.argv[2], { encoding: 'utf8' }));
let worst = { e: 0 };
for (const p of points) {
  const js = driveOut({ mode: p.mode, amount: p.amount, mix: p.mix, level: 0 }, p.x), e = Math.abs(js - p.y);
  if (e > worst.e) worst = { e, ...p, js };
}
console.log(`drive curve: ${points.length} points, worst ${worst.e.toFixed(4)}` + (worst.mode ? ` (${worst.mode} ${worst.amount} dB mix ${worst.mix}, x ${worst.x.toFixed(3)}: drawn ${worst.js.toFixed(4)}, measured ${worst.y.toFixed(4)})` : ''));
if (points.length < 300 || worst.e > 0.03) { console.error('FAIL: the drawn drive curve does not match the DSP'); process.exit(1); }
