<!-- Param.svelte — one parameter from the descriptor table, as a row: its label, its control, its value in its
     unit. A thin slider in normalized space (exp curves feel right), a switch for off / on, drawn buttons for a
     choice of waveforms, pills for a few choices, a menu for more, sixteen step buttons for a rhythm pattern, a row
     of named toggles for a mask (what a gate LFO opens: MASKS). Its value, the sound's value (`base`) and the setter come from the session unless given. A dot after the label:
     moved since the sound was loaded; double-click on the
     label or the slider puts that value back. The descriptor's help text is the tooltip.
     A slider is exact to set (slider.js): Shift while dragging is ten times finer, the arrows step it, and a
     double-click on the value types it (Enter sets it, Escape leaves it). A seed has a die that draws another. A right-click opens what can be done with it
     (paramMenu.js: back to the sound's value or the default, copy and paste, a modulator or a macro to move it).
     A setting that can move live has a "mod" button at the end of its row: it picks a modulator, and the row turns
     from a slider into its lanes, one per modulator in its color (RangeBar: the range it moves the setting over,
     the sound's value marked, a dot where it is now); the chip at the end of a lane swaps its ends, removes it (the
     last one gone, the slider is back) or adds another; a double-click on a lane's values types the setting's own
     value (the mark: what several modulators add their moves to). -->
<script>
  import { fromNorm, toNorm, format } from './synth.js';
  import { isWave, waveIcon } from './waves.js';
  import Seg from './Seg.svelte';
  import Pills from './Pills.svelte';
  import Switch from './Switch.svelte';
  import Select from './Select.svelte';
  import { session } from './session.svelte.js';
  import { precise, parseValue } from './slider.js';
  import { MASKS } from './engineui.js';
  import { paramMenu, modMenu, laneMenu, setLane, movable } from './paramMenu.js';
  import RangeBar from './RangeBar.svelte';
  import * as R from './routes.js';
  // the value, the sound's value and the setter default to the session's: pass them only for something else
  let { d, label, value: given, base: givenBase, onchange: given_set } = $props();
  const value = $derived(given ?? session.values[d.id] ?? d.def);
  const base = $derived(givenBase ?? session.baseline[d.id] ?? d.def);
  const onchange = (v) => (given_set ?? ((x) => session.setValue(d, x)))(v);
  const norm = $derived(toNorm(d, value));
  const changed = $derived(Math.abs(value - base) > 1e-6);
  // moved by routes or macros: its lanes (routes.js), and whether a modulator can move it (the "mod" button)
  const mod = $derived(given === undefined ? session.modLanes[d.id] : undefined);
  const canMod = $derived(given === undefined && movable(session, d));
  const menu = (e, title, items) => { const r = e.currentTarget.getBoundingClientRect(); session.ctxMenu = { x: r.left, y: r.bottom + 4, title, items }; };
  const at = (n) => format(d, fromNorm(d, Math.min(1, Math.max(0, n))));
  const ends = (l) => `${at(l.from)} → ${at(l.to)}`;
  const bare = (t) => (/kHz$/.test(t) ? t.replace(/\s*kHz$/, 'k') : t.replace(/\s*[a-zµ%°]+$/i, '')); // "1.78 kHz" -> "1.78k", "500 ms" -> "500"
  const short = (l) => `${bare(at(l.from))}–${bare(at(l.to))}`;
  const idx = $derived(Math.round(value - d.min));
  // a choice of waveforms: drawn buttons
  const waves = $derived(!!d.labels && /(^|_)wave$/.test(d.name) && d.labels.every(isWave));
  const toggle = $derived(d.labels?.length === 2 && d.labels[0] === 'off' && d.labels[1] === 'on');
  // a rhythm of 16 steps kept as a number (bit k = step k + 1): drawn as steps
  const steps = $derived(/(^|_)pattern$/.test(d.name) && d.min === 0 && d.max === 65535);
  const bits = $derived(Math.round(value));
  // its length: the steps of the same name ("pulse1_pattern" -> "pulse1_steps"); the steps past it are dimmed
  const used = $derived(steps ? Math.round(session.byName[d.name.replace(/pattern$/, 'steps')] ? session.getP(d.name.replace(/pattern$/, 'steps')) : 16) : 16);
  // a mask kept as a number: its bits by name, each a toggle
  const mask = $derived(Object.entries(MASKS).find(([re]) => new RegExp(re).test(d.name))?.[1] ?? null);
  // a seed (an instrument's serial number): a die draws another
  const dice = $derived(d.name === 'seed' || /_seed$/.test(d.name));
  let typing = $state(false); // the value is being typed
  function typed(e) {
    if (e.key === 'Escape') { e.stopPropagation(); typing = false; return; }
    if (e.key !== 'Enter') return;
    const v = parseValue(d, e.target.value);
    if (v !== null) onchange(v);
    typing = false;
  }
  const focus = (node) => { node.focus(); node.select(); };
</script>

<div class="param" class:changed title={d.help ?? ''} role="group" aria-label={label}
     oncontextmenu={(e) => { if (given !== undefined) return; e.preventDefault(); session.ctxMenu = { x: e.clientX, y: e.clientY, title: label, items: paramMenu(session, d, base) }; }}>
  <span class="label" role="button" tabindex="-1" title={changed ? 'moved · double-click: back to the sound\'s value' : ''} ondblclick={() => onchange(base)}>{label}</span>
  {#if steps}
    <div class="cell steps" role="group" aria-label={label}>
      {#each Array(16) as _, k}
        <button class:on={(bits >> k) & 1} class:past={k >= used} aria-pressed={!!((bits >> k) & 1)} aria-label="Step {k + 1}" onclick={() => onchange(bits ^ (1 << k))}></button>
      {/each}
    </div>
  {:else if mask}
    <div class="cell masks" role="group" aria-label={label}>
      {#each mask as name, k}
        <button class:on={(bits >> k) & 1} aria-pressed={!!((bits >> k) & 1)} onclick={() => onchange(bits ^ (1 << k))}>{name}</button>
      {/each}
    </div>
  {:else if toggle}
    <span class="cell"><Switch on={idx === 1} onchange={(v) => onchange(d.min + (v ? 1 : 0))} name={label} /></span>
  {:else if waves}
    <div class="cell"><Pills items={d.labels.map((l, i) => ({ id: i, label: l, draw: waveIcon(l) }))} value={idx} onpick={(i) => onchange(d.min + i)} size="icon" {label} /></div>
  {:else if d.labels && d.labels.length <= 4}
    <div class="cell"><Seg items={d.labels.map((l, i) => ({ id: i, label: l }))} value={idx} onpick={(i) => onchange(d.min + i)} wide {label} /></div>
  {:else if d.labels}
    <Select {label} value={idx} onchange={(i) => onchange(d.min + i)} options={d.labels.map((l, i) => ({ value: i, label: l }))} />
  {:else if mod?.lanes.length}
    <div class="lanes">
      {#each mod.lanes as l, i (l.type + (l.key ?? l.slot))}
        <RangeBar from={l.from} to={l.to} color={l.color} base={mod.base} live={i === 0 ? mod.live : null} label="{label} · {R.srcName(l.src)}"
                  text={at} onchange={(f, t) => setLane(session, l, f, t)} />
        {#if typing && i === 0}
          <input class="val mono" type="text" value={format(d, value)} aria-label="{label}: type its own value" use:focus onkeydown={typed} onblur={() => (typing = false)} />
        {:else}
          <span class="val lane editable" role="button" tabindex="-1" title="{R.srcName(l.src)}: {ends(l)} · the setting's own value {format(d, value)} (the mark) · double-click: type it"
                ondblclick={() => (typing = true)}>{short(l)}</span>
        {/if}
        <button class="chip" style="--c:{l.color}" title="{R.srcName(l.src)}: swap, remove, add another" aria-label="{R.srcName(l.src)} on {label}"
                onclick={(e) => menu(e, label, laneMenu(session, d, l))}>{l.type === 'macro' ? `M ${l.src.slice(5)}` : R.srcShort(l.src)}</button>
      {/each}
    </div>
  {:else}
    <span class="rng">
      <input type="range" aria-label={label} aria-valuetext={format(d, value)} min="0" max="1" step="0.001" value={norm} style="--p:{norm * 100}%"
             use:precise={{ value: () => norm, set: (n) => onchange(fromNorm(d, n)), step: d.curve === 'int' ? 1 / (d.max - d.min || 1) : undefined }}
             ondblclick={() => onchange(base)} />
    </span>
    {#if typing}
      <input class="val mono" type="text" value={format(d, value)} aria-label="{label}: type a value" use:focus onkeydown={typed} onblur={() => (typing = false)} />
    {:else}
      <span class="val editable" role="button" tabindex="-1" title="double-click: type a value" ondblclick={() => (typing = true)}>{format(d, value)}</span>
    {/if}
    {#if dice}<button class="modbtn" title="Another instrument: a new seed, drawn at random" aria-label="Draw another {label}"
                      onclick={() => onchange(d.min + Math.floor(Math.random() * (d.max - d.min + 1)))}>🎲</button>{/if}
        {#if canMod}<button class="modbtn" title="Move it with an envelope, an LFO, a macro…" aria-label="Modulate {label}"
                        onclick={(e) => menu(e, label, modMenu(session, d))}>mod</button>{/if}
  {/if}
</div>
