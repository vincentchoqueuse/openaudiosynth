<!-- Library.svelte — the sound library, as a sound browser: a search (names, instruments, descriptions, tags) and a
     filter button beside it, then the instruments (one per engine, in its color, with its number of presets), the
     presets of the open one below it after "New sound" (an empty sound on that instrument). The filter menu picks
     instruments (any of them) and tags (all of them), the tags by family (shape, tone, register, kind), the
     favorites first (the stars, kept in this browser); the filters on show as pills under the search, each with its
     ×, and the button counts them. With a search or a filter on, the matching presets of every instrument are listed
     flat, each with its instrument; with none, the tree is back. Each preset has its star. With the Audition on,
     stepping through them is a preview. -->
<script>
  import { engineColor, engineRank } from './engines.js';
  import { urlParams } from './urlparams.js';
  import { remembered, remember } from './prefs.js';
  import Icon from './Icon.svelte';
  let { patches, current, onpick, nameOf = (p) => p.name, onnew = null, fresh = null } = $props(); // fresh: the instrument of a new sound being edited

  let search = $state(urlParams.q); // ?q= in the address fills it
  let open = $state(null); // engine whose presets are shown
  let engines = $state([]); // the instruments picked in the filter (any of them)
  let tags = $state([]); // the tags picked (all of them); 'fav' = the favorites
  let menu = $state(false), box = $state();
  let favs = $state(new Set([remembered('synth.favorites', [])].flat().filter((x) => typeof x === 'string')));
  const star = (p) => {
    const f = new Set(favs);
    f.has(p.file) ? f.delete(p.file) : f.add(p.file);
    favs = f;
    remember('synth.favorites', [...f]);
  };

  const instruments = $derived.by(() => {
    const m = new Map();
    for (const p of patches) {
      if (!m.has(p.engine)) m.set(p.engine, []);
      m.get(p.engine).push(p);
    }
    return [...m].sort((a, b) => engineRank(a[0]) - engineRank(b[0]) || a[0].localeCompare(b[0]));
  });
  // the tags of the library by family (what tools/autotag.py measures first, then the words of the sounds), each with
  // how many sounds carry it
  const FAMILY = [['Shape', ['percussive', 'pluck', 'slow-attack', 'sustained', 'long-release', 'evolving']],
    ['Tone', ['bright', 'dark', 'warm', 'cold', 'noisy', 'aggressive']], ['Register', ['bass', 'high']]];
  const families = $derived.by(() => {
    const n = new Map();
    for (const p of patches) for (const t of p.tags ?? []) n.set(t, (n.get(t) ?? 0) + 1);
    const known = new Set(FAMILY.flatMap(([, ts]) => ts));
    const kind = [...n.keys()].filter((t) => !known.has(t)).sort((a, b) => n.get(b) - n.get(a) || a.localeCompare(b));
    return [...FAMILY, ['Kind', kind]].map(([label, ts]) => [label, ts.filter((t) => n.has(t)).map((t) => [t, n.get(t)])]).filter(([, ts]) => ts.length);
  });
  const toggle = (list, x) => (list.includes(x) ? list.filter((y) => y !== x) : [...list, x]);
  const active = $derived(engines.length + tags.length);
  const clear = () => { engines = []; tags = []; };

  const found = $derived.by(() => {
    const q = search.trim().toLowerCase();
    if (!q && !active) return null;
    return patches.filter((p) => (!engines.length || engines.includes(p.engine))
      && tags.every((t) => (t === 'fav' ? favs.has(p.file) : (p.tags ?? []).includes(t)))
      && (!q || [p.name, p.engine, p.description, ...(p.tags ?? [])].join(' ').toLowerCase().includes(q)));
  });
  // the instrument of the sound playing opens by itself
  $effect(() => {
    const p = patches.find((x) => x.file === current);
    if (p) open = p.engine;
    else if (fresh) open = fresh;
  });
</script>

<svelte:window onpointerdown={(e) => { if (menu && !box?.contains(e.target)) menu = false; }} onkeydown={(e) => { if (menu && e.key === 'Escape') menu = false; }} />

{#snippet row(p, flat)}
  <div class="prow" class:active={p.file === current}>
    <button class="preset" class:active={p.file === current} style="--c:{engineColor(p.engine)}" title={p.description} onclick={() => onpick(p)}>
      {#if flat}<span class="dot"></span>{/if}<span class="pname">{nameOf(p)}</span>{#if flat}<span class="peng">{p.engine}</span>{/if}
    </button>
    <button class="fav" class:on={favs.has(p.file)} onclick={() => star(p)} aria-pressed={favs.has(p.file)}
            aria-label="{favs.has(p.file) ? 'Remove from' : 'Add to'} the favorites" title={favs.has(p.file) ? 'In the favorites' : 'Add to the favorites'}>★</button>
  </div>
{/snippet}

<div class="library">
  <div class="find" bind:this={box}>
    <input class="search" type="search" placeholder="Search sounds" bind:value={search} aria-label="Search sounds" />
    <button class="filt" class:on={active > 0} aria-expanded={menu} aria-haspopup="true" onclick={() => (menu = !menu)}
            title="Filter by instrument and tags" aria-label="Filter{active ? ` (${active} on)` : ''}">
      <Icon name="filter" size={14} />{#if active}<span class="n">{active}</span>{/if}</button>
    {#if menu}
      <div class="fmenu" role="dialog" aria-label="Filter the sounds">
        <div class="fhead"><span>Instrument</span>{#if active}<button class="clr" onclick={clear}>Clear</button>{/if}</div>
        <div class="engs">
          {#each instruments as [eng, list] (eng)}
            <label class="eng" style="--c:{engineColor(eng)}"><input type="checkbox" checked={engines.includes(eng)} onchange={() => (engines = toggle(engines, eng))} />
              <span class="bar"></span>{eng}<span class="cnt">{list.length}</span></label>
          {/each}
        </div>
        <div class="fhead"><span>Tags</span></div>
        <div class="tags"><button class="tchip" class:on={tags.includes('fav')} aria-pressed={tags.includes('fav')} onclick={() => (tags = toggle(tags, 'fav'))}>★ Favorites</button></div>
        {#each families as [label, ts] (label)}
          <div class="fam">{label}</div>
          <div class="tags">{#each ts as [t, n] (t)}<button class="tchip" class:on={tags.includes(t)} aria-pressed={tags.includes(t)} onclick={() => (tags = toggle(tags, t))}>{t}<span class="cnt">{n}</span></button>{/each}</div>
        {/each}
      </div>
    {/if}
  </div>
  {#if active}
    <div class="pills" role="group" aria-label="Filters on">
      {#each engines as e (e)}<button class="pill" style="--c:{engineColor(e)}" onclick={() => (engines = toggle(engines, e))} aria-label="Remove the filter {e}"><span class="bar"></span>{e}<span class="x">×</span></button>{/each}
      {#each tags as t (t)}<button class="pill" onclick={() => (tags = toggle(tags, t))} aria-label="Remove the filter {t === 'fav' ? 'favorites' : t}">{t === 'fav' ? '★ Favorites' : t}<span class="x">×</span></button>{/each}
      <button class="clr" onclick={clear}>Clear</button>
    </div>
  {/if}
  <nav aria-label="Sounds">
    {#if found}
      {#each found as p (p.file)}{@render row(p, true)}
      {:else}
        <p class="empty">{tags.length === 1 && tags[0] === 'fav' && !engines.length && !search ? 'No favorite yet: the star on a sound adds it.' : 'No sound matches.'}</p>
      {/each}
    {:else}
      {#each instruments as [eng, list] (eng)}
        <button class="inst" class:open={open === eng} style="--c:{engineColor(eng)}" aria-expanded={open === eng}
                onclick={() => (open = open === eng ? null : eng)}>
          <span class="bar"></span><span class="iname">{eng}</span><span class="count">{list.length}</span>
        </button>
        {#if open === eng}
          <div class="presets" style="--c:{engineColor(eng)}">
            {#if onnew}
              <button class="preset new" class:active={fresh === eng} title="An empty sound on this instrument: everything at its default" onclick={() => onnew(eng)}>
                <span class="pname">+ New sound</span>
              </button>
            {/if}
            {#each list as p (p.file)}{@render row(p, false)}{/each}
          </div>
        {/if}
      {/each}
    {/if}
  </nav>
</div>

<style>
  .find { position: relative; display: flex; gap: 6px; margin-bottom: 10px; }
  .find .search { flex: 1; min-width: 0; margin: 0; }
  .filt { flex: none; display: inline-flex; align-items: center; gap: 4px; height: 33px; padding: 0 9px; border: 1px solid var(--line); border-radius: 9px;
    background: var(--surface); color: var(--muted); }
  .filt:hover, .filt[aria-expanded='true'] { color: var(--text); border-color: var(--muted); }
  .filt.on { color: var(--accent); border-color: var(--accent); }
  .filt .n { font: 10.5px var(--mono); }
  .fmenu { position: absolute; z-index: 30; top: calc(100% + 6px); left: 0; right: 0; max-height: 70vh; overflow-y: auto; padding: 8px 10px 10px;
    background: var(--surface); border: 1px solid var(--line); border-radius: 10px; box-shadow: 0 8px 28px rgba(0, 0, 0, .25); }
  .fhead { display: flex; justify-content: space-between; align-items: center; margin: 4px 0 6px; font: 10.5px var(--mono); letter-spacing: .04em;
    text-transform: uppercase; color: var(--muted); }
  .fam { margin: 8px 0 4px; font-size: 10.5px; color: var(--muted); }
  .engs { display: grid; grid-template-columns: 1fr 1fr; gap: 2px 8px; margin-bottom: 6px; }
  .eng { display: flex; align-items: center; gap: 6px; padding: 3px 2px; font-size: 12px; cursor: pointer; }
  .eng input { margin: 0; accent-color: var(--c); }
  .eng .bar, .pill .bar { width: 3px; height: 12px; border-radius: 2px; background: var(--c); }
  .cnt { margin-left: auto; padding-left: 4px; font: 10px var(--mono); color: var(--muted); }
  .tags { display: flex; flex-wrap: wrap; gap: 4px; }
  .tchip { display: inline-flex; align-items: center; gap: 4px; height: 22px; padding: 0 8px; border: 1px solid var(--line); border-radius: 11px; color: var(--muted); font-size: 11px; }
  .tchip:hover { color: var(--text); border-color: var(--muted); }
  .tchip.on { background: var(--accent); border-color: var(--accent); color: var(--on-accent, #fff); }
  .tchip.on .cnt { color: inherit; opacity: .75; }
  .pills { display: flex; flex-wrap: wrap; align-items: center; gap: 4px; margin: -4px 0 10px; }
  .pill { display: inline-flex; align-items: center; gap: 5px; height: 22px; padding: 0 6px 0 8px; border-radius: 11px; background: var(--faint); color: var(--text); font-size: 11px; }
  .pill .x { color: var(--muted); font-size: 13px; line-height: 1; }
  .pill:hover .x { color: var(--text); }
  .clr { border: 0; background: none; color: var(--muted); font-size: 11px; text-decoration: underline; padding: 0 4px; }
  .clr:hover { color: var(--text); }
  .prow { display: flex; align-items: center; }
  .prow .preset { flex: 1; min-width: 0; }
  .fav { width: 22px; height: 22px; flex: none; color: var(--muted); font-size: 12px; opacity: 0; }
  .prow:hover .fav, .fav:focus-visible, .fav.on { opacity: 1; }
  .fav.on { color: var(--warn); }
</style>
