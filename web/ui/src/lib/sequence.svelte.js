// sequence.svelte.js — the sequence played with the current sound, a MIDI clip: notes {pitch, start, length,
// velocity} in beats over a length that is the loop (played once when the loop is off), shared by the transport
// (play, tempo, loop, position) and the Sequence tab (piano roll); the JSON tab edits the same clip (docText /
// fromDoc in seqExport.js). Saved clips stay in this browser. It plays through the worklet's sample-accurate
// player (w_notes), edits take over in place, and it keeps playing whatever the page shows.
import { untrack } from 'svelte';
import { session } from './session.svelte.js';
import { scaleRows, buildSong, docText, fromDoc, fromCells, toDoc, acidLine } from './seqExport.js';
import { toMidi, fromMidi } from './midifile.js';
import { renderOffline, encodeWav } from './wavExport.js';
import { dumps } from './patchjson.js';

const KEY = 'synth.sequence.v2', OLD_KEY = 'synth.sequencer.v1';
export const LOOPS = [1, 2, 4, 8, 16];
let nid = 1; // note ids for the interface (not part of the clip)
const withIds = (notes) => notes.map((n) => ({ ...n, id: nid++ }));

class Sequence {
  name = $state('');
  bpm = $state(96);
  length = $state(8); // beats: the clip, and its loop
  loop = $state(true);
  grid = $state(0.25); // snap of the piano roll, in beats (with free: the step of the arrows and of a drawn note)
  free = $state(false); // grid off: notes placed anywhere (Shift snaps to the grid)
  root = $state(4);
  scale = $state('minor');
  octave = $state(3); // where the piano roll opens and random notes are drawn
  notes = $state([]); // {id, pitch, start, length, velocity}
  pedal = $state([]); // the sustain pedal held down: {start, length} in beats (from a MIDI file or the JSON tab)
  saved = $state({}); // name -> clip (document form), in this browser
  loops = $state(4); // times it plays in an exported song
  beat = $state(-1); // the playhead, in beats from the clip's start (-1: stopped)
  message = $state('');
  // the piano roll's clipboard ({notes: starts relative to the first, span: beats}), kept across sounds and clips,
  // and its insertion point (beats, -1: none), where a paste lands
  clipboard = $state(null);
  cursor = $state(-1);
  loads = $state(0); // counts the clips loaded (a sound's, a saved one, the JSON tab's): the roll then shows their notes

  tempo = $derived(Math.min(300, Math.max(20, +this.bpm || 120))); // the field may be empty or absurd
  playing = $derived(session.seqPlaying);
  // the playhead as bar . beat . sixteenth (4/4)
  position = $derived.by(() => {
    const b = Math.max(0, this.beat);
    return `${Math.floor(b / 4) + 1}.${Math.floor(b % 4) + 1}.${Math.floor((b % 1) * 4) + 1}`;
  });

  // the pitches the clip plays now, for the keyboard to light
  sounding = $derived.by(() => {
    if (!this.playing || this.beat < 0) return new Set();
    const b = this.loop && this.length > 0 ? this.beat % this.length : this.beat;
    return new Set(this.notes.filter((n) => b >= n.start && b < n.start + n.length).map((n) => n.pitch));
  });

  #silent = false; // the clip sent last was empty: the player stops by itself, the transport stays on
  #pending = null;
  #ready = false;

  snap() {
    const { name, tempo: bpm, length, loop, grid, free, root, scale } = this;
    return { name, bpm, length, loop, grid, free, root, scale, notes: this.notes.map(({ id, ...n }) => n), pedal: this.pedal };
  }
  take(s) {
    this.bpm = s.bpm; this.length = s.length; this.loop = s.loop; this.grid = s.grid; this.free = !!s.free; this.root = s.root;
    this.scale = s.scale; this.notes = withIds(s.notes); this.pedal = s.pedal ?? [];
  }

  // ---- persistence: the current clip autosaved, named ones on Save; stored data goes through fromDoc ----
  #load(doc) {
    try { this.take(fromDoc(doc)); this.name = typeof doc.name === 'string' && doc.name !== 'untitled' ? doc.name : ''; this.loads++; return true; }
    catch { return false; }
  }
  // an earlier grid sequence ({cells, stepLen, steps, …}) as a clip
  #fromGrid(st) {
    const stepLen = st.stepLen ?? 0.5, steps = st.steps ?? 16;
    return { name: st.name ?? '', bpm: st.bpm ?? 96, length: steps * stepLen, loop: true, grid: '1/16',
      key: `${['C', 'C#', 'D', 'D#', 'E', 'F', 'F#', 'G', 'G#', 'A', 'A#', 'B'][st.root ?? 4]} ${st.scale ?? 'minor'}`,
      notes: fromCells(st.cells, stepLen, steps) };
  }
  // called once by the page: brings the stored clips back (the earlier grid sequences converted), then saves every
  // change, resends while playing, follows the player's position
  attach() {
    let d = null;
    try { d = JSON.parse(localStorage.getItem(KEY)); } catch { /* storage unavailable */ }
    if (!d) { // first time: the grid sequences of before
      let old = {};
      try { old = JSON.parse(localStorage.getItem(OLD_KEY)) ?? {}; } catch { /* none */ }
      const saved = {};
      for (const [n, st] of Object.entries(old.patterns ?? old.saved ?? {})) saved[n] = this.#fromGrid({ ...st, name: n });
      d = { current: old.current ? this.#fromGrid(old.current) : null, saved };
    }
    this.saved = d.saved && typeof d.saved === 'object' ? d.saved : {};
    session.clipHook = { take: (p) => this.fromPatch(p), give: () => this.toPatch(), stop: () => this.playing && this.stop(),
      playing: () => this.playing, play: () => this.play() };
    if (d.current) this.#load(d.current);
    this.#ready = true;
    $effect.root(() => {
      $effect(() => {
        const data = { current: JSON.parse(docText(this.snap())), saved: $state.snapshot(this.saved) };
        if (this.#ready) try { localStorage.setItem(KEY, JSON.stringify(data)); } catch { /* storage unavailable */ }
      });
      // any change of what is played is resent while playing
      $effect(() => { this.tempo; this.length; this.loop; JSON.stringify(this.notes); JSON.stringify(this.pedal); untrack(() => this.changed()); });
      // the clip's tempo is the synth's (LFO and delay sync), also after a new sound re-initialized it
      $effect(() => { session.patchGen; const t = this.tempo; untrack(() => session.setP('tempo', t)); });
    });
    session.synth.on('pos', (p) => {
      if (!this.playing) return;
      if (p.frames < 0) { // played once to its end, or stopped from elsewhere
        if (!this.#silent) this.stop(false);
        return;
      }
      this.beat = ((p.frames / p.sampleRate) * this.tempo) / 60;
    });
  }

  // a sound's demo clip ({name, clip}: clips/<name>.json) into the sequencer
  fromPatch(p) {
    const doc = p?.clip && typeof p.clip === 'object' ? { ...p.clip, name: p.name } : null;
    if (doc && this.#load(doc)) {
      this.message = '';
      // the piano roll opens on the octave of the clip's lowest note
      if (this.notes.length) this.octave = Math.min(5, Math.max(1, Math.floor(Math.min(...this.notes.map((n) => n.pitch)) / 12) - 1));
    }
  }
  // the clip as a demo clip (clips/<name>.json; null when empty)
  toPatch() {
    if (!this.notes.length) return null;
    const { name, ...doc } = toDoc(this.snap());
    return doc;
  }

  pick = (n) => { if (this.saved[n] && this.#load(this.saved[n])) { this.name = n; this.message = ''; } };
  fresh = () => {
    this.notes = [];
    this.name = '';
    this.message = 'New clip: draw notes in the piano roll or write them in the JSON tab, then Save';
  };
  save = () => {
    const n = (this.name || prompt('Name of the clip') || '').trim();
    if (!n) return;
    this.name = n;
    this.saved = { ...this.saved, [n]: JSON.parse(docText(this.snap())) };
    this.message = `Saved "${n}" in this browser`;
  };
  remove = () => {
    if (!this.saved[this.name]) return;
    const { [this.name]: _, ...rest } = this.saved;
    this.saved = rest;
    this.message = `Deleted "${this.name}"`;
    this.name = '';
  };

  // ---- playing ----
  async send() {
    session.setP('tempo', this.tempo);
    this.#silent = !this.notes.length;
    const r = await session.synth.notes(this.notes, this.tempo, this.length, this.loop, this.pedal);
    if (r.length < 0) this.message = r.error;
  }
  changed() { // debounced resend while playing: the loop keeps its position
    if (!this.playing) return;
    clearTimeout(this.#pending);
    this.#pending = setTimeout(() => this.send(), 25);
  }
  play = () => {
    if (!this.notes.length) { session.notify('The clip is empty: draw notes, or pick a sound of the library.'); return; }
    session.auditionStop?.(); session.seqPlaying = true; this.beat = 0; this.send();
  };
  stop = (toPlayer = true) => {
    clearTimeout(this.#pending);
    session.seqPlaying = false;
    this.beat = -1;
    if (toPlayer) session.synth.stop();
  };
  toggle = () => (this.playing ? this.stop() : this.play());

  // ---- editing (the piano roll) ----
  add = (pitch, start, length, velocity = 100) => {
    const n = { id: nid++, pitch, start, length, velocity };
    this.notes = [...this.notes, n];
    return n.id;
  };
  update = (id, patch) => { this.notes = this.notes.map((n) => (n.id === id ? { ...n, ...patch } : n)); };
  delete = (id) => { this.notes = this.notes.filter((n) => n.id !== id); };
  // several notes at once (one change for the history and the player): fn(note) -> its fields to change, or null
  edit = (ids, fn) => {
    this.notes = this.notes.map((n) => { if (!ids.has(n.id)) return n; const c = fn(n); return c ? { ...n, ...c } : n; });
  };
  addMany = (list) => { const added = withIds(list); this.notes = [...this.notes, ...added]; return added.map((n) => n.id); };
  deleteMany = (ids) => { this.notes = this.notes.filter((n) => !ids.has(n.id)); };
  // a note operation (noteOps.js) on the clip: op(notes, ...args) -> the new notes
  apply = (op, ...args) => { this.notes = op(this.notes, ...args); };
  newId = () => nid++;
  clear = () => { this.notes = []; };
  random = () => {
    if (session.engine?.name === 'mono' && Math.round(session.getP('glide_mode')) === 1) { // a bass line with slides: sixteenths, rests, octave jumps, accents
      this.notes = withIds(acidLine(scaleRows(this.root, this.scale, Math.min(this.octave, 2), 1), this.length, Math.min(this.grid, 0.25)));
      return;
    }
    const pool = scaleRows(this.root, this.scale, this.octave, 2), out = [];
    for (let t = 0; t < this.length; t += this.grid) {
      if (Math.random() > 0.3) continue;
      const len = this.grid * (1 + Math.floor(Math.random() * 3));
      out.push({ pitch: pool[Math.floor(Math.random() * pool.length)], start: t, length: Math.min(len, this.length - t),
        velocity: Math.random() < 0.2 ? 120 : 90 });
    }
    this.notes = withIds(out);
  };

  // ---- the JSON form ----
  docText = () => docText(this.snap());
  // applies a typed document; returns '' or what is wrong
  applyText = (text) => {
    try {
      const doc = JSON.parse(text), s = fromDoc(doc);
      this.take(s);
      this.name = s.name;
      this.loads++;
      this.message = 'Applied';
      return '';
    } catch (e) {
      return e.message;
    }
  };

  // ---- MIDI files: the clip to a .mid, a .mid into the clip (its notes, tempo and length; the grid and scale stay) ----
  exportMidi = () => {
    if (!this.notes.length) { this.message = 'Nothing to export: the clip is empty'; return; }
    const name = (this.name || session.currentPatch().name + '_clip').replace(/\W+/g, '_');
    const a = document.createElement('a');
    a.href = URL.createObjectURL(new Blob([toMidi({ ...this.snap(), name })], { type: 'audio/midi' }));
    a.download = name + '.mid';
    a.click();
    this.message = `Exported ${name}.mid (${this.notes.length} notes, ${this.tempo} bpm)`;
  };
  importMidi = async (file) => {
    try {
      const m = fromMidi(await file.arrayBuffer());
      if (!m.notes.length) { this.message = `${file.name}: no note in it`; return false; }
      this.take({ ...this.snap(), bpm: Math.round(m.bpm), length: m.length, loop: true, notes: m.notes, pedal: m.pedal });
      this.name = file.name.replace(/\.midi?$/i, '').replace(/\W+/g, '_');
      this.loads++;
      this.message = `Imported ${file.name}: ${m.notes.length} notes${m.pedal.length ? `, the pedal ${m.pedal.length} times` : ''}, ${m.length / 4} bars at ${Math.round(m.bpm)} bpm`;
      return true;
    } catch (e) { this.message = `${file.name}: ${e.message}`; return false; }
  };

  // ---- export: the clip played once on the current sound, as a WAV file (24 bits, 48 kHz), rendered off line until
  // the sound has died away; an empty clip gives one note (C3 for a beat: a drum hit, a single tone) ----
  exportWav = async () => {
    if (!session.synth?.module) { this.message = 'Start the audio first'; return; }
    const patch = session.currentPatch(), s = this.snap();
    const clip = s.notes.length ? s : { bpm: s.bpm, length: 1, notes: [{ pitch: 48, start: 0, length: 1, velocity: 100 }], pedal: [] };
    const name = (this.name && s.notes.length ? this.name : patch.name).replace(/\W+/g, '_');
    try {
      session.notify(`Rendering ${name}.wav…`);
      const r = await renderOffline(session.synth.module, { patchText: dumps(patch), kit: patch.kit || ['sampler', 'grain'].includes(session.engine?.name) ? session.kitData : null,
        clip, sampleRate: 48000, pause: () => new Promise((res) => setTimeout(res)) });
      const a = document.createElement('a');
      a.href = URL.createObjectURL(new Blob([encodeWav(r.left, r.right, 48000, 24)], { type: 'audio/wav' }));
      a.download = name + '.wav';
      a.click();
      setTimeout(() => URL.revokeObjectURL(a.href), 10000);
      const db = r.peak > 0 ? (20 * Math.log10(r.peak)).toFixed(1) : '-inf';
      session.notify(`Exported ${name}.wav: ${r.seconds.toFixed(1)} s, peak ${db} dBFS${r.cut ? ' (still sounding after 30 s: faded out)' : ''}`);
    } catch (e) { session.notify(`Export: ${e.message}`, 'error'); }
  };

  // ---- export: a song with the current sound inline ----
  exportSong = () => {
    const patch = session.currentPatch(), s = this.snap();
    const song = buildSong({ ...s, name: (this.name || patch.name + '_clip').replace(/\W+/g, '_') }, patch, this.loops);
    if (!song.tracks.length) { this.message = 'Nothing to export: the clip is empty'; return; }
    const a = document.createElement('a');
    a.href = URL.createObjectURL(new Blob([JSON.stringify(song, null, 2) + '\n'], { type: 'application/json' }));
    a.download = song.name + '.json';
    a.click();
    this.message = `Exported ${song.name}.json (songs/ format)`;
  };
}

export const sequence = new Sequence();
if (import.meta.env.DEV) window.sequence = sequence; // console debugging
