<!-- GrainSource.svelte — the granular engine's source, in its stage panel: the sample the grains are cut from, drawn
     (its waveform, the position as a line, the spray as a band around it; a click or a drag moves the position),
     the kit's samples to choose from, the demo kits, and audio files dropped here as a new kit. Drawn only when a
     setting or the kit changes; nothing moves. -->
<script>
  import { peaks } from './kit.js';
  import { session as s } from './session.svelte.js';

  const KITS = ['synth_textures', 'synth_analog', 'synth_hybrid', 'synth_glitch']; // built by host/kit_demo
  const get = s.getP, set = s.setP;
  const entries = $derived(s.kit?.entries ?? []);
  const index = $derived(Math.round(get('sample')) - 1);
  const e = $derived(entries[index] ?? null);
  let drag = $state(false), wave = $state(), width = $state(0), input, held = false;

  $effect(() => {
    const c = wave;
    if (!c || !width) return;
    const pos = get('position'), spray = get('spray');
    const dpr = devicePixelRatio, W = Math.round(width * dpr), H = Math.round(c.clientHeight * dpr);
    c.width = W;
    c.height = H;
    const ctx = c.getContext('2d'), css = getComputedStyle(c);
    ctx.clearRect(0, 0, W, H);
    if (!e) return;
    const pk = peaks(e.pcm, W), x = pos * W, half = 0.5 * spray * W;
    ctx.fillStyle = css.getPropertyValue('--accent-soft');
    ctx.fillRect(x - half, 0, Math.max(2 * half, dpr), H);
    for (let i = 0; i < W; i++) {
      ctx.fillStyle = Math.abs(i - x) <= half ? css.getPropertyValue('--accent') : css.getPropertyValue('--track');
      const lo = pk[2 * i], hi = pk[2 * i + 1];
      ctx.fillRect(i, H / 2 - hi * H * 0.46, 1, Math.max(1, (hi - lo) * H * 0.46));
    }
    ctx.fillStyle = css.getPropertyValue('--text');
    ctx.fillRect(Math.round(x) - dpr, 0, 2 * dpr, H);
  });

  function place(ev) {
    const r = wave.getBoundingClientRect();
    set('position', +Math.min(1, Math.max(0, (ev.clientX - r.left) / r.width)).toFixed(4));
  }
  function down(ev) { if (!e) return; held = true; wave.setPointerCapture(ev.pointerId); place(ev); }
  function move(ev) { if (held) place(ev); }
  function dropped(ev) {
    ev.preventDefault();
    drag = false;
    if (ev.dataTransfer?.files?.length) s.dropFiles(ev.dataTransfer.files);
  }
</script>

{#if e}
  <canvas bind:this={wave} bind:clientWidth={width} class="wave" onpointerdown={down} onpointermove={move}
          onpointerup={() => (held = false)} onpointercancel={() => (held = false)}
          aria-label="{e.name}: click or drag to move the position"></canvas>
  <p class="muted small">{e.name} · {(e.frames / 48000).toFixed(2)} s · the line is the position, the band the spray</p>
{:else}<p class="hint">No sample: choose a kit below, or drop audio files.</p>{/if}
{#if entries.length}
  <div class="chips">{#each entries.slice(0, 16) as x, k}<button class="chip" class:on={k === index} onclick={() => set('sample', k + 1)}>{x.name}</button>{/each}</div>
{/if}
<div class="drop" class:drag role="region" aria-label="Drop audio files"
     ondragover={(ev) => { ev.preventDefault(); drag = true; }} ondragleave={() => (drag = false)} ondrop={dropped}>
  <p class="hint">Kit: {#each KITS as k, i}{#if i}<span class="muted"> · </span>{/if}<button class="link" class:cur={s.kitName === k} onclick={() => s.loadNamedKit(k)}>{k.replace('synth_', '')}</button>{/each}.
    Or drop audio files here (WAV, AIFF, FLAC, MP3), or <button class="link" onclick={() => input.click()}>pick them</button>: long, tonal recordings make the best clouds.</p>
</div>
<input bind:this={input} type="file" accept="audio/*,.wav,.aif,.aiff,.flac,.mp3" multiple hidden
       onchange={(ev) => { if (ev.target.files.length) s.dropFiles(ev.target.files); ev.target.value = ''; }} />

<style>
  .wave { display: block; width: 100%; height: 96px; border-radius: 8px; background: var(--faint); cursor: ew-resize; touch-action: none; }
  .small { margin: 6px 0 0; font-size: 11px; }
  .hint { margin: 0; }
  .chips { display: flex; flex-wrap: wrap; gap: 6px; margin: 8px 0; }
  .drop { margin-top: 8px; padding: 12px; border: 1px dashed var(--line); border-radius: 8px; }
  .drop.drag { border-color: var(--accent); background: var(--accent-soft); }
  .link { border: 0; background: none; padding: 0; color: var(--accent); text-decoration: underline; font: inherit; cursor: pointer; }
  .link.cur { font-weight: 600; text-decoration: none; }
</style>
