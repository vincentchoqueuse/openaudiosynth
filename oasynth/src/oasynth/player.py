"""Plays a song through the engine, block after block, while it can be steered: jump to a beat, mute or solo a track
or a bus, swap in another version of the song at a beat (what did not change keeps sounding). render() is this
player run from start to end; the notes and the automation are sent as the audio is rendered, chunk by chunk."""
import bisect
import ctypes
import json
import math

import numpy as np

from . import _engine, paths
from ._engine import BUS, MASTER, TRACK, Engine, EngineError
from .song import SongError

CHUNK = 128        # frames between two readings of the automation (2.7 ms at 48 kHz)
PREROLL = 4096     # frames rendered and dropped before the song, while the settings settle
NOTE_GAP_S = 0.002  # a note ends this long before its length, so the same pitch can start again where it ends
SHORT = {TRACK: {"level": "part_level", "pan": "part_pan", "mute": "part_mute"}, BUS: {"level": "mix_level", "mute": "mix_mute"},
         MASTER: {"level": "master"}}
_FP = ctypes.POINTER(ctypes.c_float)

_globals = None


def _global_names():
    global _globals
    if _globals is None:
        f = paths.catalog_file()
        _globals = set(json.loads(f.read_text())["global"]["params"]) if f else set()
    return _globals


def _effect_param(effect, key, where):
    """The parameter a key of an effect names: "ratio" of comp is comp_ratio."""
    names = _global_names()
    for token in effect["prefix"].split():
        cand = token + key if token.endswith("_") else token if token == key else None
        if cand and (not names or cand in names):
            return cand
    if key in names:
        return key
    known = sorted(n[len(t):] for t in effect["prefix"].split() if t.endswith("_") for n in names if n.startswith(t))
    raise SongError(f"{where}.{key}: the effect {effect['id']} has no such setting ({', '.join(known)})")


def _apply_fx(eng, scope, index, chain, ordered, where):
    stages = {e["id"]: e for e in _engine.effects()}
    for k, (name, settings) in enumerate(chain):
        if name not in stages:
            raise SongError(f"{where}[{k}]: no effect named {name!r} ({', '.join(stages)})")
        st = stages[name]
        enabled = False
        for key, value in settings.items():
            w = f"{where}.{name}"
            if key == "on":
                eng.set(scope, index, st["enable"], st["on"] if value else st["off"], w)
                enabled = True
                continue
            param = _effect_param(st, key, w)
            enabled = enabled or param == st["enable"]
            eng.set(scope, index, param, value, f"{w}.{key}")
        if not enabled:  # naming an effect switches it on
            eng.set(scope, index, st["enable"], st["on"], f"{where}.{name}")
        if ordered:
            eng.set(scope, index, f"fx_slot{k + 1}", name, f"{where}.{name}")


def _macro(eng, slot, name, where):
    macros = [m.lower() for m in eng.macros(slot)]
    if name.lower() not in macros:
        named = ", ".join(m for m in eng.macros(slot) if m) or "none"
        raise SongError(f"{where}: this patch has no macro of that name ({named})")
    return f"macro{macros.index(name.lower()) + 1}"


def _auto_param(eng, a, tslot, bslot):
    """Where an automation acts: (scope, index, parameter)."""
    scope = {"track": TRACK, "bus": BUS, "master": MASTER}[a.scope]
    index = tslot[a.target] if scope == TRACK else bslot[a.target] if scope == BUS else 0
    p = a.param
    if p in SHORT[scope]:
        return scope, index, SHORT[scope][p]
    if scope == TRACK:
        macros = [m.lower() for m in eng.macros(index)]
        if p.lower() in macros and p:
            return scope, index, f"macro{macros.index(p.lower()) + 1}"
        if p.startswith("send:"):
            bus = p[5:]
            if bus not in bslot:
                raise SongError(f"{a.where}.param: no bus named {bus!r}")
            return scope, index, f"mix_send{bslot[bus] + 1}"
    if "." in p:  # "reverb.mix": a setting of an effect
        effect, key = p.split(".", 1)
        stages = {e["id"]: e for e in _engine.effects()}
        if effect in stages:
            return scope, index, _effect_param(stages[effect], key, f"{a.where}.param")
    return scope, index, p


def _level(t):
    return max(-60.0, min(12.0, t["level"] + t["trim"]))


def _setup_track(eng, song, name, i, tslot, bslot, muted):
    t = song.tracks[name]
    where = f"tracks.{name}"
    # a patch's tempo is its own audition's: in a song the tempo is the song's
    eng.track_patch(i, {k: v for k, v in t["patch"].items() if k != "tempo"}, f"{where}.patch")
    for key, value in t["set"].items():
        eng.set(TRACK, i, key, value, f"{where}.set.{key}")
    for key, value in t["macros"].items():
        eng.set(TRACK, i, _macro(eng, i, key, f"{where}.macros.{key}"), value, f"{where}.macros.{key}")
    if t["transpose"]:
        eng.set(TRACK, i, "part_transpose", t["transpose"], f"{where}.transpose")
    eng.set(TRACK, i, "part_level", _level(t), f"{where}.level")
    eng.set(TRACK, i, "part_pan", t["pan"], f"{where}.pan")
    eng.set(TRACK, i, "part_mute", "on" if muted else "off", f"{where}.mute")
    _apply_fx(eng, TRACK, i, t["fx"], t["fx_ordered"], f"{where}.fx")
    if t["out"] != "master":
        eng.set(TRACK, i, "mix_out", f"bus{bslot[t['out']] + 1}", f"{where}.out")
    for bus, amount in t["sends"].items():
        eng.set(TRACK, i, f"mix_send{bslot[bus] + 1}", amount, f"{where}.sends.{bus}")
    if t["key"]:
        eng.set(TRACK, i, "mix_key", tslot[t["key"]] + 1, f"{where}.key")


def _setup_bus(eng, song, name, j, tslot, muted):
    b = song.buses[name]
    where = f"buses.{name}"
    eng.set(BUS, j, "mix_level", b["level"], f"{where}.level")
    eng.set(BUS, j, "mix_mute", "on" if muted else "off", f"{where}.mute")
    _apply_fx(eng, BUS, j, b["fx"], b["fx_ordered"], f"{where}.fx")
    if b["key"]:
        eng.set(BUS, j, "mix_key", tslot[b["key"]] + 1, f"{where}.key")


def _setup_master(eng, song):
    eng.set(MASTER, 0, "master", song.master["level"], "master.level")
    _apply_fx(eng, MASTER, 0, song.master["fx"], song.master["fx_ordered"], "master.fx")


def _notes(eng, song, sr, tslot, origin):
    """The notes as MIDI events: (frame, 0 off / 1 on, slot, note, velocity, the note's id), sorted, the offs first.
    origin: (frame, beat) the frames count from."""
    f0, b0 = origin
    spb = 60.0 / song.bpm
    out = []
    for track, start, length, note, vel in song.notes:
        i = tslot[track]
        n = note if isinstance(note, int) else eng.note(i, note)
        if isinstance(note, float):
            n = int(note)
        if n < 0 or n > 127:
            raise SongError(f"track {track}: {note!r} is not a note this instrument knows (C2, F#3, or a drum's name)")
        on = f0 + int(round((start - b0) * spb * sr))
        off = max(on + 1, f0 + int(round((start + length - b0) * spb * sr - NOTE_GAP_S * sr)))
        nid = (on, off, i, n)
        out.append((on, 1, i, n, max(1, min(127, int(vel))), nid))
        out.append((off, 0, i, n, 0, nid))
    out.sort(key=lambda e: (e[0], e[1]))
    return out


def _slots(names, old, count, what):
    """Engine slots for these names: the same slot for a name already there, the lowest free ones for the others."""
    kept = {n: old[n] for n in names if n in old}
    free = (k for k in range(count) if k not in kept.values())
    out = {}
    for n in names:
        if n in kept:
            out[n] = kept[n]
        else:
            k = next(free, None)
            if k is None:
                raise SongError(f"more than {count} {what}s are sounding at once")
            out[n] = k
    return out


def _shape(t):
    """What a track needs its patch reloaded for when it changes: the patch, the effects, the settings it names."""
    return (json.dumps(t["patch"], sort_keys=True), json.dumps(t["fx"]), t["fx_ordered"], sorted(t["set"]),
            sorted(k.lower() for k in t["macros"]))


class Player:
    """A song played block after block, steered while it plays (not thread-safe: call it from one thread, or
    between two renders).

        p = Player(song, 48000)
        x = p.render(256)          # frames x 2, float32; any number of frames per call
        p.mute("bass"); p.solo("lead"); p.solo(None)
        p.swap(new_song, p.next_bar())
        p.seek(32.0)               # beats
        p.position()               # {"beat", "bar", "section", "sounding", "done"}

    only: a track to hear alone from the start (as solo). master: False leaves out the master's level, effects and
    automation. gain_db: a gain applied to every frame (render() puts the offline normalization's there)."""

    def __init__(self, song, sample_rate=48000, start=0.0, only=None, master=True, gain_db=0.0):
        if only is not None and only not in song.tracks:
            raise SongError(f"no track named {only!r}")
        self.sr = int(sample_rate)
        self.master = master
        self.gain_db = float(gain_db)
        self._solo = set() if only is None else {only}
        self._muted = set()
        self._warnings = []
        self.eng = None
        self._load(song, float(start))

    # ---- the engine, set up for a song from a beat ----

    def _want_mute(self, kind, name):
        if kind == TRACK:
            return bool(self.song.tracks[name]["mute"] or name in self._muted or (self._solo and name not in self._solo))
        return bool(self.song.buses[name]["mute"] or name in self._muted)

    def _load(self, song, beat):
        for d in getattr(song, "kit_dirs", []):  # before the engine reads the patches that name their kits
            _engine.add_kit_dir(d)
        self.close()
        self.song = song
        self.eng = eng = Engine(self.sr)
        try:
            self.tslot = {n: i for i, n in enumerate(song.track_names)}
            self.bslot = {n: j for j, n in enumerate(song.bus_names)}
            self._mstate = {}
            for name in song.track_names:
                m = self._want_mute(TRACK, name)
                _setup_track(eng, song, name, self.tslot[name], self.tslot, self.bslot, m)
                self._mstate[(TRACK, name)] = m
            for name in song.bus_names:
                m = self._want_mute(BUS, name)
                _setup_bus(eng, song, name, self.bslot[name], self.tslot, m)
                self._mstate[(BUS, name)] = m
            eng.set(MASTER, 0, "tempo", song.bpm, "bpm")
            if self.master:
                _setup_master(eng, song)
            eng.render(PREROLL)
            eng.live(True)
            self.origin = (0, beat)
            self.pos = 0
            self._frontier = 0
            self._events = [e for e in _notes(eng, song, self.sr, self.tslot, self.origin) if e[5][0] >= 0]
            self._autos = self._automation([(a, *_auto_param(eng, a, self.tslot, self.bslot)) for a in song.automation
                                            if self.master or a.scope != "master"])
            self._trims = {self.tslot[n]: t["trim"] for n, t in song.tracks.items()}
        except (EngineError, SongError) as e:
            self.close()
            raise SongError(str(e)) from None
        self._ev = 0
        self._active = {}
        self._pending = None
        self._mute_dirty = False

    @staticmethod
    def _automation(resolved, last=None):
        """The curves with where they act, each with the value it last set (carried over a swap)."""
        return [(a, scope, index, param, [last.get((scope, index, param, a.where)) if last else None])
                for a, scope, index, param in resolved]

    def close(self):
        if self.eng is not None:
            self._warnings += self.eng.warnings
            self.eng.close()
            self.eng = None

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.close()

    # ---- playing ----

    @property
    def _fpb(self):
        return 60.0 / self.song.bpm * self.sr

    def _beat_at(self, frame):
        return self.origin[1] + (frame - self.origin[0]) * (self.song.bpm / 60.0 / self.sr)

    def _chunk(self):
        """At the start of each chunk: a swap that is due, the mutes, the automation, the chunk's notes."""
        eng = self.eng
        if self._pending and self.pos >= self._pending["frame"]:
            self._apply_swap(self._pending)
        if self._mute_dirty:
            self._apply_mutes()
        now = self.pos + eng.ahead()  # the engine's time: ahead of the frames served after a burst of settings
        beat = self._beat_at(now)
        trims = self._trims
        for a, scope, index, param, last in self._autos:
            v = a.value(beat)
            if v is not None and scope == TRACK and param == "part_level":
                v = max(-60.0, min(12.0, v + trims[index]))
            if v is not None and (last[0] is None or abs(v - last[0]) > 1e-6):
                try:
                    eng.set(scope, index, param, v, f"{a.where}.param")
                except EngineError as e:
                    raise SongError(str(e)) from None
                last[0] = v
        events, ev = self._events, self._ev
        end = now + CHUNK
        while ev < len(events) and events[ev][0] < end:
            frame, on, slot, note, vel, nid = events[ev]
            if on:
                eng.midi(slot, 0x90, note, vel, max(0, frame - now))
                self._active[nid] = (slot, note, self._active.get(nid, (0, 0, 0))[2] + 1)
            elif nid in self._active:  # (a note stopped by a swap has no off left to send)
                eng.midi(slot, 0x80, note, 0, max(0, frame - now))
                slot, note, count = self._active[nid]
                if count > 1:
                    self._active[nid] = (slot, note, count - 1)
                else:
                    del self._active[nid]
            ev += 1
        self._ev = ev
        self._frontier = end

    def render(self, frames, out=None):
        """The next frames of the song: an array frames x 2 (float32), or written into out (frames x 2 or two
        arrays (L, R)). Any number of frames per call: the notes and curves fall on the same samples."""
        n = int(frames)
        if out is None:
            left, right = np.zeros(n, dtype=np.float32), np.zeros(n, dtype=np.float32)
        elif isinstance(out, tuple):
            left, right = out
        else:
            left, right = np.zeros(n, dtype=np.float32), np.zeros(n, dtype=np.float32)
        done = 0
        while done < n:
            if self.pos % CHUNK == 0:
                self._chunk()
            k = min(n - done, CHUNK - self.pos % CHUNK)
            self.eng.L.oa_render(self.eng.h, left[done:done + k].ctypes.data_as(_FP),
                                 right[done:done + k].ctypes.data_as(_FP), k)
            self.pos += k
            done += k
        if self.gain_db:
            g = np.float32(10.0 ** (self.gain_db / 20.0))
            left *= g
            right *= g
        if out is None or isinstance(out, tuple):
            return np.stack([left, right], axis=1) if out is None else out
        out[:, 0], out[:, 1] = left, right
        return out

    # ---- steering ----

    def seek(self, beat):
        """Plays from this beat on: the engine starts again (no note or tail of before), the curves at their value
        there from the first block, as a song that would begin at that beat."""
        beat = float(beat)
        if not 0.0 <= beat <= self.song.beats:
            raise SongError(f"seek: beat {beat} is outside the song (0 .. {self.song.beats})")
        self._load(self.song, beat)

    def mute(self, name, on=True):
        """Mutes (or unmutes) a track or a bus, from the next chunk, through its fader (5 ms, no click); what it
        sent to a bus rings out there, as on a console. Before the first render, it starts muted."""
        if name not in self.song.tracks and name not in self.song.buses:
            raise SongError(f"no track or bus named {name!r}")
        (self._muted.add if on else self._muted.discard)(name)
        self._mutes_changed()

    def solo(self, names=None):
        """Hears these tracks alone (a name or a list; None: every track again). The others are muted, their
        sidechain keys kept, as render(only=...)."""
        names = set() if names is None else {names} if isinstance(names, str) else set(names)
        for n in names:
            if n not in self.song.tracks:
                raise SongError(f"no track named {n!r}")
        self._solo = names
        self._mutes_changed()

    def _mutes_changed(self):
        if self.pos == 0 and not self._pending:  # before playing: set up muted, as a stem (nothing fades out)
            self._load(self.song, self.origin[1])
        else:
            self._mute_dirty = True

    def _apply_mutes(self):
        for kind, names, slots, param in ((TRACK, self.song.track_names, self.tslot, "part_mute"),
                                          (BUS, self.song.bus_names, self.bslot, "mix_mute")):
            for name in names:
                want = self._want_mute(kind, name)
                if self._mstate.get((kind, name)) != want:
                    self.eng.set(kind, slots[name], param, "on" if want else "off", f"mute {name}")
                    self._mstate[(kind, name)] = want
        self._mute_dirty = False

    def next_bar(self):
        """The beat where the next bar starts."""
        bpb = self.song.beats_per_bar
        return (math.floor(self.beat / bpb + 1e-9) + 1) * bpb

    def swap(self, song, at_beat=None):
        """Plays another version of the song from this beat on (default: the next chunk), the position going on.
        Everything is checked and prepared here, on a spare instance (an error raises here, never while playing);
        the render that reaches the beat only applies it. What did not change keeps sounding: a track whose patch,
        effects and named settings are the same keeps its voices and tails (its other settings move); a track that
        changed takes its patch again; a note that is not in the new song stops there."""
        tslot = _slots(song.track_names, self.tslot, _engine.tracks(), "track")
        bslot = _slots(song.bus_names, self.bslot, _engine.buses(), "bus")
        frame = self.pos
        if at_beat is not None:
            frame = max(frame, self.origin[0] + int(math.ceil((float(at_beat) - self.origin[1]) * self._fpb - 1e-6)))
        frame = -(-frame // CHUNK) * CHUNK  # on a chunk: where the curves are read
        origin = self.origin if song.bpm == self.song.bpm else (frame, self._beat_at(frame))
        for d in getattr(song, "kit_dirs", []):
            _engine.add_kit_dir(d)
        with Engine(self.sr) as scratch:  # the same slots, the same patches: the notes and curves resolve as live
            try:
                for name in song.track_names:
                    _setup_track(scratch, song, name, tslot[name], tslot, bslot, False)
                for name in song.bus_names:
                    _setup_bus(scratch, song, name, bslot[name], tslot, False)
                _setup_master(scratch, song)
                events = _notes(scratch, song, self.sr, tslot, origin)
                autos = [(a, *_auto_param(scratch, a, tslot, bslot)) for a in song.automation
                         if self.master or a.scope != "master"]
                for a, scope, index, param in autos:
                    scratch.set(scope, index, param, a.points[0][1], f"{a.where}.param")
            except EngineError as e:
                raise SongError(str(e)) from None
        self._pending = {"song": song, "frame": frame, "tslot": tslot, "bslot": bslot, "origin": origin,
                         "events": events, "frames": [e[0] for e in events], "ids": {e[5] for e in events},
                         "autos": autos}

    def _apply_swap(self, pend):
        eng, old, song = self.eng, self.song, pend["song"]
        tslot, bslot = pend["tslot"], pend["bslot"]
        self._pending = None
        reset = set()  # (scope, slot) that started again

        def notes_off(slot):
            for nid, (s, n, count) in list(self._active.items()):
                if s == slot:
                    for _ in range(count):
                        eng.midi(s, 0x80, n, 0, 0)
                    del self._active[nid]

        try:
            for name in old.track_names:
                if name not in song.tracks:
                    notes_off(self.tslot[name])
                    eng.reset(TRACK, self.tslot[name], f"tracks.{name}")
                    reset.add((TRACK, self.tslot[name]))
            for name in old.bus_names:
                if name not in song.buses:
                    eng.reset(BUS, self.bslot[name], f"buses.{name}")
                    reset.add((BUS, self.bslot[name]))
            if song.bpm != old.bpm:
                eng.set(MASTER, 0, "tempo", song.bpm, "bpm")
            self.song, self.tslot, self.bslot, self.origin = song, tslot, bslot, pend["origin"]
            for name in song.track_names:
                i, t = tslot[name], song.tracks[name]
                o = old.tracks.get(name)
                m = self._want_mute(TRACK, name)
                if o is None or _shape(o) != _shape(t):
                    if o is not None:
                        notes_off(i)
                        eng.reset(TRACK, i, f"tracks.{name}")
                    reset.add((TRACK, i))
                    _setup_track(eng, song, name, i, tslot, bslot, m)
                    self._mstate[(TRACK, name)] = m
                    continue
                w = f"tracks.{name}"
                for key, value in t["set"].items():
                    if o["set"][key] != value:
                        eng.set(TRACK, i, key, value, f"{w}.set.{key}")
                old_macros = {k.lower(): v for k, v in o["macros"].items()}
                for key, value in t["macros"].items():
                    if old_macros[key.lower()] != value:
                        eng.set(TRACK, i, _macro(eng, i, key, f"{w}.macros.{key}"), value, f"{w}.macros.{key}")
                if o["transpose"] != t["transpose"]:
                    eng.set(TRACK, i, "part_transpose", t["transpose"], f"{w}.transpose")
                if _level(o) != _level(t):
                    eng.set(TRACK, i, "part_level", _level(t), f"{w}.level")
                if o["pan"] != t["pan"]:
                    eng.set(TRACK, i, "part_pan", t["pan"], f"{w}.pan")
                if o["out"] != t["out"]:
                    eng.set(TRACK, i, "mix_out", "master" if t["out"] == "master" else f"bus{bslot[t['out']] + 1}", f"{w}.out")
                for bus in set(o["sends"]) | set(t["sends"]):
                    if bus in bslot and (o["sends"].get(bus) != t["sends"].get(bus) or bus not in old.buses):
                        eng.set(TRACK, i, f"mix_send{bslot[bus] + 1}", t["sends"].get(bus, 0.0), f"{w}.sends.{bus}")
                if o["key"] != t["key"]:
                    eng.set(TRACK, i, "mix_key", tslot[t["key"]] + 1 if t["key"] else 0, f"{w}.key")
            for name in song.bus_names:
                j, b = bslot[name], song.buses[name]
                o = old.buses.get(name)
                m = self._want_mute(BUS, name)
                if o is not None and json.dumps(o, sort_keys=True) == json.dumps(b, sort_keys=True):
                    continue
                if o is not None:
                    eng.reset(BUS, j, f"buses.{name}")
                reset.add((BUS, j))
                _setup_bus(eng, song, name, j, tslot, m)
                self._mstate[(BUS, name)] = m
            if self.master and json.dumps(old.master, sort_keys=True) != json.dumps(song.master, sort_keys=True):
                eng.reset(MASTER, 0, "master")
                reset.add((MASTER, 0))
                _setup_master(eng, song)
        except EngineError as e:
            raise SongError(str(e)) from None
        self._mstate = {k: v for k, v in self._mstate.items()
                        if (k[1] in song.tracks if k[0] == TRACK else k[1] in song.buses)}
        self._mute_dirty = True
        self._trims = {tslot[n]: t["trim"] for n, t in song.tracks.items()}
        # the notes: those sounding that the new song has too go on (their off comes from it), the others stop now
        for nid, (s, n, count) in list(self._active.items()):
            if nid not in pend["ids"] or (TRACK, s) in reset:
                for _ in range(count):
                    eng.midi(s, 0x80, n, 0, 0)
                del self._active[nid]
        start = bisect.bisect_left(pend["frames"], max(self._frontier, self.pos))  # those before are sent
        self._events, self._ev = pend["events"], start
        last = {(s, i, p, a.where): box[0] for a, s, i, p, box in self._autos if (s, i) not in reset}
        self._autos = self._automation(pend["autos"], last)

    # ---- where it is ----

    @property
    def beat(self):
        """The beat of the next frame to be served."""
        return self._beat_at(self.pos)

    @property
    def seconds(self):
        """Frames served since the start or the last seek, in seconds."""
        return self.pos / self.sr

    @property
    def done(self):
        """The song and its tail are over."""
        tail = self.song.master["tail"] * self.song.bpm / 60.0
        return self.beat >= self.song.beats + tail and not self._active

    def position(self):
        """{"beat", "bar" (from 1), "beat_in_bar" (from 0), "section", "section_beat", "sounding" (tracks with a
        note on), "pending_swap" (its beat, or None), "done"}."""
        b, bpb = self.beat, self.song.beats_per_bar
        section, start = None, 0.0
        for s in self.song.sections:
            if s["start"] <= b < s["start"] + s["beats"]:
                section, start = s["name"], s["start"]
        names = {v: k for k, v in self.tslot.items()}
        return {"beat": b, "bar": int(b // bpb) + 1, "beat_in_bar": b - (b // bpb) * bpb, "section": section,
                "section_beat": b - start if section else None,
                "sounding": sorted({names[s] for s, _, _ in self._active.values() if s in names}),
                "pending_swap": self._beat_at(self._pending["frame"]) if self._pending else None, "done": self.done}

    @property
    def warnings(self):
        """The engine's warnings so far (clamped values, settings left out), each once."""
        w = self._warnings + (self.eng.warnings if self.eng is not None else [])
        return list(dict.fromkeys(w))
