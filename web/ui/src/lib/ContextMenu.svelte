<!-- ContextMenu.svelte — the menu a right-click opens on a setting (paramMenu.js), at the pointer, in the look of
     every menu of the page (Menu.svelte): items {label, run, disabled?, color?: a dot before it}, headings {heading} and separators ('-').
     Closed by a choice, a click outside, Escape or a scroll; kept inside the window. -->
<script>
  import { session as s } from './session.svelte.js';
  let box = $state(), x = $state(0), y = $state(0);
  const m = $derived(s.ctxMenu);
  // at the pointer, moved back in when it would leave the window
  $effect(() => {
    if (!m || !box) return;
    const r = box.getBoundingClientRect();
    x = Math.max(8, Math.min(m.x, innerWidth - r.width - 8));
    y = Math.max(8, Math.min(m.y, innerHeight - r.height - 8));
    box.querySelector('[role=menuitem]:not(:disabled)')?.focus({ preventScroll: true });
  });
  const close = () => (s.ctxMenu = null);
  function choose(it) { close(); it.run?.(); }
  function nav(e) {
    if (e.key === 'Escape') { e.stopPropagation(); close(); return; }
    if (e.key !== 'ArrowDown' && e.key !== 'ArrowUp') return;
    e.preventDefault();
    const all = [...box.querySelectorAll('[role=menuitem]:not(:disabled)')], i = all.indexOf(document.activeElement);
    all[(i + (e.key === 'ArrowDown' ? 1 : all.length - 1)) % all.length]?.focus();
  }
</script>

<svelte:window onpointerdown={(e) => { if (m && !box?.contains(e.target)) close(); }} onscroll={() => m && close()} onblur={() => m && close()} />

{#if m}
  <div class="menu ctx" role="menu" aria-label={m.title} bind:this={box} style="left:{x}px; top:{y}px" tabindex="-1" onkeydown={nav}>
    {#if m.title}<div class="heading">{m.title}</div>{/if}
    {#each m.items as it}
      {#if it === '-'}<hr />
      {:else if it.heading}<div class="heading">{it.heading}</div>
      {:else}<button role="menuitem" disabled={it.disabled} onclick={() => choose(it)}>{#if it.color}<span class="sw" style="background:{it.color}"></span>{/if}{it.label}</button>{/if}
    {/each}
  </div>
{/if}

<style>
  .ctx { position: fixed; z-index: 40; min-width: 220px; max-height: 80vh; overflow-y: auto; display: grid; padding: 5px;
    background: var(--surface); border: 1px solid var(--line); border-radius: 10px; box-shadow: 0 8px 28px rgba(0, 0, 0, .25); }
  .ctx button { display: flex; align-items: center; text-align: left; padding: 6px 10px; border: 0; border-radius: 6px;
    background: none; font-size: 12.5px; color: var(--text); white-space: nowrap; }
  .ctx button:hover:not(:disabled), .ctx button:focus-visible { background: var(--faint); outline: none; }
  .ctx button:disabled { color: var(--muted); opacity: .6; }
  .ctx .sw { width: 8px; height: 8px; border-radius: 50%; margin-right: 8px; flex: none; }
  .ctx hr { border: 0; border-top: 1px solid var(--line); margin: 4px 2px; }
  .ctx .heading { padding: 7px 10px 3px; font: 10.5px var(--mono); letter-spacing: .04em; text-transform: uppercase; color: var(--muted); }
</style>
