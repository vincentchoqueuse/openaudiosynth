<!-- EffectChain.svelte — the effects as a rack of eight places (DataTable), in the order the sound goes through them:
     the effects in use first, then the free places, each already holding a usual effect switched off (FILL: chorus,
     delay, reverb, EQ, drive...); switched on, it takes its place in the chain; its menu puts another effect there
     (off, or as it was). More places when a sound uses more than eight; then the master, the output level, last. Columns:
     the type, the name (a place: its number and a menu, None or an effect not in another place), On (a switch, a lock
     when always on), the summary of its main settings, and for an effect in a place, up / down to move it in the
     chain. A click on a row, or its arrow, opens it in the side panel (its dry / wet first: StagePanel); None takes
     the effect out and the places after it move up (rack.svelte.js). -->
<script>
  import DataTable from './DataTable.svelte';
  import Icon from './Icon.svelte';
  import Select from './Select.svelte';
  import Switch from './Switch.svelte';
  import { session as s } from './session.svelte.js';
  import { fxStages, summaryParams } from './stages.js';
  import Scrub from './Scrub.svelte';
  import { isOn, locked, toggle } from './onoff.js';
  import { rack } from './rack.svelte.js';

  const SLOTS = 8;
  // what a free place holds, switched off, in this order: the usual effects first
  const FILL = ['chorus', 'delay', 'reverb', 'eq', 'drive', 'phaser', 'tape', 'autopan', 'flanger', 'width', 'gain', 'outfilter', 'crush', 'limiter'];
  let chosen = $state({}); // a free place's effect picked in its menu (still off), by place

  const all = $derived(fxStages(s));
  $effect(() => rack.sync());
  const firstUnit = $derived(all.findIndex((r) => s.rack.includes(r.key)));
  const before = $derived(all.filter((r, i) => !s.rack.includes(r.key) && i < firstUnit));
  const after = $derived(all.filter((r, i) => !s.rack.includes(r.key) && i > firstUnit));
  const used = $derived(rack.used());
  const places = $derived(Array.from({ length: Math.max(SLOTS, used.length) }, (_, k) => used[k] ?? ''));
  // each free place's effect, off: the one picked in its menu, or the next usual one not elsewhere
  const filled = $derived.by(() => {
    const taken = new Set(used), out = [];
    for (let k = 0; k < places.length; k++) {
      if (places[k]) { out.push(places[k]); continue; }
      if (chosen[k] === '') { out.push(''); continue; } // None picked: an empty place
      const want = chosen[k] && !taken.has(chosen[k]) && s.rack.includes(chosen[k]) ? chosen[k] : FILL.find((x) => !taken.has(x) && s.rack.includes(x));
      if (want) taken.add(want);
      out.push(want ?? '');
    }
    return out;
  });
  const title = (id) => all.find((r) => r.key === id)?.title ?? id;
  const optionsFor = (id, free) => [{ value: '', label: 'None' },
    ...[...(id ? [id] : []), ...rack.free().filter((x) => x !== id && !(free && filled.includes(x)))].map((x) => ({ value: x, label: title(x) }))];
  // a free place switched on: its effect joins the chain there (after those in use), on
  const turnOn = (r) => { rack.add(r.id); chosen = {}; };
  const stage = (r) => ({ ...r, kind: 'stage', sumPs: summaryParams(s, r, 3, false) });
  const rows = $derived([
    ...before.map(stage),
    ...places.map((id, k) => (id ? { ...stage(all.find((r) => r.key === id)), place: k, id }
      : filled[k] ? { ...stage(all.find((r) => r.key === filled[k])), place: k, id: filled[k], free: true, dim: true } /* there, off */
      : { key: 'place:' + k, place: k, id: '', open: false, dim: true, empty: true })),
    ...after.map(stage),
  ]);

  function pick(k, id) {
    const was = places[k];
    if (!was) { chosen = { ...chosen, [k]: id }; return; } // a free place: another effect there (or None), still off
    if (id === was) return;
    if (!id) rack.remove(was);
    else if (was) rack.replace(was, id);
    else { rack.add(id); s.openPanel('stage', id); }
  }
  // an effect one place earlier or later in the chain
  function move(k, d) {
    const order = [...used], j = k + d;
    if (j < 0 || j >= order.length) return;
    [order[k], order[j]] = [order[j], order[k]];
    s.setRack([...order, ...s.rack.filter((x) => !order.includes(x))]);
  }
  const columns = [{ id: 'type', label: '', w: '44px' }, { id: 'name', label: 'Name', w: '19%' }, { id: 'on', label: 'On', w: '58px' },
                   { id: 'sum', label: 'Summary', cls: 'sum' }, { id: 'order', label: '', w: '64px' }];
</script>

<DataTable label="Effects of the sound" {columns} {rows} selected={s.panel?.id ?? null} onopen={(r) => s.openPanel('stage', r.key)}>
  {#snippet cell(r, c)}
    {#if c.id === 'type'}<span class="ticon cls-transform" class:ghost={r.place !== undefined && !r.id} aria-hidden="true"><Icon name={r.place !== undefined ? 'effects' : 'transform'} size={14} /></span>
    {:else if c.id === 'name'}
      {#if r.place !== undefined}
        <span class="place"><span class="num mono">{r.place + 1}</span>
          <Select value={r.id} options={optionsFor(r.id, r.free)} label="Effect in place {r.place + 1}" onchange={(v) => pick(r.place, v)} /></span>
      {:else}<span class="strong">{r.title}</span>{/if}
    {:else if c.id === 'on'}
      {#if r.st}
        {#if locked(s, r) && isOn(s, r)}<span class="lock" title="always on"><Icon name="lock" size={13} /></span>
        {:else if r.free}<Switch on={false} onchange={() => turnOn(r)} name="{r.title} on/off" title="Switch it on: it plays at this place of the chain" />
        {:else}<Switch on={isOn(s, r)} disabled={locked(s, r)} onchange={() => toggle(s, r)} name="{r.title} on/off" />{/if}
      {/if}
    {:else if c.id === 'sum'}
      {#if !r.st}<span class="muted">empty: choose an effect</span>
      {:else if r.free}<span class="off">off</span>
      {:else if isOn(s, r)}<span class="sums">{#each r.sumPs as p, i (p.d.id)}{#if i}<span class="dot" aria-hidden="true">·</span>{/if}<Scrub d={p.d} label={p.label} />{/each}</span>
      {:else}<span class="off">off</span>{/if}
    {:else if c.id === 'order' && r.id && !r.free}
      <span class="order">
        <button class="iconbtn" onclick={() => move(r.place, -1)} disabled={r.place === 0} aria-label="Earlier in the chain" title="Earlier in the chain"><Icon name="up" size={13} /></button>
        <button class="iconbtn" onclick={() => move(r.place, 1)} disabled={r.place >= used.length - 1} aria-label="Later in the chain" title="Later in the chain"><Icon name="down" size={13} /></button>
      </span>
    {/if}
  {/snippet}
</DataTable>

<style>
  .place { display: flex; align-items: center; gap: 8px; min-width: 0; }
  .place :global(.select) { flex: 1; min-width: 0; max-width: 220px; }
  .num { color: var(--muted); font-size: 11px; width: 12px; }
  .ghost { opacity: .4; }
  .order { display: inline-flex; gap: 2px; }
</style>
