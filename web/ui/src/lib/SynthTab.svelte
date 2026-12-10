<!-- SynthTab.svelte — the Synth view, a record with its tabs: Event (the note's way to the engine: the part's input,
     the note effects (chord, scale, arpeggiator, random) and the voice), Instrument (its modules in one table with a search, every
     module listed on or off: SynthTable, a row opening in the side panel), Effects (the chain, in the order the sound
     goes through it: EffectChain), Modulation (what moves it: envelopes, LFOs, controllers), Macros (the eight, and
     Wander), Graph (its signal path on one line, from the notes to the speakers, only what is on: GraphView), Code (the
     sound's patch file: CodeView) and Info (the sound as fields: SoundGeneral). Configure on a row, or a click on a block of the signal path, opens the module in
     the side panel (SidePanel) with the same two tabs: General (what it is and does, where its signal goes, what it
     moves and what moves it, each setting's help: ModuleGeneral, its About tab) and Settings (a stage's settings, a modulator's
     editor and what it moves, a macro's targets, the sampler's kit). The panel lies over the page, and its arrows
     step through the table's rows as they are shown. -->
<script>
  import { untrack } from 'svelte';
  import KitPanel from './KitPanel.svelte';
  import SoundGeneral from './SoundGeneral.svelte';
  import GraphView from './GraphView.svelte';
  import CodeView from './CodeView.svelte';
  import Tabs from './Tabs.svelte';
  import SidePanel from './SidePanel.svelte';
  import SynthTable from './SynthTable.svelte';
  import EffectChain from './EffectChain.svelte';
  import StagePanel from './StagePanel.svelte';
  import ModulatorPanel from './ModulatorPanel.svelte';
  import MacroPanel from './MacroPanel.svelte';
  import ModuleGeneral from './ModuleGeneral.svelte';
  import { isOn } from './onoff.js';
  import { session as s } from './session.svelte.js';
  import { modRows } from './mods.js';
  import { engineStages, fxStages, eventStages, ROLE } from './stages.js';
  import { human } from './naming.js';
  import * as R from './routes.js';

  // a block of the signal path: it opens in the panel
  const pick = (st) => s.openPanel('stage', st.id);

  const routesOf = (m) => m.kinds.flatMap((kind) => R.keys(kind).map((k) => R.get(s, k))).filter((x) => x.src && x.srcLabel === m.src);
  // what the panel shows: its title, what it is, and for General its fields and settings
  const P = $derived.by(() => {
    const p = s.panel;
    if (!p) return null;
    if (p.kind === 'stage') {
      const eng = engineStages(s), fx = fxStages(s), ev = eventStages(s), all = [...ev, ...eng, ...fx], inEng = eng.some((x) => x.key === p.id);
      const inEv = ev.some((x) => x.key === p.id);
      const row = all.find((x) => x.key === p.id);
      if (!row) return null;
      const name = (id) => all.find((x) => x.key === id)?.title ?? (id === 'engine' ? 'the instrument' : id);
      const from = row.st?.inputs?.split(' ').filter(Boolean).map(name).join(', ');
      const to = all.filter((x) => x.st?.inputs?.split(' ').includes(row.key)).map((x) => x.title).join(', ');
      const by = R.keys('part').map((k) => R.get(s, k)).filter((x) => x.src && row.ps.some(({ d }) => x.dst === d.id + 1))
        .map((x) => `${R.srcName(x.srcLabel)} → ${R.dstName(s, x)}`);
      return { title: row.title, sub: inEng ? `${row.st?.kind === 'mod' ? (/env/i.test(row.title) ? 'envelope' : 'LFO') : (ROLE[row.st?.kind] ?? 'stage').toLowerCase()} · ${s.engine.name}` : inEv ? `${row.key === 'input' ? 'input' : 'note effect'} · event` : 'effect · chain', row, engine: inEng,
               params: row.ps, fields: [['Type', inEv ? 'event' : inEng ? ({ source: 'source', voice: 'event', filter: 'transform', amp: 'transform', mod: 'modulation' })[row.st?.kind] ?? 'source' : 'transform'],
                                        ['Role', ROLE[row.st?.kind] ?? (inEng ? 'stage' : inEv ? 'note' : 'effect')],
                                        ['State', isOn(s, { kind: 'stage', st: row.st }) ? 'on' : 'off'], ...(from ? [['From', from]] : []), ...(to ? [['To', to]] : []),
                                        ['Modulated by', by.join(', ') || 'nothing'], ['Settings', String(row.ps.length)]] };
    }
    if (p.kind === 'mod') {
      const m = modRows().find((x) => x.key === p.id);
      if (!m) return null;
      const moves = routesOf(m).map((x) => `${R.dstName(s, x)} ${R.inUnits(s, x)}`);
      const params = m.prefix ? s.shared.filter((d) => d.name.startsWith(m.prefix)).filter((d) => !/\d+$/.test(d.name.slice(m.prefix.length)))
                                 .map((d) => ({ d, label: human(d.name.slice(m.prefix.length)) }))
                    : m.key === 'wander' ? [{ d: s.byName.wander, label: 'Amount' }, { d: s.byName.wander_rate, label: 'Rate' }] : [];
      return { title: m.label, sub: `${m.type.toLowerCase()} · ${m.kinds.map((k) => (k === 'part' ? 'whole sound' : 'each note')).join(' and ')}`,
               m, row: m, wide: !m.ctl && m.key !== 'wander' && m.key !== 'slip', params,
               fields: [['Type', 'modulation'], ['Kind', m.type], ['Scope', m.kinds.map((k) => (k === 'part' ? 'the whole sound' : 'each note')).join(' and ')],
                        ['State', isOn(s, { ...m, kind: 'mod' }) ? 'on' : 'off'], ['Moves', moves.join(', ') || 'nothing yet']] };
    }
    if (p.kind === 'macro') {
      const k = +p.id.slice(1);
      const t = s.macroMaps.filter((r) => r.macro === k && r.dst).map((r) => human(r.dst.name));
      return { title: s.macroName(k), sub: `macro · ${k + 1} of 8`, k, row: {}, wide: true, params: [],
               fields: [['Type', 'macro'], ['Value', `${Math.round(s.getP(`macro${k + 1}`) * 100)} %`], ['MIDI CC', String(Math.round(s.getP(`macro${k + 1}_cc`)) || 'none')],
                        ['State', t.length ? 'on' : 'off'], ['Moves', t.join(', ') || 'nothing yet']] };
    }
    if (p.kind === 'kit' && p.id === 'kit') return { title: 'Kit', sub: 'kit · sampler', row: {}, wide: true, params: [],
                                   fields: [['Type', 'source'], ['Kit', s.kitName || 'dropped files'], ['Samples', String(s.kit?.entries?.length ?? 0)]] };
    if (p.kind === 'kit') { // one of the 16 samplers
      const k = +p.id.slice(3), e = s.kit?.entries?.[k];
      const params = ['zone', 'key_low', 'key_high', 'tune', 'start', 'end', 'reverse', 'loop', 'decay', 'level', 'pan', 'cutoff', 'choke']
        .map((n) => s.byName[`pad${k + 1}_${n}`]).filter(Boolean).map((d) => ({ d, label: human(d.name.replace(/^pad\d+_/, '')) }));
      return { title: `Sampler ${k + 1}`, sub: `sampler · ${e?.name ?? 'empty'}`, row: {}, pad: k, params,
               fields: [['Type', 'source'], ['Sample', e ? `${e.name}, ${(e.frames / 48000).toFixed(2)} s` : 'none']] };
    }
    return null;
  });
  $effect(() => { s.panelTitle = P?.title ?? ''; });
  $effect(() => { if (s.panel && !P) s.closePanel(); }); // its item is gone (another instrument, an effect taken out)
  // another instrument: what the panel showed belongs to the one before, it closes
  let lastEngine = null;
  $effect(() => {
    const e = s.engine?.name ?? null;
    if (lastEngine !== null && e !== lastEngine) untrack(() => s.closePanel());
    lastEngine = e;
  });
  const step = (d) => {
    const i = s.tableRows.findIndex((r) => r.key === s.panel?.id), r = i >= 0 ? s.tableRows[i + d] : null;
    return r ? () => s.openPanel(r.kind, r.key) : null;
  };
  // each tab with its icon, and for the first four how many of their modules are on
  const count = $derived.by(() => {
    const eng = engineStages(s), on = (r) => isOn(s, { ...r, kind: 'stage' });
    return {
      event: eventStages(s).filter((r) => r.st?.enable && on(r)).length,
      audio: eng.filter((r) => r.st?.kind !== 'mod' && r.st?.kind !== 'voice' && on(r)).length,
      fx: fxStages(s).filter((r) => s.rack.includes(r.key) && on(r)).length,
      mod: eng.filter((r) => r.st?.kind === 'mod' && on(r)).length
        + modRows().filter((m) => m.key !== 'wander' && isOn(s, { ...m, kind: 'mod' })).length,
      macro: s.macroNames.filter((_, k) => isOn(s, { kind: 'macro', k })).length,
    };
  });
  // the side panel's two tabs: what to set, and what it is (kept from one panel to the next)
  const PANEL_TABS = [{ id: 'params', label: 'Parameters' }, { id: 'about', label: 'About' }];
  let panelTab = $state('params');
  // the macros first: the first thing one wants to move
  const TABS = $derived([{ id: 'macro', label: 'Macros', icon: 'macros', count: count.macro }, { id: 'event', label: 'Event', icon: 'sequence', count: count.event }, { id: 'audio', label: 'Instrument', icon: 'engine', count: count.audio }, { id: 'fx', label: 'Effects', icon: 'effects', count: count.fx },
                         { id: 'mod', label: 'Modulation', icon: 'modulation', count: count.mod },
                         { id: 'graph', label: 'Graph', icon: 'link' }, { id: 'code', label: 'Code', icon: 'code' }, { id: 'general', label: 'Info', icon: 'summary' }]);
</script>

<Tabs items={TABS} value={s.synthTab} onpick={(id) => (s.synthTab = id)} label="Sound" />
{#if s.synthTab === 'general'}<SoundGeneral />
{:else if s.synthTab === 'graph'}<div class="graph"><GraphView onpick={pick} /></div>
{:else if s.synthTab === 'code'}<CodeView doc="sound" />
{:else if s.synthTab === 'fx'}<p class="note muted">In the order the sound goes through them</p><EffectChain />
{:else if s.synthTab === 'mod' || s.synthTab === 'macro' || s.synthTab === 'event'}<SynthTable scope={s.synthTab} />
{:else}<SynthTable scope="audio" />{/if}

{#if P}
  <SidePanel title={P.title} sub={P.sub} wide={P.wide} onclose={s.closePanel} onprev={step(-1)} onnext={step(1)}
             onback={s.panelBack.length ? s.panelReturn : null} backTo={s.panelBack.at(-1)?.title ?? ''}>
    {#snippet tabs()}<Tabs items={PANEL_TABS} value={panelTab} onpick={(id) => (panelTab = id)} label="Panel" />{/snippet}
    {#key s.panel.kind + s.panel.id}
      {#if panelTab === 'about'}<ModuleGeneral kind={s.panel.kind} row={P.row} params={P.params} fields={P.fields} />
      {:else if s.panel.kind === 'stage'}<StagePanel row={P.row} engine={P.engine} />
      {:else if s.panel.kind === 'mod'}<ModulatorPanel m={P.m} />
      {:else if s.panel.kind === 'kit'}<KitPanel pad={P.pad ?? null} params={P.params} />
      {:else}<MacroPanel k={P.k} />{/if}
    {/key}
  </SidePanel>
{/if}

<style>
  .graph { padding: 8px 0; }
  .note { margin: 4px 0 10px; font-size: 11.5px; }
</style>
