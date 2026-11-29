<!-- GraphView.svelte — the Synth view's Graph: the whole sound on one line, from the notes to the speakers, drawn
     from the stage descriptors (dsp/engines/engine.h): Notes → the voice → the engine's stages → the effect bus (in the
     rack's order) → Speakers, in columns along the signal. Only what is on is drawn (a stage switched off leaves the
     picture, the signal joins around it). Above the blocks, the four parts of the sound (graphmods.js: Event, Engine,
     Transform, Output) name the stretch they cover; under each block, pictograms say what moves it. A click on a
     block opens its settings in the side panel, a click on a pictogram that modulator. The line scrolls sideways when
     the blocks would get narrower than MINW. -->
<script>
  import { session as s } from './session.svelte.js';
  import { ICONS } from './icons.js';
  import { PARTS, partOf, modsByStage, MOD_ICON } from './graphmods.js';
  let { onpick } = $props(); // onpick(stage): a block clicked

  const words = (x) => (x ?? '').split(' ').filter(Boolean);
  const isOn = (st) => !st.enable || Math.abs(s.getP(st.enable) - st.off) > 1e-6;
  const badges = $derived(modsByStage(s));

  // the stages along the signal, those on, each with the stages on that feed it (around those off)
  const audio = $derived.by(() => {
    const st = s.engine?.stages?.length ? s.engine.stages : [{ id: 'engine', label: s.engine?.name ?? 'engine', kind: 'source', inputs: '' }];
    const voice = st.find((x) => x.kind === 'voice');
    const eng = st.filter((x) => x.kind !== 'mod' && x.kind !== 'voice');
    const fed = new Set(eng.flatMap((x) => words(x.inputs)));
    const ends = eng.filter((x) => !fed.has(x.id)).map((x) => x.id).join(' ');
    const all = [...eng, ...(s.fxStages ?? []).map((x) => ({ ...x, inputs: x.inputs === 'engine' ? ends : x.inputs }))];
    const byId = Object.fromEntries(all.map((x) => [x.id, x]));
    const feeds = (id, seen = new Set()) => {
      if (seen.has(id) || !byId[id]) return [];
      seen.add(id);
      return isOn(byId[id]) ? [id] : words(byId[id].inputs).flatMap((x) => feeds(x, seen));
    };
    const head = voice ? voice.id : 'in'; // what makes the sound starts from the notes (through the voice)
    const inner = all.filter(isOn).map((x) => ({ ...x, inputs: [...new Set(words(x.inputs).flatMap((i) => feeds(i)))].join(' ') || head }));
    const used = new Set(inner.flatMap((x) => words(x.inputs)));
    return [{ id: 'in', label: 'Notes', kind: 'port', inputs: '' }, ...(voice ? [{ ...voice, inputs: 'in' }] : []), ...inner,
            { id: 'out', label: 'Speakers', kind: 'port', inputs: inner.filter((x) => !used.has(x.id)).map((x) => x.id).join(' ') }];
  });

  // columns by longest path from the notes; rows within a column, centred
  let W = $state(800);
  const BW = 112, BH = 36, ROWH = 64, TOP = 34, MINW = 92, PORT = 64;
  const layout = $derived.by(() => {
    const byId = Object.fromEntries(audio.map((x) => [x.id, x])), col = {};
    const depth = (id, seen = new Set()) => {
      if (col[id] !== undefined) return col[id];
      if (seen.has(id)) return 0;
      seen.add(id);
      const ins = words(byId[id]?.inputs).filter((x) => byId[x]);
      return (col[id] = ins.length ? 1 + Math.max(...ins.map((x) => depth(x, seen))) : 0);
    };
    audio.forEach((x) => depth(x.id));
    const rows = {}, pos = {};
    for (const x of audio) pos[x.id] = { c: col[x.id], r: (rows[col[x.id]] = (rows[col[x.id]] ?? -1) + 1) };
    const ncol = Math.max(...Object.values(col)) + 1, nrow = Math.max(...Object.values(rows)) + 1;
    const bw = Math.min(BW, Math.max(MINW, (W - (ncol - 1) * 16) / ncol));
    const cw = Math.max(W, ncol * bw + (ncol - 1) * 16), g = ncol > 1 ? (cw - ncol * bw) / (ncol - 1) : 0;
    const xy = {};
    for (const [id, { c, r }] of Object.entries(pos)) {
      const port = byId[id].kind === 'port';
      xy[id] = { x: c * (bw + g) + (id === 'out' ? bw - PORT : 0), y: TOP + ((nrow - (rows[c] + 1)) * ROWH) / 2 + r * ROWH, w: port ? PORT : bw };
    }
    return { xy, cw, height: TOP + nrow * ROWH };
  });

  // the four parts, each over the stretch of blocks it covers
  const bands = $derived(PARTS.map((p) => {
    const ps = audio.filter((x) => x.kind !== 'port' && partOf(x) === p.id).map((x) => layout.xy[x.id]);
    return ps.length ? { ...p, x0: Math.min(...ps.map((q) => q.x)), x1: Math.max(...ps.map((q) => q.x + q.w)) } : null;
  }).filter(Boolean));

  function edge(a, b) { // from the right side of a to the left side of b
    const p = layout.xy[a], q = layout.xy[b];
    const x1 = p.x + p.w, y1 = p.y + BH / 2, x2 = q.x, y2 = q.y + BH / 2, mx = (x1 + x2) / 2;
    return `M${x1},${y1} C${mx},${y1} ${mx},${y2} ${x2},${y2}`;
  }
</script>

<p class="tip muted">A block opens its settings, a pictogram what moves it</p>
<div class="chain">
  <div class="scroll" bind:clientWidth={W}>
  <svg width={layout.cw} height={layout.height} role="group" aria-label="The sound, from the notes to the speakers">
    {#each bands as b (b.id)}
      <g class="band"><title>{b.label}: {b.about}</title>
        <path d="M{b.x0},18 L{b.x1},18" /><text x={b.x0} y="12">{b.label}</text></g>
    {/each}
    {#each audio as x}{#each words(x.inputs).filter((i) => layout.xy[i]) as from}<path class="wire" d={edge(from, x.id)} />{/each}{/each}
    {#each audio as x (x.id)}
      {@const p = layout.xy[x.id]}
      {@const port = x.kind === 'port'}
      <!-- svelte-ignore a11y_no_noninteractive_tabindex (the role is a button whenever it is focusable) -->
      <g class="block {x.kind}" class:pick={!port} transform="translate({p.x},{p.y})" role={port ? 'img' : 'button'} tabindex={port ? undefined : 0}
         aria-label={x.label} onclick={() => !port && onpick?.(x)}
         onkeydown={(e) => { if (!port && (e.key === 'Enter' || e.key === ' ')) { e.preventDefault(); onpick?.(x); } }}>
        <title>{x.label}</title>
        <rect width={p.w} height={BH} rx={port ? BH / 2 : 7} />
        <text x="9" y={BH / 2 + 4}>{x.label}</text>
        {#each (badges[x.id] ?? []).slice(0, Math.floor(p.w / 17)) as b, j}
          <!-- svelte-ignore a11y_click_events_have_key_events, a11y_no_static_element_interactions -->
          <g class="badge {b.kind}" transform="translate({j * 17},{BH + 2})" onclick={(e) => { e.stopPropagation(); b.open(); }}>
            <title>{b.label}: open it</title>
            <rect width="16" height="16" rx="4" />
            <svg x="2" y="2" width="12" height="12" viewBox="0 0 16 16"><path d={ICONS[MOD_ICON[b.kind]].d} />{#if ICONS[MOD_ICON[b.kind]].fill}<path class="fill" d={ICONS[MOD_ICON[b.kind]].fill} />{/if}</svg>
          </g>
        {/each}
      </g>
    {/each}
  </svg>
  </div>
</div>

<style>
  .tip { margin: 4px 0 10px; font-size: 11.5px; }
  .band path { stroke: var(--line); stroke-width: 2; stroke-linecap: round; }
  .band text { font: 600 10.5px var(--sans); fill: var(--muted); letter-spacing: .04em; text-transform: uppercase; }
</style>
