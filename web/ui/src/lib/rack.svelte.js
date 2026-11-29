// rack.svelte.js — the effects of the rack as records of the Synth table: an effect is in the table when it is on,
// when a macro moves it, or since it was added (so a mix dragged to 0 does not take it out); Remove switches it off
// and takes it out. The effects play in the order they were added (fx_slot1..12, session.setRack): one added goes
// after those in use; replace puts another effect in one's place (its slot's menu). What was added or removed lasts while the sound is the same.
import { session as s } from './session.svelte.js';
import { fxStages, stageOn, toggleStage } from './stages.js';

class Rack {
  loaded = $state({});
  off = $state({}); // effects switched off with their switch (their mix kept to come back); a mix at 0 alone is not off
  emptied = $state({});
  #gen = -1;
  // called from an effect of the table: another sound forgets, then what is on or moved by a macro comes in
  sync() {
    if (this.#gen !== s.patchGen) { this.#gen = s.patchGen; this.loaded = {}; this.emptied = {}; this.off = {}; }
    for (const r of fxStages(s)) {
      if (!s.rack.includes(r.key) || this.loaded[r.key]) continue;
      if (stageOn(s, r.st)) { this.loaded[r.key] = true; delete this.emptied[r.key]; }
      else if (!this.emptied[r.key] && r.ps.some(({ d }) => s.macrosOf[d.id])) this.loaded[r.key] = true;
    }
  }
  has = (id) => !!this.loaded[id];
  // an effect of the chain is on unless switched off (its dry / wet may be at 0 % and it is still on); its switch
  // takes the mix to 0 and back
  isOn = (id) => !!this.loaded[id] && !this.off[id];
  toggle(id) {
    const st = fxStages(s).find((r) => r.key === id)?.st;
    if (this.isOn(id)) { this.off = { ...this.off, [id]: true }; if (st && stageOn(s, st)) toggleStage(s, st); }
    else { const o = { ...this.off }; delete o[id]; this.off = o; if (st && !stageOn(s, st)) toggleStage(s, st); }
  }
  used = () => s.rack.filter((id) => this.loaded[id]);
  free = () => s.rack.filter((id) => !this.loaded[id]);
  add(id) {
    const used = this.used().filter((x) => x !== id);
    s.setRack([...used, id, ...s.rack.filter((x) => x !== id && !used.includes(x))]);
    this.loaded[id] = true;
    delete this.emptied[id];
    const st = fxStages(s).find((r) => r.key === id)?.st;
    if (st && !stageOn(s, st)) toggleStage(s, st);
  }
  // another effect in an effect's place: the same slot of the chain, the old one off, the new one on
  replace(id, other) {
    if (!other || other === id || !this.has(id)) return;
    const order = this.used().map((x) => (x === id ? other : x));
    s.setRack([...order, ...s.rack.filter((x) => !order.includes(x))]);
    this.remove(id);
    this.loaded[other] = true;
    delete this.emptied[other];
    const st = fxStages(s).find((r) => r.key === other)?.st;
    if (st && !stageOn(s, st)) toggleStage(s, st);
    s.openPanel('stage', other);
  }
  remove(id) {
    const st = fxStages(s).find((r) => r.key === id)?.st;
    if (st && stageOn(s, st)) toggleStage(s, st);
    delete this.loaded[id];
    this.emptied[id] = true;
    if (s.panel?.id === id) s.closePanel();
  }
}
export const rack = new Rack();
