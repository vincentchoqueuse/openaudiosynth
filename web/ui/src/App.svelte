<!-- App.svelte — web prototype of the synth, put together from its parts: the sound library on the left (Sidebar);
     the top bar (Menu, the three views, the preset; level, volume and the sequencer's play); the view open:
     Sequence (the clip and its code), Synth (the sound's modules, graph, code and record) or Analyse (its waveform, spectrum and RMS level), each under its title; the Live player along the bottom (the macros to play and the keyboard), folded or shown as one. State and actions live in
     lib/session.svelte.js and lib/sequence.svelte.js; the page takes the color of the instrument playing. Space
     plays / stops the clip; Cmd+Z / Shift+Cmd+Z undo / redo; ? opens the shortcuts. -->
<script>
  import Card from './lib/Card.svelte';
  import { session as s } from './lib/session.svelte.js';
  import { keyIsForControl } from './lib/keys.js';
  import Splash from './lib/Splash.svelte';
  import Sidebar from './lib/Sidebar.svelte';
  import TopBar from './lib/TopBar.svelte';
  import ViewTitle from './lib/ViewTitle.svelte';
  import { urlParams, showSound } from './lib/urlparams.js';
  import ClipTab from './lib/ClipTab.svelte';
  import SynthTab from './lib/SynthTab.svelte';
  import { remembered, remember } from './lib/prefs.js';
  import { sequence } from './lib/sequence.svelte.js';
  import { history } from './lib/history.svelte.js';
  import Keyboard from './lib/Keyboard.svelte';
  import Select from './lib/Select.svelte';
  import ContextMenu from './lib/ContextMenu.svelte';
  import { audition, PHRASES } from './lib/audition.svelte.js';
  import Icon from './lib/Icon.svelte';
  import SaveDialog from './lib/SaveDialog.svelte';
  import SettingsDialog from './lib/SettingsDialog.svelte';
  import ShortcutsDialog from './lib/ShortcutsDialog.svelte';
  import ShareDialog from './lib/ShareDialog.svelte';
  import Analyse from './lib/Analyse.svelte';
  import { startMeter } from './lib/meter.js';

  // the three main views (kept in the browser)
  const ALL_VIEWS = [{ id: 'clip', label: 'Sequence', icon: 'sequence' }, { id: 'synth', label: 'Synth', icon: 'synth' }, { id: 'analyse', label: 'Analyse', icon: 'analyse' }];
  // a phone plays: the clip, the macros and the keyboard only (no editing views)
  // the Synth view's one path: instrument / sound / the item open in the panel; a step back up is a click on it
  const synthCrumbs = $derived([{ label: s.engine?.name ?? '' }, { label: s.label, onclick: s.closePanel },
    ...(s.panelTitle ? [{ label: s.panelTitle }] : [])]);
  const VIEWS = $derived(s.phone ? ALL_VIEWS.slice(0, 1) : ALL_VIEWS);
  let main = $state(urlParams.view ?? remembered('synth.main', 'clip')); // ?view= in the address first
  $effect(() => { if (!VIEWS.some((v) => v.id === main)) main = 'clip'; });
  $effect(() => remember('synth.main', main));
  let live = $state(remembered('synth.player', true)); // the Live player at the bottom shown (or folded to its bar)
  $effect(() => remember('synth.player', live));
  $effect(() => (s.started ? startMeter(s) : undefined)); // the top bar's Out meter, whatever the view
  $effect(() => { if (s.started) showSound(s.current ? s.title : null); }); // the address names the sound playing
  const lit = $derived(new Set([...s.held, ...sequence.sounding])); // played on the keys, or by the clip
  // text on the accent: dark on a light accent (the drone's pale blue), white on a dark one
  const onAccent = $derived.by(() => {
    const h = /^#?([0-9a-f]{6})$/i.exec(s.color ?? '');
    if (!h) return '#fff';
    const [r, g, b] = [0, 2, 4].map((i) => parseInt(h[1].slice(i, i + 2), 16) / 255).map((c) => (c <= 0.04 ? c / 12.92 : ((c + 0.055) / 1.055) ** 2.4));
    return 0.2126 * r + 0.7152 * g + 0.0722 * b > 0.4 ? '#0e1013' : '#fff';
  });
  // the synth reads the route sources for the page only while a route moves something (the lanes' dots)
  $effect(() => {
    const on = s.started && s.modulated;
    s.synth.send({ type: 'probe', on });
    if (!on) s.srcNow = [];
  });
  let attached = false; // the sequence comes back from this browser's storage once audio runs
  $effect(() => { if (s.started && !attached) { attached = true; sequence.attach(); history.attach(); } });

  function onKey(e) {
    if (e.key === 'Escape' && (s.saving || s.settingsOpen || s.clipSettingsOpen || s.shortcutsOpen || s.shareOpen)) { s.saving = null; s.settingsOpen = s.clipSettingsOpen = s.shortcutsOpen = s.shareOpen = false; return; }
    if (e.key === '?' && s.started && !keyIsForControl(e)) { e.preventDefault(); s.shortcutsOpen = !s.shortcutsOpen; return; }
    // undo / redo: Cmd/Ctrl+Z, Shift+Cmd/Ctrl+Z or Ctrl+Y; text fields and the code editor keep their own
    const mod = e.metaKey || e.ctrlKey;
    if (s.started && !s.saving && mod && (e.code === 'KeyZ' || e.code === 'KeyY')) {
      const t = e.target, typing = t?.closest?.('.cm-editor') || t?.tagName === 'TEXTAREA' || (t?.tagName === 'INPUT' && !['range', 'checkbox', 'radio', 'button'].includes(t.type));
      if (typing) return;
      e.preventDefault();
      if (e.code === 'KeyY' || e.shiftKey) history.redo(); else history.undo();
      return;
    }
    if (!s.started || s.saving || s.settingsOpen || s.clipSettingsOpen || s.shortcutsOpen || e.code !== 'Space') return;
    if (e.target?.closest?.('.library nav')) { // in the library too, Space plays the clip
      e.preventDefault();
      sequence.toggle();
      return;
    }
    // Space is the transport's everywhere but where it types or ticks (text fields, menus, checkboxes, sliders)
    if (keyIsForControl(e) && e.target?.tagName !== 'BUTTON') return;
    e.preventDefault();
    sequence.toggle();
  }
</script>

<svelte:window onkeydown={onKey} />

{#if !s.started}
  <Splash />
{:else}
  <div class="app" style="--accent:{s.color}; --on-accent:{onAccent}">
    <Sidebar />

    <main>
      <TopBar bind:view={main} views={VIEWS} />
      <div hidden={main !== 'clip'}>{#if !s.phone}<ViewTitle {...ALL_VIEWS[0]} crumbs={[{ label: 'clip' }, { label: s.label }]} />{/if}<ClipTab /></div>
      {#if main === 'synth'}<ViewTitle {...ALL_VIEWS[1]} crumbs={synthCrumbs} /><SynthTab />{/if}
      {#if main === 'analyse'}<ViewTitle {...ALL_VIEWS[2]} crumbs={[{ label: 'analyse' }, { label: s.label }]} /><Analyse />{/if}
    </main>

    <footer class:closed={!live}>
      <!-- the Live player: the keyboard, folded or shown from its bar (remembered). Folded, the page gets its room and
           the computer's keys no longer play; the macros are in the Synth view's Modulation tab. -->
      <div class="dockbar" role="toolbar" aria-label="Live player">
        <button class="docktab" class:on={live} aria-expanded={live} onclick={() => (live = !live)}
                title="{live ? 'Hide' : 'Show'} the Live player (the keyboard)">
          <Icon name={live ? 'down' : 'up'} size={11} />Live player</button>
        <!-- audition: a phrase that replays by itself while the sound is shaped (audition.svelte.js) -->
        <span class="audition">
          <button class="docktab" class:on={audition.on} aria-pressed={audition.on} onclick={audition.toggle} disabled={!s.started}
                  title="Audition: a phrase replays by itself while you shape the sound, and while you step through the library (the clip stops it)">
            <span aria-hidden="true">{audition.on ? '■' : '▶'}</span>Audition</button>
          <Select value={audition.phrase.id} options={PHRASES.map((p) => ({ value: p.id, label: p.label }))} label="What the audition plays" onchange={audition.pick} />
        </span>
      </div>
      <div hidden={!live}>
        <Keyboard synth={s.synth} held={lit} active={live} />
      </div>
    </footer>

    {#if s.toast}<div class="toast {s.toast.kind}" role="status">{s.toast.text}</div>{/if}
    {#if s.saving}<SaveDialog />{/if}
    {#if s.settingsOpen}<SettingsDialog />{/if}
    {#if s.shortcutsOpen}<ShortcutsDialog />{/if}
    {#if s.shareOpen}<ShareDialog />{/if}
    <ContextMenu />
  </div>
{/if}
