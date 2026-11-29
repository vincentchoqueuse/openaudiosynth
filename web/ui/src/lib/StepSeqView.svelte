<!-- StepSeqView.svelte — a step sequencer's editor: its 16 steps as bars 0..1 across the panel's width, drawn and set
     with the pointer (press and sweep across the bars to draw a line of values; double-click a bar: 0), the steps past
     its count dimmed, then its settings (how many steps, the length of a step on the tempo, its glide). Nothing moves:
     it is redrawn only when a value changes. -->
<script>
  import Param from './Param.svelte';
  import { session as s } from './session.svelte.js';
  let { prefix } = $props(); // "seq1_"

  const N = 16;
  const steps = $derived(Math.round(s.getP(prefix + 'steps')));
  const vals = $derived(Array.from({ length: N }, (_, i) => s.getP(`${prefix}s${i + 1}`)));
  let box = $state(), drawing = false, last = null; // the bar and value drawn last: a fast sweep fills the bars between
  function at(e) {
    const r = box.getBoundingClientRect();
    const i = Math.min(N - 1, Math.max(0, Math.floor(((e.clientX - r.left) / r.width) * N)));
    const v = Math.min(1, Math.max(0, 1 - (e.clientY - r.top) / r.height));
    const [i0, v0] = last ?? [i, v], d = Math.abs(i - i0);
    for (let k = 0; k <= d; k++) {
      const j = i0 + Math.sign(i - i0) * k, w = d ? v0 + ((v - v0) * k) / d : v;
      s.setP(`${prefix}s${j + 1}`, Math.round(w * 100) / 100);
    }
    last = [i, v];
  }
  function down(e) { drawing = true; last = null; box.setPointerCapture(e.pointerId); at(e); }
  function move(e) { if (drawing) at(e); }
  const settings = $derived(['steps', 'sync', 'glide'].map((n) => ({ d: s.byName[prefix + n], label: n[0].toUpperCase() + n.slice(1) })).filter((x) => x.d));
</script>

<div class="seq" bind:this={box} role="group" aria-label="Steps: draw their values" onpointerdown={down} onpointermove={move}
     onpointerup={() => (drawing = false)} onpointercancel={() => (drawing = false)}>
  {#each vals as v, i}
    <button class="bar" class:past={i >= steps} aria-label="Step {i + 1}: {Math.round(v * 100)} %" tabindex="-1"
            ondblclick={() => s.setP(`${prefix}s${i + 1}`, 0)}><span style="height:{Math.max(2, v * 100)}%"></span></button>
  {/each}
</div>
<div class="ptable">{#each settings as { d, label } (d.id)}<Param {d} {label} />{/each}</div>

<style>
  .seq { display: grid; grid-template-columns: repeat(16, 1fr); gap: 3px; height: 110px; margin-bottom: 10px; touch-action: none; cursor: crosshair; }
  .bar { position: relative; padding: 0; border: 0; border-radius: 3px; background: var(--faint); cursor: crosshair; }
  .bar span { position: absolute; left: 0; right: 0; bottom: 0; border-radius: 3px; background: #1fa6b8; pointer-events: none; }
  .bar.past span { opacity: .25; }
  .bar.past { opacity: .6; }
</style>
