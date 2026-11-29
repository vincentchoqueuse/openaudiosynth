<!-- EqView.svelte — the equalizer's frequency response, at the top of its panel: the gain (±18 dB) over a log axis
     20 Hz .. 20 kHz, computed as the DSP filters (eqcurve.js; checked against the measured DSP by
     web/test_eq_curve.mjs), each band's own curve faint in its color under the whole one, and a point per band at its
     frequency and gain: drag it (sideways the frequency, up and down the gain), the wheel over a bell sets its width
     (Q), a double-click puts its gain back to 0 dB. Redrawn only when a setting changes; dimmed while the EQ is off. -->
<script>
  import { session as s } from './session.svelte.js';
  import { eqDb, bandDb, eqBands } from './eqcurve.js';

  const W = 480, H = 150, PX = 30, PY = 10, DB = 18, F0 = 20, F1 = 20000;
  const sr = $derived(s.synth?.ctx?.sampleRate ?? 48000);
  const on = $derived(s.getP('eq') >= 0.5);
  const bands = $derived(eqBands(s.getP));
  const COLORS = ['#e09422', '#22a67a', '#7f6ff0', '#3b8fd9'];
  const NAMES = ['Low shelf', 'Bell 1', 'Bell 2', 'High shelf'];
  const KEYS = [['eq_low_freq', 'eq_low_gain', null], ['eq_mid1_freq', 'eq_mid1_gain', 'eq_mid1_q'],
    ['eq_mid2_freq', 'eq_mid2_gain', 'eq_mid2_q'], ['eq_high_freq', 'eq_high_gain', null]];

  const X = (f) => PX + ((W - 2 * PX) * Math.log(f / F0)) / Math.log(F1 / F0);
  const F = (x) => F0 * Math.pow(F1 / F0, (x - PX) / (W - 2 * PX));
  const Y = (db) => PY + ((DB - Math.max(-DB, Math.min(DB, db))) / (2 * DB)) * (H - 2 * PY);
  const curve = (fn) => {
    let d = '';
    for (let i = 0; i <= 240; i++) {
      const f = F0 * Math.pow(F1 / F0, i / 240);
      d += `${i ? 'L' : 'M'}${X(f).toFixed(1)},${Y(fn(f)).toFixed(1)}`;
    }
    return d;
  };
  const whole = $derived(curve((f) => eqDb(bands, f, sr)));
  const each = $derived(bands.map((b, k) => (Math.abs(b.gain) > 0.01 ? curve((f) => bandDb(k, b, f, sr)) : null)));

  let svg = $state(), drag = null;
  const P = (n) => s.byName[n];
  const set = (n, v) => { const d = P(n); if (d) s.setValue(d, Math.min(d.max, Math.max(d.min, v))); };
  function down(e, k) {
    e.preventDefault();
    e.currentTarget.setPointerCapture(e.pointerId);
    drag = k;
  }
  function move(e) {
    if (drag === null) return;
    const r = svg.getBoundingClientRect(), x = ((e.clientX - r.left) / r.width) * W, y = ((e.clientY - r.top) / r.height) * H;
    set(KEYS[drag][0], F(x));
    set(KEYS[drag][1], Math.round((DB - ((y - PY) / (H - 2 * PY)) * 2 * DB) * 10) / 10);
  }
  function wheel(e, k) {
    const q = KEYS[k][2];
    if (!q) return;
    e.preventDefault();
    set(q, s.getP(q) * Math.pow(1.1, e.deltaY < 0 ? 1 : -1));
  }
  const fmt = (f) => (f >= 1000 ? `${+(f / 1000).toFixed(f >= 10000 ? 0 : 1)}k` : `${Math.round(f)}`);
</script>

<svg bind:this={svg} class="eqv" class:off={!on} viewBox="0 0 {W} {H}" role="img" aria-label="Frequency response of the EQ"
     onpointermove={move} onpointerup={() => (drag = null)} onpointercancel={() => (drag = null)}>
  {#each [-12, -6, 0, 6, 12] as db}<line class:zero={db === 0} x1={PX} x2={W - PX} y1={Y(db)} y2={Y(db)} /><text class="ax" x={PX - 4} y={Y(db) + 3} text-anchor="end">{db > 0 ? '+' : ''}{db}</text>{/each}
  {#each [50, 100, 200, 500, 1000, 2000, 5000, 10000] as f}<line class="v" x1={X(f)} x2={X(f)} y1={PY} y2={H - PY} /><text class="ax" x={X(f)} y={H - 1} text-anchor="middle">{fmt(f)}</text>{/each}
  {#each each as d, k}{#if d}<path class="band" d={d} style="stroke:{COLORS[k]}" />{/if}{/each}
  <path class="whole" d={whole} />
  {#each bands as b, k}
    <circle class="pt" class:flat={Math.abs(b.gain) <= 0.01} cx={X(Math.min(F1, Math.max(F0, b.freq)))} cy={Y(b.gain)} r="6" style="--c:{COLORS[k]}"
            role="slider" tabindex="0" aria-label={NAMES[k]} aria-valuenow={b.gain} aria-valuetext="{fmt(b.freq)} Hz, {b.gain.toFixed(1)} dB"
            onpointerdown={(e) => down(e, k)} onwheel={(e) => wheel(e, k)} ondblclick={() => set(KEYS[k][1], 0)}>
      <title>{NAMES[k]}: {fmt(b.freq)} Hz, {b.gain > 0 ? '+' : ''}{b.gain.toFixed(1)} dB{KEYS[k][2] ? `, Q ${b.q.toFixed(2)} (wheel)` : ''} · drag it, double-click: 0 dB</title>
    </circle>
  {/each}
</svg>

<style>
  .eqv { display: block; width: 100%; height: auto; touch-action: none; user-select: none; }
  line { stroke: var(--line); stroke-width: 1; }
  line.zero { stroke: var(--muted); opacity: .5; }
  line.v { opacity: .6; }
  .ax { fill: var(--muted); font: 9px var(--mono); }
  .band { fill: none; stroke-width: 1; opacity: .45; }
  .whole { fill: none; stroke: var(--text); stroke-width: 1.8; }
  .pt { fill: var(--c); stroke: var(--surface); stroke-width: 2; cursor: grab; }
  .pt.flat { fill: var(--surface); stroke: var(--c); }
  .pt:focus-visible { outline: none; stroke: var(--text); }
  .off .whole, .off .band { opacity: .3; }
</style>
