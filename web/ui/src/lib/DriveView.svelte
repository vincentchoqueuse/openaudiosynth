<!-- DriveView.svelte — the distortion's curve, at the top of its panel: the output against the input (-1 .. 1 both
     ways), as the DSP shapes it (drivecurve.js; held to the measured DSP by web/test_drive_curve.mjs), over the
     straight line of an untouched signal. The flatter its ends, the more the peaks are rounded or cut; a fold bends
     back. Redrawn only when a setting changes; dimmed while the distortion is off (its mix at 0). -->
<script>
  import { session as s } from './session.svelte.js';
  import { driveOut, driveSettings } from './drivecurve.js';

  const W = 480, H = 180, P = 14; // the full width of the panel: input across, output up
  const labelOf = (n) => { const d = s.byName[n]; return d?.labels ? d.labels[Math.round(s.getP(n) - d.min)] : null; };
  const set = $derived(driveSettings(s.getP, labelOf));
  const on = $derived(set.mix > 0);
  const X = (x) => P + ((x + 1) / 2) * (W - 2 * P), Y = (y) => P + ((1 - Math.max(-1.2, Math.min(1.2, y))) / 2) * (H - 2 * P);
  const curve = $derived.by(() => {
    const shown = { ...set, mix: on ? set.mix : 1 }; // off: the curve it would have, dimmed
    let d = '';
    for (let i = 0; i <= 200; i++) {
      const x = -1 + (2 * i) / 200;
      d += `${i ? 'L' : 'M'}${X(x).toFixed(1)},${Y(driveOut(shown, x)).toFixed(1)}`;
    }
    return d;
  });
</script>

<div class="dv">
  <svg viewBox="0 0 {W} {H}" role="img" aria-label="Curve of the distortion: output against input" class:off={!on}>
    <rect x={P} y={P} width={W - 2 * P} height={H - 2 * P} class="frame" />
    <line x1={X(0)} x2={X(0)} y1={P} y2={H - P} /><line x1={P} x2={W - P} y1={Y(0)} y2={Y(0)} />
    <line class="unity" x1={X(-1)} y1={Y(-1)} x2={X(1)} y2={Y(1)} />
    <path class="curve" d={curve} />
    <text x={W - P} y={H - 2} text-anchor="end">in</text><text x={2} y={P + 8}>out</text>
  </svg>
  <p class="muted">{set.mode} · {set.amount.toFixed(1)} dB · {Math.round(set.mix * 100)} % wet{set.level ? ` · ${set.level > 0 ? '+' : ''}${set.level.toFixed(1)} dB` : ''}{on ? '' : ' · off'}</p>
</div>

<style>
  .dv { display: grid; gap: 4px; }
  svg { width: 100%; height: auto; display: block; }
  .frame { fill: none; stroke: var(--line); }
  line { stroke: var(--line); stroke-width: 1; }
  .unity { stroke: var(--muted); stroke-dasharray: 3 3; opacity: .6; }
  .curve { fill: none; stroke: var(--accent); stroke-width: 2; }
  .off .curve { opacity: .35; }
  text { fill: var(--muted); font: 9px var(--mono); }
  p { margin: 0; font-size: 11.5px; }
  .curve, line, .frame { vector-effect: non-scaling-stroke; }
</style>
