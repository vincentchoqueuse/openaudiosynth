<!-- Library.svelte — the sound library, as on the board: instruments first (one per engine, in its color, with
     its number of presets), the presets of the open one below it, after "New sound" (an empty sound on that
     instrument). Above, chips to find sounds by: Favorites (the stars, kept in this browser) and the tags the
     sounds carry (the most used); a chip or the search (names, instruments, descriptions, tags) lists the matching
     presets of every instrument instead. Each preset has its star. With the Audition on, stepping through them is a
     preview. -->
<script>
  import { engineColor, engineRank } from './engines.js';
  import { urlParams } from './urlparams.js';
  import { remembered, remember } from './prefs.js';
  let { patches, current, onpick, nameOf = (p) => p.name, onnew = null, fresh = null } = $props(); // fresh: the instrument of a new sound being edited

  let search = $state(urlParams.q); // ?q= in the address fills it
  let open = $state(null); // engine whose presets are shown
  let chip = $state(null); // 'fav', a tag, or null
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
  // the tags of the library, the most used first (a dozen)
  const tags = $derived.by(() => {
    const n = new Map();
    for (const p of patches) for (const t of p.tags ?? []) n.set(t, (n.get(t) ?? 0) + 1);
    return [...n].sort((a, b) => b[1] - a[1] || a[0].localeCompare(b[0])).slice(0, 14).map(([t]) => t);
  });
  const found = $derived.by(() => {
    const q = search.trim().toLowerCase();
    if (!q && !chip) return null;
    return patches.filter((p) => (!chip || (chip === 'fav' ? favs.has(p.file) : (p.tags ?? []).includes(chip)))
      && (!q || [p.name, p.engine, p.description, ...(p.tags ?? [])].join(' ').toLowerCase().includes(q)));
  });
  // the instrument of the sound playing opens by itself
  $effect(() => {
    const p = patches.find((x) => x.file === current);
    if (p) open = p.engine;
    else if (fresh) open = fresh;
  });
</script>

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
  <input class="search" type="search" placeholder="Search sounds" bind:value={search} aria-label="Search sounds" />
  <div class="chips" role="group" aria-label="Find sounds by">
    <button class="tchip" class:on={chip === 'fav'} aria-pressed={chip === 'fav'} onclick={() => (chip = chip === 'fav' ? null : 'fav')}>★ Favorites</button>
    {#each tags as t (t)}<button class="tchip" class:on={chip === t} aria-pressed={chip === t} onclick={() => (chip = chip === t ? null : t)}>{t}</button>{/each}
  </div>
  <nav aria-label="Sounds">
    {#if found}
      {#each found as p (p.file)}{@render row(p, true)}
      {:else}
        <p class="empty">{chip === 'fav' && !search ? 'No favorite yet: the star on a sound adds it.' : 'No sound matches.'}</p>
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
  .chips { display: flex; flex-wrap: wrap; gap: 4px; margin: -4px 0 10px; }
  .tchip { height: 22px; padding: 0 8px; border: 1px solid var(--line); border-radius: 11px; color: var(--muted); font-size: 11px; }
  .tchip:hover { color: var(--text); border-color: var(--muted); }
  .tchip.on { background: var(--accent); border-color: var(--accent); color: var(--on-accent, #fff); }
  .prow { display: flex; align-items: center; }
  .prow .preset { flex: 1; min-width: 0; }
  .fav { width: 22px; height: 22px; flex: none; color: var(--muted); font-size: 12px; opacity: 0; }
  .prow:hover .fav, .fav:focus-visible, .fav.on { opacity: 1; }
  .fav.on { color: var(--warn); }
</style>
