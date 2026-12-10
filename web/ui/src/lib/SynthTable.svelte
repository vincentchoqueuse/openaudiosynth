<!-- SynthTable.svelte — every module of the sound as the records of one table, the way a database admin shows a
     collection: the instrument's stages in the order its signal flows (the sampler: its kit), the effect chain (the
     output filter and the crush, the effects added to the rack, the master, the saturation, the limiter), the sources
     of modulation (envelopes, LFOs, Wander, the controllers) and the eight macros. A toolbar: a search (names,
     settings, what a module moves; the settings it finds are listed above the table, each set right there), in the Modulation tab a Controller menu (the controllers that move nothing are no rows; it opens one), then the actions: Init and Randomize (effects are added in the chain above: EffectChain). Columns are fields: Type first (source, transform, modulation or macro: an icon on its colour; a modulator's says its kind), Name, On (a switch: onoff.js; a lock
     when the module is always on), Summary (its main settings) and Moves (what a source or a macro moves); a click on
     a head sorts. Every module is listed, on or off. A row's cog, or a click on it, opens the record in the side panel. Under
     the table, the count. -->
<script>
  import DataTable from './DataTable.svelte';
  import Switch from './Switch.svelte';
  import Icon from './Icon.svelte';
  import { session as s } from './session.svelte.js';
  import { engineStages, fxStages, eventStages, summary, summaryParams, stageOn, ROLE } from './stages.js';
  import Scrub from './Scrub.svelte';
  import { rack } from './rack.svelte.js';
  import { modRows, inUse as modInUse, modPlaces, setModPlace } from './mods.js';
  import Select from './Select.svelte';
  import { human } from './naming.js';
  import * as R from './routes.js';
  import * as M from './matrix.js';
  import { MOD_ICON, stageOf } from './graphmods.js';
  import Param from './Param.svelte';
  import { precise } from './slider.js';
  import { noteName } from './kit.js';
  // event: the note's way to the engine (the part's input, the note effects, the voice); audio: what makes and shapes the sound (sources, transforms); mod: what moves it (envelopes, LFOs, controllers);
  // macro: the eight macros, and Wander, which moves them
  let { scope = 'audio' } = $props();
  const SCOPE = { event: ['event'], audio: ['source', 'transform'], mod: ['modulation'], macro: ['macro'] };
  import { isOn, locked, toggle } from './onoff.js';

  /* every module is one of four: a source makes the sound (oscillators, noise, the kit, the voice that plays them), a
   * transform works on it (filters, amp, every effect up to the output), a modulation moves settings over time, a macro
   * moves several at once from one control */
  const TYPE_ICON = { source: 'source', transform: 'transform', modulation: 'modsrc', macro: 'macro', event: 'sequence' }; // icons.js
  // a modulator's pictogram says its kind, as in the Graph (graphmods.js): envelope, LFO, controller, random walk
  const iconOf = (r) => {
    if (r.tag !== 'modulation') return TYPE_ICON[r.tag];
    if (r.key === 'wander' || r.key === 'slip') return 'dice';
    if (r.ctl) return MOD_ICON.ctl;
    if (r.type === 'step sequencer') return 'sequence';
    const env = r.type === 'envelope' || (r.kind === 'stage' && /env/i.test(r.title));
    return MOD_ICON[env ? 'env' : 'lfo'];
  };
  const CLASS = { source: 'source', voice: 'event', filter: 'transform', amp: 'transform', mod: 'modulation' };

  const fx = $derived(fxStages(s));
  const allStages = $derived([...(s.engine?.stages ?? []), ...(s.fxStages ?? [])]);
  const inRack = (id) => s.rack.includes(id);
  $effect(() => rack.sync());
  // Init: a new sound on the same instrument; Randomize: every setting of the instrument somewhere else
  function init() {
    if (s.changedCount && !confirm('Start a new sound on this instrument? The edits of this one are not kept.')) return;
    s.newSound(s.engine.name);
  }

  // ---- every row ----
  const movesOf = (m) => m.kinds.flatMap((kind) => R.keys(kind).map((k) => R.get(s, k))).filter((x) => x.src && x.srcLabel === m.src);
  const lab = (p, n) => { const d = s.byName[p + n]; return d?.labels?.[Math.round(s.getP(p + n) - d.min)]; };
  function modLine(m) { // an LFO's wave and rate or division, an envelope's points and loop, Wander's amount
    if (m.key === 'wander') return `${(s.getP('wander') * 100).toFixed(0)} % · ${s.getP('wander_rate').toPrecision(2)} Hz`;
    if (m.ctl) return '';
    if (m.key === 'slip') return `every ${s.getP('slip_pause').toPrecision(2)} s · ${s.getP('slip_time').toPrecision(2)} s · ${lab('slip_', 'direction') ?? ''}`;
    const p = m.prefix;
    if (m.type === 'Step sequencer') return `${Math.round(s.getP(p + 'steps'))} steps · ${lab(p, 'sync') ?? ''}${s.getP(p + 'glide') > 0 ? ' · glide' : ''}`;
    if (m.type === 'LFO') return `${lab(p, 'wave') ?? ''} · ${Math.round(s.getP(p + 'sync')) ? lab(p, 'sync') : `${s.getP(p + 'rate').toPrecision(3)} Hz`}`;
    const loop = lab(p, 'mode');
    return `${Math.round(s.getP(p + 'points'))} points${loop && loop !== 'oneshot' ? ' · ' + loop.replace('_', ' ') : ''}`;
  }
  const rows = $derived.by(() => {
    const out = [];
    if (s.engine?.name === 'sampler') { // 16 samplers, each on the note it listens to, then the kit's own settings
      const entries = s.kit?.entries ?? [];
      for (let k = 0; k < 16; k++) {
        const e = entries[k], z = s.getP(`pad${k + 1}_zone`) >= 0.5, lo = Math.round(s.getP(`pad${k + 1}_key_low`)), hi = Math.round(s.getP(`pad${k + 1}_key_high`));
        const where = z ? (lo === hi ? noteName(lo) : `${noteName(lo)}–${noteName(hi)}`) : e ? `${noteName(e.note)} (kit)` : '—';
        out.push({ key: 'pad' + k, kind: 'kit', title: `Sampler ${k + 1}`, tag: 'source', type: 'sampler', words: `sampler pad ${e?.name ?? ''}`, dim: !e,
                   sum: e ? `${e.name} · ${where} · ${s.getP(`pad${k + 1}_level`).toFixed(1)} dB` : 'empty', moves: '' });
      }
      out.push({ key: 'kit', kind: 'kit', title: 'Kit', tag: 'source', type: 'samples', words: 'kit samples load',
                 sum: `${entries.length} samples${s.kitName ? ` · ${s.kitName}` : ''}`, moves: '' });
    }
    // a stage: its class (tag), and what it is more precisely (type: filter, amp, effect...), for the search
    const stage = (r, tag, type, engine, fx = !engine) => out.push({ ...r, kind: 'stage', tag, type, engine, fx, sum: stageOn(s, r.st) ? summary(s, r, 3, engine) : '',
                                                       sumPs: summaryParams(s, r, 3, engine), moves: '' });
    // the instrument's matrix is no row: each of its slots is with its source and on what it moves (matrix.js)
    for (const r of eventStages(s)) stage(r, 'event', r.key === 'input' ? 'input' : 'note effect', false, false); // the note's way in
    for (const r of engineStages(s)) if (!(r.key === 'matrix' && M.hasMatrix(s)) && s.engine?.name !== 'sampler' && r.key !== 'voice') stage(r, CLASS[r.st?.kind] ?? 'source', (ROLE[r.st?.kind] ?? 'stage').toLowerCase(), true);
    const slotsOf = (src) => (src ? M.from(s, src).map((x) => M.dstName(x.dst)) : []);
    for (const r of out) if (r.tag === 'modulation') { r.cat = s.engine?.name ?? 'Instrument'; 
      const src = M.srcOfStage(s, r.key), label = (id) => s.engine.stages.find((x) => x.id === id)?.label ?? id;
      r.moves = (src ? slotsOf(src) : (r.st?.targets ?? '').split(' ').filter(Boolean).map(label)).join(', '); } // its own envelopes, LFOs
    const first = fx.findIndex((r) => inRack(r.key));
    fx.forEach((r, i) => { if (i < first && !inRack(r.key)) stage(r, 'transform', 'effect', false); });
    for (const id of rack.used()) stage(fx.find((r) => r.key === id), 'transform', 'effect', false);
    fx.forEach((r, i) => { if (i > first && !inRack(r.key)) stage(r, 'transform', 'output', false); });
    // the sound's eight places of modulators, in their order, a None place empty; then the controllers
    const mods = modRows(), placed = (s.modsGen, modPlaces());
    const ordered = [...placed.map((key, k) => (key ? { ...mods.find((m) => m.key === key), place: k } : { key: 'mplace:' + k, place: k, none: true })),
                     ...mods.filter((m) => !m.key.startsWith('mod'))];
    for (const m of ordered) {
      if (m.none) { out.push({ key: m.key, kind: 'mod', place: m.place, none: true, title: 'None', tag: 'modulation', type: 'none', cat: '', sum: '', moves: '', dim: true, open: false }); continue; }
      const moves = m.key === 'wander' ? (s.getP('wander') > 0 ? 'the macros' : '')
        : [...movesOf(m).map((x) => R.dstName(s, x)), ...(m.ctl ? slotsOf(M.srcOfCtl(s, m.src)) : [])].join(', ');
      out.push({ ...m, title: m.label, kind: 'mod', tag: 'modulation', type: m.type.toLowerCase(), sum: modLine(m), moves, dim: m.ctl && !moves,
                 cat: m.ctl ? 'Controller' : 'Sound' });
    }
    s.macroNames.forEach((name, k) => {
      const maps = s.macroMaps.filter((r) => r.macro === k && r.dst), targets = maps.map((r) => human(r.dst.name));
      // the modules it moves, each once: a button that opens it (its settings moved in its tooltip)
      const goes = [];
      for (const m of maps) {
        const own = allStages.find((x) => x.kind !== 'voice' && x.params.split(' ').some((t) => (t.endsWith('_') ? m.dst.name.startsWith(t) : m.dst.name === t)));
        const id = own?.id ?? stageOf(s, m.dst.name), st = own ?? allStages.find((x) => x.id === id);
        if (!st) continue;
        const g = goes.find((x) => x.id === id) ?? (goes.push({ id, label: st.label, icon: st.kind === 'mod' ? MOD_ICON[/env/i.test(st.label) ? 'env' : 'lfo'] : TYPE_ICON[CLASS[st.kind] ?? 'transform'] ?? 'transform', what: [] }), goes[goes.length - 1]);
        g.what.push(human(m.dst.name));
      }
      out.push({ key: 'm' + k, k, kind: 'macro', title: s.macroName(k), tag: 'macro', type: 'control', cat: 'Macro', sum: `${Math.round(s.getP(`macro${k + 1}`) * 100)} %`,
                 sumPs: s.byName[`macro${k + 1}`] ? [{ d: s.byName[`macro${k + 1}`], label: '' }] : null,
                 moves: targets.join(', '), goes, dim: !name && !targets.length });
    });
    return out;
  });
  const inScope = $derived(rows.filter((r) => (r.key === 'wander' ? scope === 'macro' : SCOPE[scope].includes(r.tag))));
  // the sound's modulators as a rack: the instrument's own and the eight of the sound (envelopes, LFOs, step
  // sequencers, the note's envelope and LFO) are always there, switched off while they move nothing; a controller is a
  // row only while it moves something (a setting's "mod" button puts one to work), unless a search asks for it
  const idle = $derived((s.modsGen, s.values, inScope.filter((r) => r.kind === 'mod' && r.ctl && !modInUse(r))));
  const placeOptions = $derived([{ value: '', label: 'None' }, ...modRows().filter((m) => m.key.startsWith('mod')).map((m) => ({ value: m.key, label: m.label.replace(/^Global /, '').replace(/^env/, 'Env').replace(/^Step seq/, 'Seq') }))]);
  // the search: every word of the query in the row's name, tag, type, its settings' names, its summary or what it moves
  const text = (r) => [r.title, r.tag, r.type, r.sum, r.moves, r.words ?? '', ...(r.ps ?? []).map(({ d, label }) => `${label} ${human(d.name)}`)].join(' ').toLowerCase();
  let sort = $state(null); // {id, dir}: a head clicked; null: the order of the signal
  const ORDER = { event: -1, source: 0, transform: 1, modulation: 2, macro: 3 };
  const SORT = { cat: (r) => r.cat ?? '', name: (r) => r.title.toLowerCase(), type: (r) => ORDER[r.tag], on: (r) => (isOn(s, r) ? 0 : 1) };
  const shown = $derived.by(() => {
    const words = s.synthQuery.toLowerCase().split(/\s+/).filter(Boolean);
    const out = inScope.filter((r) => !r.fx && (words.length || !idle.includes(r)) && (!words.length || words.every((w) => text(r).includes(w))));
    if (!sort) return out;
    const f = SORT[sort.id];
    return out.map((r, i) => [r, i]).sort(([a, i], [b, j]) => (f(a) < f(b) ? -1 : f(a) > f(b) ? 1 : 0) * sort.dir || i - j).map(([r]) => r);
  });
  // the search finds settings too: each one whose module, name or role has every word, set right here (a dozen at most)
  const HITS = 12;
  const hits = $derived.by(() => {
    const words = s.synthQuery.toLowerCase().split(/\s+/).filter(Boolean);
    if (!words.length) return [];
    const out = [];
    for (const r of inScope) {
      if (r.kind !== 'stage' || !r.ps) continue;
      for (const { d, label } of r.ps) {
        const t = `${r.title} ${label} ${human(d.name)} ${d.name} ${d.role ?? ''}`.toLowerCase();
        if (words.every((w) => t.includes(w))) out.push({ r, d, label });
      }
    }
    return out;
  });
  // the live bars of the Modulation tab: a row's source by its index in the route sources (session.srcNow); drawn
  // only for a modulator that is on (an idle one does not move anything worth watching, and costs nothing)
  const srcLabels = $derived(s.byName.route1_source?.labels ?? []);
  const srcIndex = (r) => srcLabels.indexOf(r.kind === 'macro' ? `macro${r.k + 1}` : r.src ?? '');
  // the rows the panel's arrows step through: those of the table as it is shown
  $effect(() => { s.tableRows = shown.map((r) => ({ kind: r.kind, key: r.key })); });
  const listed = $derived(inScope.filter((r) => !r.fx && !idle.includes(r))); // the effects are in the chain (EffectChain), not in the table
  const foot = $derived(`${shown.length === listed.length ? listed.length : `${shown.length} of ${listed.length}`} modules · ${listed.filter((r) => isOn(s, r)).length} on`);
  const columns = $derived([{ id: 'type', label: '', w: '44px', sort: true, title: 'Type' }, { id: 'name', label: 'Name', w: '19%', sort: true },
                   ...(scope === 'mod' ? [{ id: 'cat', label: 'From', w: '11%', sort: true, title: 'Where it comes from: the instrument, the whole sound, a controller or a macro' }] : []),
                   { id: 'on', label: 'On', w: '58px', sort: true },
                   ...(scope === 'mod' ? [{ id: 'now', label: 'Now', w: '72px', title: 'What it gives now, while the sound plays' }] : []),
                   { id: 'sum', label: scope === 'macro' ? 'Value' : 'Summary', cls: 'sum' },
                   ...(scope === 'mod' || scope === 'macro' ? [{ id: 'moves', label: 'Moves', w: '22%', cls: 'sum' }] : [])]);
</script>

<div class="finder">
  <label class="search">
    <Icon name="search" size={14} />
    <input type="search" placeholder="Search" bind:value={s.synthQuery} aria-label="Search modules and settings" spellcheck="false" />
    {#if s.synthQuery}<button class="iconbtn" onclick={() => (s.synthQuery = '')} aria-label="Clear the search" title="Clear"><Icon name="close" size={11} /></button>{/if}
  </label>
  <span class="tools">
    <button class="tool" onclick={init} title="A new sound on this instrument: every setting at its default"><Icon name="init" size={13} /> Init</button>
    <button class="tool" onclick={s.randomize} title="Throw every setting of the instrument somewhere else (Undo brings the sound back)"><Icon name="dice" size={13} /> Randomize</button>
  </span>
</div>
{#if hits.length}
  <section class="hits" aria-label="Settings found">
    <h4>Settings <span class="muted">{hits.length > HITS ? `${HITS} of ${hits.length}` : hits.length}</span></h4>
    {#each hits.slice(0, HITS) as h (h.d.id)}
      <div class="hit"><button class="hmod" onclick={() => s.openPanel('stage', h.r.key)} title="Open {h.r.title}">{h.r.title}</button><Param d={h.d} label={h.label} /></div>
    {/each}
  </section>
{/if}
<DataTable label="Modules of the sound" {columns} rows={shown} selected={s.panel?.id ?? null} onopen={(r) => s.openPanel(r.kind, r.key)}
           empty="Nothing matches." bind:sort {foot}>
  {#snippet cell(r, c)}
    {#if c.id === 'name' && r.place !== undefined}
      <span class="mplace"><span class="num mono">{r.place + 1}</span>
        <Select value={r.none ? '' : r.key} options={placeOptions} label="Modulator in place {r.place + 1}" onchange={(v) => setModPlace(r.place, v)} /></span>
    {:else if c.id === 'name'}<span class="strong">{r.title}</span>
    {:else if r.none}{#if c.id === 'type'}<span class="ticon cls-modulation ghost" aria-hidden="true"><Icon name="modsrc" size={14} /></span>
      {:else if c.id === 'sum'}<span class="muted">empty: choose a modulator</span>{/if}
    {:else if c.id === 'type'}<span class="ticon cls-{r.tag}" title="{r.tag} · {r.type}" aria-label={r.tag}><Icon name={iconOf(r)} size={14} /></span>
    {:else if c.id === 'on'}
      {#if locked(s, r) && isOn(s, r)}<span class="lock" title="always on"><Icon name="lock" size={13} /></span>
      {:else}<Switch on={isOn(s, r)} disabled={locked(s, r)} onchange={() => toggle(s, r)} name="{r.title} on/off"
                     title={locked(s, r) ? 'moves nothing yet: open it to give it something to move' : isOn(s, r) ? 'on' : 'off'} />{/if}
    {:else if c.id === 'cat'}<span class="muted">{r.cat}</span>
    {:else if c.id === 'now'}
      {@const i = srcIndex(r)}
      {#if i > 0 && isOn(s, r)}{@const v = s.srcNow[i] ?? 0}{@const bi = /^(mlfo|slip)/.test(srcLabels[i])}
        <span class="now" class:bi title="now {bi ? v.toFixed(2) : Math.round(v * 100) + ' %'}" aria-hidden="true">
          <span class="fill" style={bi ? `left:${50 + Math.min(0, v) * 50}%; width:${Math.abs(v) * 50}%` : `left:0; width:${Math.max(0, Math.min(1, v)) * 100}%`}></span></span>{/if}
    {:else if c.id === 'sum' && r.kind === 'macro'}
      {@const d = s.byName[`macro${r.k + 1}`]}{@const v = s.getP(`macro${r.k + 1}`)}
      {#if d}<span class="mslider"><input type="range" min="0" max="1" step="0.001" value={v} style="--p:{v * 100}%" aria-label="{r.title}"
             use:precise={{ value: () => s.getP(`macro${r.k + 1}`), set: (n) => s.setValue(d, n) }}
             ondblclick={() => s.setValue(d, s.baseline[d.id] ?? d.def)} title="drag it · double-click: back to the sound's value" />
        <span class="mono">{Math.round(v * 100)} %</span></span>{/if}
    {:else if c.id === 'sum'}
      {#if r.sumPs?.length && (isOn(s, r) || r.kind === 'macro')}<span class="sums">{#each r.sumPs as p, i (p.d.id)}{#if i}<span class="dot" aria-hidden="true">·</span>{/if}<Scrub d={p.d} label={p.label} />{/each}</span>
      {:else}<span class:off={!isOn(s, r)}>{isOn(s, r) || r.kind !== 'stage' ? r.sum : 'off'}</span>{/if}
    {:else if c.id === 'moves' && r.goes?.length}<span class="goes">{#each r.goes as g (g.id)}<button class="go" onclick={() => s.openPanel('stage', g.id)}
        title="Open {g.label}: {g.what.join(', ')}" aria-label="Open {g.label} ({g.what.join(', ')})"><Icon name={g.icon} size={12} />{g.label}{#if g.what.length > 1}<span class="n">{g.what.length}</span>{/if}</button>{/each}</span>
    {:else}{r.moves}{/if}
  {/snippet}
</DataTable>

<style>
  .mplace { display: flex; align-items: center; gap: 8px; min-width: 0; }
  .mplace :global(.select) { flex: 1; min-width: 0; max-width: 200px; }
  .mplace .num { color: var(--muted); font-size: 11px; width: 14px; }
  .ghost { opacity: .4; }
  .goes { display: flex; flex-wrap: wrap; gap: 4px; }
  .go { display: inline-flex; align-items: center; gap: 4px; height: 20px; padding: 0 7px; border: 1px solid var(--line); border-radius: 10px;
    color: var(--muted); font-size: 11px; white-space: nowrap; }
  .go:hover, .go:focus-visible { color: var(--text); border-color: var(--muted); outline: none; }
  .go .n { font-size: 10px; opacity: .7; }
  .mslider { display: flex; align-items: center; gap: 10px; }
  .mslider input { flex: 1; min-width: 80px; max-width: 260px; }
  .mslider .mono { width: 3.5em; text-align: right; font-size: 12px; }
  .now { position: relative; display: block; width: 56px; height: 6px; border-radius: 3px; background: var(--track); overflow: hidden; }
  .now .fill { position: absolute; top: 0; bottom: 0; background: var(--accent); border-radius: 3px; transition: width 40ms linear, left 40ms linear; }
  .now.bi::after { content: ''; position: absolute; left: 50%; top: 0; bottom: 0; width: 1px; background: var(--muted); }
  .hits { margin: 0 0 14px; padding: 8px 10px; border: 1px solid var(--line); border-radius: 7px; background: var(--surface); }
  .hits h4 { margin: 0 0 6px; font-size: 10.5px; font-weight: 600; letter-spacing: .06em; text-transform: uppercase; color: var(--muted); }
  .hit { display: grid; grid-template-columns: 9em minmax(0, 1fr); align-items: center; gap: 10px; }
  .hmod { text-align: left; color: var(--muted); font-size: 11.5px; white-space: nowrap; overflow: hidden; text-overflow: ellipsis; }
  .hmod:hover { color: var(--accent); }
</style>
