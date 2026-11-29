<!-- DelayView.svelte — the delay's echoes, at the top of its panel: the dry hit at 0, then each echo where it comes,
     on the left line above and the right one below (ping-pong: they alternate), as high as it is loud (down to
     -48 dB) and as bright as its repeats left it (the tone darkens each pass), computed as the DSP repeats
     (delaycurve.js; held to the measured DSP by web/test_delay_echoes.mjs). Its time follows the tempo when synced.
     Redrawn only when a setting changes; dimmed while the delay is off (its mix at 0). -->
<script>
  import { session as s } from './session.svelte.js';
  import { echoes } from './delaycurve.js';

  const W = 480, H = 112, P = 18, LANE = (H - 2 * P - 8) / 2, FLOOR = -48;
  const beats = { '1/32': 0.125, '1/16t': 1 / 6, '1/16': 0.25, '1/16d': 0.375, '1/8t': 1 / 3, '1/8': 0.5, '1/8d': 0.75, '1/4t': 2 / 3,
    '1/4': 1, '1/4d': 1.5, '1/2': 2, '1/2d': 3, '1/1': 4, '2/1': 8, '4/1': 16, '8/1': 32 };
  const label = (n) => { const d = s.byName[n]; return d?.labels ? d.labels[Math.round(s.getP(n) - d.min)] : null; };
  const sync = $derived(label('delay_sync'));
  const time = $derived(sync && sync !== 'off' && beats[sync] ? Math.min(2, Math.max(0.02, (beats[sync] * 60) / s.getP('tempo'))) : s.getP('delay_time'));
  const set = $derived({ time, ratio: s.getP('delay_ratio'), feedback: s.getP('delay_feedback'), tone: s.getP('delay_tone'),
    mix: s.getP('delay_mix'), pingpong: label('delay_pingpong') === 'on' });
  const on = $derived(set.mix > 0);
  const list = $derived(echoes({ ...set, mix: on ? set.mix : 1 }, 48000, FLOOR));
  const tmax = $derived(Math.max(1, ...list.map((e) => e.t)) * 1.06);
  const X = (t) => P + (t / tmax) * (W - 2 * P);
  const base = (side) => P + LANE + side * (LANE + 8);
  const hgt = (db) => Math.max(2, ((db - FLOOR) / -FLOOR) * LANE);
  const ticks = $derived(Array.from({ length: Math.floor(tmax / (tmax > 4 ? 1 : 0.5)) + 1 }, (_, i) => i * (tmax > 4 ? 1 : 0.5)));
  const count = $derived(list.length);
</script>

<svg viewBox="0 0 {W} {H}" class="dl" class:off={!on} role="img" aria-label="Echoes of the delay over time, left and right">
  {#each [0, 1] as side}
    <line class="base" x1={P} x2={W - P} y1={base(side)} y2={base(side)} />
    <text class="lane" x={2} y={base(side) - 2}>{side ? 'R' : 'L'}</text>
    <rect class="dry" x={X(0) - 1.5} y={base(side) - LANE} width="3" height={LANE} />
  {/each}
  {#each list as e}
    <rect class="echo" x={X(e.t) - 1.5} y={base(e.side) - hgt(e.db)} width="3" height={hgt(e.db)} style="opacity:{0.25 + 0.75 * e.bright}" />
  {/each}
  {#each ticks as t}<text class="ax" x={X(t)} y={H - 2} text-anchor="middle">{t ? `${+t.toFixed(1)} s` : '0'}</text>{/each}
</svg>
<p class="muted cap">{Math.round(time * 1000)} ms{sync && sync !== 'off' ? ` · ${sync}` : ''}{set.pingpong ? ' · ping-pong' : set.ratio !== 1 ? ` · right × ${set.ratio.toFixed(2)}` : ''} · feedback {Math.round(set.feedback * 100)} % · {count} echoes above {FLOOR} dB{on ? '' : ' · off'}</p>

<style>
  .dl { display: block; width: 100%; height: auto; }
  .base { stroke: var(--line); }
  .dry { fill: var(--muted); opacity: .6; }
  .echo { fill: var(--accent); }
  .off .echo { filter: grayscale(1); }
  .lane, .ax { fill: var(--muted); font: 9px var(--mono); }
  .cap { margin: 4px 0 0; font-size: 11.5px; }
</style>
