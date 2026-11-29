<!-- KitPanel.svelte — the panel of the sampler engine's rows. A sampler (pad 0..15): its sample drawn (its waveform,
     the region played lit between its start and end points, dragged with the pointer, an arrow for its direction;
     a click on it plays it), then its settings, the note it listens to first (its MIDI filter). The Kit: the
     settings every sampler shares, and its samples: audio files dropped on the panel (or picked with the button)
     become a new kit. Drawn only when a setting changes; nothing moves. -->
<script>
  import { cap, zoneHidden } from './naming.js';
  import Section from './Section.svelte';
  import Param from './Param.svelte';
  import { peaks, noteName } from './kit.js';
  import { session as s } from './session.svelte.js';
  let { pad = null, params = [] } = $props(); // pad: 0..15, or null for the Kit

  const kit = $derived(s.kit), synth = $derived(s.synth);
  const KIT = ['volume', 'tune', 'velocity', 'resonance', 'release'];
  const entries = $derived(kit?.entries ?? []);
  const extra = $derived(entries.slice(16));
  const e = $derived(pad === null ? null : entries[pad] ?? null);
  const get = s.getP, set = s.setP;
  const p = (n) => `pad${pad + 1}_${n}`;
  // the note a click plays: its filter's lowest note, or its sample's note in the kit
  const note = $derived(pad === null ? null : get(p('zone')) >= 0.5 ? Math.round(get(p('key_low'))) : e?.note);
  const secs = (x) => (x.frames / 48000).toFixed(2) + ' s';

  let drag = $state(false), wave = $state(), width = $state(0), input;
  function hit() {
    if (note === undefined || note === null) return;
    synth.noteOn(note, 110);
    setTimeout(() => synth.noteOff(note), 250);
  }

  // the waveform with the region played
  $effect(() => {
    const c = wave;
    if (!c || !width) return;
    const st = get(p('start')), en = get(p('end')), rev = get(p('reverse')) >= 0.5;
    const dpr = devicePixelRatio, W = Math.round(width * dpr), H = Math.round(c.clientHeight * dpr);
    c.width = W;
    c.height = H;
    const ctx = c.getContext('2d'), css = getComputedStyle(c);
    ctx.clearRect(0, 0, W, H);
    if (!e) return;
    const pk = peaks(e.pcm, W), x0 = st * W, x1 = Math.max(x0 + 1, en * W);
    ctx.fillStyle = css.getPropertyValue('--accent-soft');
    ctx.fillRect(x0, 0, x1 - x0, H);
    for (let x = 0; x < W; x++) {
      ctx.fillStyle = x >= x0 && x <= x1 ? css.getPropertyValue('--accent') : css.getPropertyValue('--track');
      const lo = pk[2 * x], hi = pk[2 * x + 1];
      ctx.fillRect(x, H / 2 - hi * H * 0.46, 1, Math.max(1, (hi - lo) * H * 0.46));
    }
    ctx.fillStyle = css.getPropertyValue('--text');
    for (const x of [x0, x1]) ctx.fillRect(Math.round(x) - dpr, 0, 2 * dpr, H);
    ctx.font = `${10.5 * dpr}px ui-monospace, monospace`;
    ctx.fillText(rev ? '◀ reverse' : '▶', x0 + 6 * dpr, 14 * dpr);
  });

  // dragging the nearer marker; a click without moving plays it
  let grab = null, moved = false;
  function down(ev) {
    if (!e) return;
    const r = wave.getBoundingClientRect(), f = (ev.clientX - r.left) / r.width;
    grab = Math.abs(f - get(p('start'))) <= Math.abs(f - get(p('end'))) ? 'start' : 'end';
    moved = false;
    wave.setPointerCapture(ev.pointerId);
  }
  function move(ev) {
    if (!grab) return;
    moved = true;
    const r = wave.getBoundingClientRect();
    let f = Math.min(1, Math.max(0, (ev.clientX - r.left) / r.width));
    f = grab === 'start' ? Math.min(f, get(p('end')) - 0.002) : Math.max(f, get(p('start')) + 0.002);
    set(p(grab), +f.toFixed(4));
  }
  function up() { if (grab) hit(); grab = null; }

  function dropped(ev) {
    ev.preventDefault();
    drag = false;
    if (ev.dataTransfer?.files?.length) s.dropFiles(ev.dataTransfer.files);
  }
</script>

{#if pad !== null}
  <Section icon="shape" title="Sample" note={e ? `${secs(e)} · ${note !== undefined ? noteName(note) : ''}` : ''}>
    {#if e}
      <canvas bind:this={wave} bind:clientWidth={width} class="wave" onpointerdown={down} onpointermove={move} onpointerup={up}
              aria-label="{e.name}: drag the start and end points, click to play it"></canvas>
      <p class="muted small">{e.name} · drag the start and end points · a click plays it</p>
    {:else}<p class="hint">No sample here: the kit has fewer than {pad + 1}. Load more in the Kit.</p>{/if}
  </Section>
  <Section icon="sliders" title="Settings" note={String(params.length)}>
    <div class="ptable">{#each params.filter(({ d }) => !zoneHidden(d.name, s.getP)) as { d, label } (d.id)}<Param {d} label={label === 'Zone' ? 'MIDI filter' : cap(label)} />{/each}</div>
  </Section>
{:else}
  <Section icon="sliders" title="Settings" note={String(KIT.length)}>
    <div class="ptable">{#each KIT as key}{@const d = s.byName[key]}{#if d}<Param {d} label={cap(key)} />{/if}{/each}</div>
  </Section>
  <Section icon="slot" title="Samples" note={String(entries.length)}>
    <div class="drop" class:drag role="region" aria-label="Drop audio files"
         ondragover={(ev) => { ev.preventDefault(); drag = true; }} ondragleave={() => (drag = false)} ondrop={dropped}>
      <p class="hint">Drop audio files here (WAV, AIFF, FLAC, MP3), or <button class="link" onclick={() => input.click()}>pick them</button>. A name starting with a MIDI note, like <code>36_kick.wav</code>, sets its note; the others follow from C2. The first 16 are the samplers.</p>
      {#if extra.length}<p class="hint">{extra.length} more sample{extra.length > 1 ? 's' : ''} ({extra.map((x) => noteName(x.note)).join(', ')}) play with the default settings.</p>{/if}
    </div>
    <input bind:this={input} type="file" accept="audio/*,.wav,.aif,.aiff,.flac,.mp3" multiple hidden
           onchange={(ev) => { if (ev.target.files.length) s.dropFiles(ev.target.files); ev.target.value = ''; }} />
  </Section>
{/if}

<style>
  .wave { display: block; width: 100%; height: 96px; border-radius: 8px; background: var(--faint); cursor: ew-resize; touch-action: none; }
  .small { margin: 6px 0 0; font-size: 11px; }
  .hint { margin: 0; }
  .drop { padding: 12px; border: 1px dashed var(--line); border-radius: 8px; display: grid; gap: 8px; }
  .drop.drag { border-color: var(--accent); background: var(--accent-soft); }
  .link { border: 0; background: none; padding: 0; color: var(--accent); text-decoration: underline; font: inherit; cursor: pointer; }
</style>
