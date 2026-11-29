<!-- RangeBar.svelte — a range of a setting, in the color of what moves it: two handles on the setting's track, `from`
     (hollow: where the source at 0 puts the setting) and `to` (filled: at 1), the band between them, a thin mark at
     the sound's value (base) and a dot where the setting is now (live, null: none). Values are positions 0..1 on the
     track (lo..hi map to its ends: -1..1 for a note's routes); a range may pass the ends, its handle then waits at the
     end. Two native sliders, laid over each other, carry the keyboard (arrows, Shift ten times finer: slider.js) and
     the screen readers; double-click on a handle swaps the two ends. Read-only, it only shows the range (the
     Modulation tables: a range is set on its setting's row). -->
<script>
  import { precise } from './slider.js';
  let { from, to, lo = 0, hi = 1, color = 'var(--accent)', base = null, live = null, label = '', text = (v) => String(v),
        onchange = null, readonly = false } = $props(); // readonly: a picture of the range, set on the setting's own row
  const pos = (v) => Math.min(1, Math.max(0, (v - lo) / (hi - lo)));
  const val = (p) => lo + p * (hi - lo);
  const a = $derived(pos(from)), b = $derived(pos(to));
</script>

<span class="rbar" style="--c:{color}">
  <span class="track" aria-hidden="true"></span>
  <span class="band" style="left:{Math.min(a, b) * 100}%; width:{Math.max(0.4, Math.abs(b - a) * 100)}%" aria-hidden="true"></span>
  {#if base !== null}<span class="base" style="left:{pos(base) * 100}%" aria-hidden="true" title="the sound's value"></span>{/if}
  {#if live !== null}<span class="live" style="left:{pos(live) * 100}%" aria-hidden="true"></span>{/if}
  {#if readonly}
    <span class="mark from" style="left:{a * 100}%" aria-hidden="true"></span><span class="mark to" style="left:{b * 100}%" aria-hidden="true"></span>
  {:else}
  <input type="range" class="end from" min="0" max="1" step="0.001" value={a} aria-label="{label}: from" aria-valuetext={text(from)}
         use:precise={{ value: () => a, set: (p) => onchange(val(p), to) }} ondblclick={() => onchange(to, from)} title="from (source at 0) · double-click: swap" />
  <input type="range" class="end to" min="0" max="1" step="0.001" value={b} aria-label="{label}: to" aria-valuetext={text(to)}
         use:precise={{ value: () => b, set: (p) => onchange(from, val(p)) }} ondblclick={() => onchange(to, from)} title="to (source at 1) · double-click: swap" />
  {/if}
</span>

<style>
  .rbar { position: relative; display: block; height: 18px; min-width: 0; }
  .track, .band, .base, .live { position: absolute; top: 50%; pointer-events: none; }
  .track { left: 0; right: 0; height: 3px; margin-top: -1.5px; border-radius: 2px; background: var(--track); }
  .band { height: 5px; margin-top: -2.5px; border-radius: 3px; background: var(--c); opacity: .85; }
  .base { width: 1.5px; height: 14px; margin: -7px 0 0 -.75px; background: var(--text); opacity: .55; }
  .live { width: 8px; height: 8px; margin: -4px 0 0 -4px; border-radius: 50%; background: var(--surface); border: 2px solid var(--c);
    box-sizing: border-box; transition: left 60ms linear; }
  .mark { position: absolute; top: 50%; width: 4px; height: 12px; margin: -6px 0 0 -2px; border-radius: 2px; border: 1.5px solid var(--c);
    box-sizing: border-box; background: var(--surface); pointer-events: none; }
  .mark.to { background: var(--c); }
  .end { position: absolute; inset: 0; width: 100%; height: 100%; margin: 0; background: none; pointer-events: none; -webkit-appearance: none; appearance: none; }
  .end::-webkit-slider-runnable-track { background: none; border: 0; height: 18px; }
  .end::-moz-range-track { background: none; border: 0; }
  .end::-webkit-slider-thumb { -webkit-appearance: none; pointer-events: auto; width: 6px; height: 16px; margin-top: 1px; border-radius: 3px; cursor: ew-resize;
    border: 2px solid var(--c); box-sizing: border-box; background: var(--surface); }
  .end::-moz-range-thumb { pointer-events: auto; width: 6px; height: 16px; border-radius: 3px; cursor: ew-resize; border: 2px solid var(--c); box-sizing: border-box; background: var(--surface); }
  .end.to::-webkit-slider-thumb { background: var(--c); }
  .end.to::-moz-range-thumb { background: var(--c); }
  .end:focus-visible { outline: none; }
  .end:focus-visible::-webkit-slider-thumb { box-shadow: 0 0 0 3px color-mix(in srgb, var(--c) 35%, transparent); }
</style>
