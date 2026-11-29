<!-- Tabs.svelte — the small underlined tabs of an editor (its own views: Names / Assignments, the instrument /
     Effects…). Every pill of the Synth view has a row of them, even with a single tab. items: [{id, label, dot, icon,
     count}] (dot: a mark after the label, e.g. a modulator that drives something; icon: icons.js; count: how many are
     on in it, after the label). -->
<script>
  import Icon from './Icon.svelte';
  let { items, value, onpick, label = '' } = $props();
</script>

<div class="tabs" role="tablist" aria-label={label}>
  {#each items as it (it.id)}
    <button role="tab" aria-selected={value === it.id} class:on={value === it.id} onclick={() => onpick(it.id)}>{#if it.icon}<Icon name={it.icon} size={13} />{/if}{it.label}{#if it.count !== undefined}<span class="count mono" title="{it.count} on">{it.count}</span>{/if}{#if it.dot}<span class="dot" title="in use"></span>{/if}</button>
  {/each}
</div>

<style>
  button { display: inline-flex; align-items: center; gap: 6px; }
  .count { min-width: 16px; padding: 0 5px; border-radius: 8px; background: var(--faint); color: var(--muted); font-size: 10.5px; line-height: 16px; text-align: center; }
  button.on .count { background: var(--accent-soft); color: var(--accent); }
</style>
