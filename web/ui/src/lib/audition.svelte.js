// audition.svelte.js — a phrase that replays by itself while a sound is shaped, so every move is heard without
// playing: a note (low, middle, high), a chord or quick repeats, on the clip's tempo. It goes on across sounds, so
// stepping through the library is a preview; the clip and the audition never play together (one stops the other).
import { session as s } from './session.svelte.js';
import { sequence as q } from './sequence.svelte.js';
import { remembered, remember } from './prefs.js';

// notes, how long each sounds and how often it comes, in beats
export const PHRASES = [
  { id: 'note', label: 'Note C3', notes: [48], len: 1.5, every: 2 },
  { id: 'low', label: 'Low C1', notes: [24], len: 1, every: 2 },
  { id: 'high', label: 'High C5', notes: [72], len: 1, every: 2 },
  { id: 'chord', label: 'Chord Cm7', notes: [48, 51, 55, 58], len: 3, every: 4 },
  { id: 'pluck', label: 'Repeats 1/8', notes: [48], len: 0.2, every: 0.5 },
  { id: 'long', label: 'Long note', notes: [48], len: 7, every: 8 },
];

class Audition {
  on = $state(false);
  phrase = $state(PHRASES.find((p) => p.id === remembered('synth.audition', 'note')) ?? PHRASES[0]);
  #timer = 0;
  #sounding = [];

  #release() { for (const n of this.#sounding) s.synth.noteOff(n); this.#sounding = []; }
  #play = () => {
    const p = this.phrase, beat = 60000 / Math.max(20, q.bpm || 120);
    this.#release();
    for (const n of p.notes) s.synth.noteOn(n, 100);
    this.#sounding = [...p.notes];
    const notes = this.#sounding;
    setTimeout(() => { if (this.#sounding === notes) this.#release(); }, p.len * beat);
    this.#timer = setTimeout(this.#play, p.every * beat);
  };
  start() {
    if (!s.started) return;
    q.playing && q.stop();
    this.on = true;
    clearTimeout(this.#timer);
    this.#play();
  }
  stop() { this.on = false; clearTimeout(this.#timer); this.#release(); }
  toggle = () => (this.on ? this.stop() : this.start());
  pick = (id) => {
    this.phrase = PHRASES.find((p) => p.id === id) ?? PHRASES[0];
    remember('synth.audition', this.phrase.id);
    if (this.on) this.start();
  };
}
export const audition = new Audition();
s.auditionStop = () => audition.on && audition.stop(); // the clip starting stops it (sequence.svelte.js)
