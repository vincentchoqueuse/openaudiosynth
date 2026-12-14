"""A song: tracks (an instrument each), a mix (strips, buses, master), patterns, sections that play them, and
automation. This module reads it, checks it, and lays it out in time (beats); render.py plays it. The format is
described in guide.md."""
import json
import math
import random
from pathlib import Path

from . import paths

VERSION = 1
MAX_TRACKS, MAX_BUSES = 16, 8   # as liboasynth is built (CMakeLists.txt)
# The format, key by key: the single source for the checks below and for what a composing program is told (info.py).
FORMAT = {
    "song": {
        "oasynth": "the format's version: 1",
        "name": "the song's name",
        "description": "free text",
        "bpm": "tempo, 20 .. 300 (120)",
        "beats_per_bar": "beats in a bar, 1 .. 32 (4)",
        "swing": "0 .. 0.5: every second step late by that part of a step, for every pattern (0)",
        "tracks": "object of tracks by name, 16 at most: one instrument and one mixer strip each",
        "buses": "object of buses by name, 4 at most: they receive tracks and go to the master",
        "master": "the master: level, effects, tail, fades, normalization",
        "patterns": "object of patterns by name: a few notes over a length in beats",
        "sections": "list of sections played one after the other",
        "automation": "list of curves, their beats counted from the start of the song",
        "kit_dirs": "list of folders, relative to the song's file, where the kits its patches name are looked for "
                    "after the bundled ones (NAME.oidk, or a folder NAME of WAV files): samples the song brings",
    },
    "track": {
        "patch": "a bundled patch's name, a patch file next to the song, or the patch itself as an object",
        "level": "dB, -60 .. 12 (0)",
        "trim": "dB added to the level and to every point of a level automation of this track, -24 .. 24 (0): moves the whole track without rewriting its curves",
        "pan": "-1 left .. 1 right (0)",
        "mute": "true or false",
        "out": '"master" (default) or a bus\'s name',
        "sends": '{"BUS": 0 .. 1}: how much of the track also goes to a bus, after the fader',
        "fx": "the strip's effects, in order: [{\"eq\": {\"low_gain\": -6}}, {\"comp\": {\"ratio\": 4}}]",
        "key": "another track's name: this strip's compressor listens to it (sidechain), even muted",
        "set": '{"PARAM": value}: parameters of the instrument, in their units, over the patch',
        "macros": '{"MACRO": 0 .. 1}: the patch\'s macros by name',
        "transpose": "semitones, -48 .. 48",
        "humanize_ms": "0 .. 30 (0): each note of the track starts a little early or late, by a random amount of about this many milliseconds; the same song always gives the same result",
        "humanize_velocity": "0 .. 40 (0): each note's velocity moves by up to this much, up or down",
    },
    "bus": {
        "level": "dB, -60 .. 12 (0)",
        "mute": "true or false",
        "fx": "the bus's effects, in order",
        "key": "a track's name: the bus's compressor listens to it (sidechain)",
    },
    "master": {
        "level": "dB, -60 .. 6 (0)",
        "fx": "the master's effects, in order",
        "normalize": "the peak in dBFS the file is brought to (-1), or false to leave the level alone",
        "fade_in": "seconds",
        "fade_out": "seconds",
        "tail": "seconds rendered after the last section (3)",
    },
    "pattern": {
        "notes": 'a phrase, one token per step: "C2 - E2 _ A2+C3+E3"; - rest, _ hold, + chord, | ignored; after a note ! accent, ? soft, ~ slide',
        "grid": 'rows of steps: {"kick": "x...x...", "chat": "..x...X."}; x hit, X accent, o soft, . rest; rows are drum names or notes',
        "events": "[[note, start, length, velocity], ...] in beats, for free timing; note: a name or a MIDI number; give \"length\" too, or the pattern ends with its last note",
        "step": "beats per step (0.25: a sixteenth)",
        "length": "beats; by default the number of steps",
        "velocity": "1 .. 127 (100)",
        "gate": "the part of a step a note sounds, 0.01 .. 1",
        "swing": "0 .. 0.5, over the song's",
    },
    "section": {
        "name": "the section's name",
        "bars": "its length in bars",
        "play": '{"TRACK": "PATTERN" or ["P1", "P2"]}: patterns one after the other, repeated to the end of the section; "-" in a list is one bar of silence; a track not named is silent',
        "automation": "list of curves, their beats counted from the start of the section",
    },
    "automation": {
        "track": "the track the curve is on (or bus, or master)",
        "bus": "the bus the curve is on",
        "master": "true: the curve is on the master",
        "param": 'a macro\'s name, "level", "pan", "mute", "send:BUS", an effect\'s setting ("reverb.mix"), or a parameter\'s name',
        "points": "[[beat, value], [beat, value, curve], ...]; curve -1 .. 1 bends the segment that reaches the point; nothing before the first point, held after the last",
    },
}
TRACK_KEYS, BUS_KEYS, MASTER_KEYS = set(FORMAT["track"]), set(FORMAT["bus"]), set(FORMAT["master"])
PATTERN_KEYS, SECTION_KEYS, SONG_KEYS = set(FORMAT["pattern"]), set(FORMAT["section"]), set(FORMAT["song"])
AUTOMATION_KEYS = set(FORMAT["automation"])
REST = "-"  # in a section's play list: one bar of silence
GRID_VELOCITY = {"x": None, "X": 127, "o": 55}


class SongError(Exception):
    """What is wrong, and where in the song ("tracks.bass.patch: ...")."""


def _fail(where, message):
    raise SongError(f"{where}: {message}")


def _keys(obj, allowed, where):
    if not isinstance(obj, dict):
        _fail(where, "an object is expected here")
    for k in obj:
        if k not in allowed:
            _fail(f"{where}.{k}", f"unknown key (known: {', '.join(sorted(allowed))})")


def _number(obj, key, default, where, lo=None, hi=None):
    v = obj.get(key, default)
    if isinstance(v, bool) or not isinstance(v, (int, float)) or not math.isfinite(v):
        _fail(f"{where}.{key}", "a number is expected")
    if (lo is not None and v < lo) or (hi is not None and v > hi):
        _fail(f"{where}.{key}", f"{v} is out of range ({lo} .. {hi})")
    return float(v)


def fx_list(fx, where):
    """A chain of effects as [(effect, settings)], from a list of one-key objects (the order of the chain) or from
    an object (the usual order)."""
    if fx is None:
        return [], False
    items = fx if isinstance(fx, list) else [{k: v} for k, v in fx.items()] if isinstance(fx, dict) else None
    if items is None:
        _fail(where, 'effects are a list, [{"eq": {...}}, {"comp": {...}}], or an object')
    out = []
    for i, item in enumerate(items):
        if isinstance(item, str):
            item = {item: {}}
        if not isinstance(item, dict) or len(item) != 1:
            _fail(f"{where}[{i}]", 'one effect per entry: {"comp": {"ratio": 4}}')
        (name, settings), = item.items()
        if settings is True or settings is None:
            settings = {}
        if not isinstance(settings, dict):
            _fail(f"{where}[{i}].{name}", "the effect's settings are an object")
        out.append((name, settings))
    return out, isinstance(fx, list)


class Pattern:
    """Notes over a length in beats: [(note name or number, start, length, velocity)], start and length in beats."""

    def __init__(self, name, spec, song_swing):
        where = f"patterns.{name}"
        _keys(spec, PATTERN_KEYS, where)
        forms = [k for k in ("notes", "grid", "events") if k in spec]
        if len(forms) != 1:
            _fail(where, 'one of "notes" (a phrase), "grid" (rows of steps) or "events" (a list) is expected')
        self.name = name
        step = _number(spec, "step", 0.25, where, 1.0 / 64.0, 64.0)
        velocity = int(_number(spec, "velocity", 100, where, 1, 127))
        gate = _number(spec, "gate", 1.0 if forms[0] == "notes" else 0.5, where, 0.01, 1.0)
        swing = _number(spec, "swing", song_swing, where, 0.0, 0.5)
        self.events = []
        steps = 0
        if forms[0] == "notes":
            steps = self._phrase(spec["notes"], step, velocity, gate, f"{where}.notes")
        elif forms[0] == "grid":
            steps = self._grid(spec["grid"], step, velocity, gate, f"{where}.grid")
        else:
            self._list(spec["events"], velocity, f"{where}.events")
        if swing > 0.0 and forms[0] != "events":  # every odd step is late by swing x step
            self.events = [(n, s + (swing * step if round(s / step) % 2 else 0.0), ln, v) for n, s, ln, v in self.events]
        natural = steps * step if steps else max((s + ln for _, s, ln, _ in self.events), default=0.0)
        self.length = _number(spec, "length", natural, where, 1.0 / 64.0, 4096.0) if "length" in spec else natural
        if self.length <= 0.0:
            _fail(where, "the pattern is empty")

    @classmethod
    def rest(cls, beats):
        """One bar of silence."""
        p = cls.__new__(cls)
        p.name, p.events, p.length = REST, [], float(beats)
        return p

    def _phrase(self, text, step, velocity, gate, where):
        if not isinstance(text, str):
            _fail(where, 'a phrase is a string of steps: "C2 - E2 G2+B2 _"')
        tokens = text.replace("|", " ").split()
        last = []  # indexes of the events the last note step made, for ties
        for i, tok in enumerate(tokens):
            if tok == "-":
                last = []
            elif tok == "_":
                if not last:
                    _fail(where, f'step {i + 1}: "_" holds the note before it, and there is none')
                for k in last:
                    n, s, ln, v = self.events[k]
                    self.events[k] = (n, s, ln + step, v)
            else:
                last = []
                for part in tok.split("+"):
                    vel, slide = velocity, False
                    while part and part[-1] in "!?~":
                        vel = 127 if part[-1] == "!" else 50 if part[-1] == "?" else vel
                        slide = slide or part[-1] == "~"
                        part = part[:-1]
                    if not part:
                        _fail(where, f"step {i + 1}: a note is expected in {tok!r}")
                    # a slide is held into the next step, so a mono instrument glides
                    last.append(len(self.events))
                    self.events.append((part, i * step, step * (1.25 if slide else gate), vel))
        return len(tokens)

    def _grid(self, rows, step, velocity, gate, where):
        if not isinstance(rows, dict) or not rows:
            _fail(where, 'a grid is an object of rows: {"kick": "x...x...", "C3": "..x."}')
        steps = 0
        for note, row in rows.items():
            if not isinstance(row, str):
                _fail(f"{where}.{note}", "a row is a string of x (hit), X (accent), o (soft) and . (rest)")
            cells = [c for c in row if c not in " |"]
            for i, c in enumerate(cells):
                if c == ".":
                    continue
                if c not in GRID_VELOCITY:
                    _fail(f"{where}.{note}", f"step {i + 1}: {c!r} is not x, X, o or .")
                self.events.append((note, i * step, step * gate, GRID_VELOCITY[c] or velocity))
            steps = max(steps, len(cells))
        return steps

    def _list(self, events, velocity, where):
        if not isinstance(events, list):
            _fail(where, "a list of [note, start, length, velocity] is expected (beats)")
        for i, e in enumerate(events):
            if not isinstance(e, list) or len(e) not in (3, 4) or not all(isinstance(x, (int, float)) for x in e[1:]):
                _fail(f"{where}[{i}]", "[note, start, length] or [note, start, length, velocity] is expected (beats)")
            if e[1] < 0 or e[2] <= 0:
                _fail(f"{where}[{i}]", "the start is at least 0 and the length above 0")
            self.events.append((e[0], float(e[1]), float(e[2]), int(e[3]) if len(e) == 4 else velocity))


class Automation:
    """A curve on one setting: points (beat, value, curve of the segment that reaches it, -1 .. 1)."""

    def __init__(self, spec, where, offset_beats, names):
        _keys(spec, AUTOMATION_KEYS, where)
        targets = [k for k in ("track", "bus", "master") if k in spec]
        if len(targets) != 1:
            _fail(where, 'one of "track", "bus" or "master": true says what the curve is on')
        self.scope = targets[0]
        self.target = spec[self.scope] if self.scope != "master" else None
        if self.scope != "master" and self.target not in names[self.scope]:
            _fail(f"{where}.{self.scope}", f"no {self.scope} named {self.target!r}")
        self.param = spec.get("param")
        if not isinstance(self.param, str) or not self.param:
            _fail(f"{where}.param", 'the setting to move is expected: a macro\'s name, "level", "pan", or a parameter')
        pts = spec.get("points")
        if not isinstance(pts, list) or not pts:
            _fail(f"{where}.points", "a list of [beat, value] or [beat, value, curve] is expected")
        self.points = []
        for i, p in enumerate(pts):
            if not isinstance(p, list) or len(p) not in (2, 3) or not all(isinstance(x, (int, float)) for x in p):
                _fail(f"{where}.points[{i}]", "[beat, value] or [beat, value, curve] is expected")
            curve = float(p[2]) if len(p) == 3 else 0.0
            if not -1.0 <= curve <= 1.0:
                _fail(f"{where}.points[{i}]", "the curve is between -1 and 1")
            if self.points and p[0] < self.points[-1][0] - offset_beats:
                _fail(f"{where}.points[{i}]", "the points go forward in time")
            self.points.append((offset_beats + float(p[0]), float(p[1]), curve))
        self.where = where

    def value(self, beat):
        """Its value at a beat, None before its first point."""
        pts = self.points
        if beat < pts[0][0]:
            return None
        for (b0, v0, _), (b1, v1, c) in zip(pts, pts[1:]):
            if beat < b1:
                t = (beat - b0) / (b1 - b0) if b1 > b0 else 1.0
                if c > 0.0:
                    t = t ** (1.0 + 3.0 * c)          # slow, then fast
                elif c < 0.0:
                    t = 1.0 - (1.0 - t) ** (1.0 - 3.0 * c)  # fast, then slow
                return v0 + (v1 - v0) * t
        return pts[-1][1]

    @property
    def end(self):
        return self.points[-1][0]


class Song:
    def __init__(self, data, base=None):
        _keys(data, SONG_KEYS, "song")
        if data.get("oasynth") != VERSION:
            _fail("song.oasynth", f'the format\'s version is expected: "oasynth": {VERSION}')
        self.data = data
        self.base = Path(base) if base else Path.cwd()
        kit_dirs = data.get("kit_dirs", [])
        if not isinstance(kit_dirs, list) or not all(isinstance(d, str) for d in kit_dirs):
            _fail("song.kit_dirs", 'a list of folders is expected: ["samples"]')
        self.kit_dirs = []
        for d in kit_dirs:
            p = (self.base / d).resolve()
            if not p.is_dir():
                _fail("song.kit_dirs", f"{d}: no such folder next to the song ({p})")
            self.kit_dirs.append(p)
        self.name = str(data.get("name", "song"))
        self.bpm = _number(data, "bpm", 120.0, "song", 20.0, 300.0)
        self.beats_per_bar = _number(data, "beats_per_bar", 4.0, "song", 1.0, 32.0)
        swing = _number(data, "swing", 0.0, "song", 0.0, 0.5)

        tracks = data.get("tracks")
        if not isinstance(tracks, dict) or not tracks:
            _fail("song.tracks", 'at least one track is expected: {"bass": {"patch": "mono_warm_sub_bass"}}')
        if len(tracks) > MAX_TRACKS:
            _fail("song.tracks", f"{len(tracks)} tracks: the engine plays {MAX_TRACKS} at most")
        buses = data.get("buses", {})
        if not isinstance(buses, dict):
            _fail("song.buses", "an object of buses is expected")
        if len(buses) > MAX_BUSES:
            _fail("song.buses", f"{len(buses)} buses: the mixer has {MAX_BUSES}")
        self.track_names, self.bus_names = list(tracks), list(buses)
        for n in self.bus_names:
            if n == "master":
                _fail(f"buses.{n}", "a bus cannot be named master")
        self.tracks, self.buses = {}, {}
        for name, t in tracks.items():
            where = f"tracks.{name}"
            _keys(t, TRACK_KEYS, where)
            if "patch" not in t:
                _fail(where, 'a track needs its instrument: "patch": a patch\'s name, a file, or the patch itself')
            out = t.get("out", "master")
            if out != "master" and out not in buses:
                _fail(f"{where}.out", f"no bus named {out!r} (master, {', '.join(buses) or 'no bus'})")
            sends = t.get("sends", {})
            if not isinstance(sends, dict):
                _fail(f"{where}.sends", 'sends are an object: {"space": 0.3}')
            for b, amount in sends.items():
                if b not in buses:
                    _fail(f"{where}.sends.{b}", f"no bus named {b!r}")
                _number(sends, b, 0.0, f"{where}.sends", 0.0, 1.0)
            key = t.get("key")
            if key is not None and key not in tracks:
                _fail(f"{where}.key", f"no track named {key!r}")
            for group in ("set", "macros"):
                if not isinstance(t.get(group, {}), dict):
                    _fail(f"{where}.{group}", "an object of settings is expected")
            chain, ordered = fx_list(t.get("fx"), f"{where}.fx")
            self.tracks[name] = {
                "patch": self._patch(t["patch"], f"{where}.patch"), "level": _number(t, "level", 0.0, where, -60.0, 12.0),
                "pan": _number(t, "pan", 0.0, where, -1.0, 1.0), "mute": bool(t.get("mute", False)), "out": out,
                "sends": {b: float(a) for b, a in sends.items()}, "fx": chain, "fx_ordered": ordered, "key": key,
                "set": t.get("set", {}), "macros": t.get("macros", {}),
                "transpose": int(_number(t, "transpose", 0, where, -48, 48)),
                "trim": _number(t, "trim", 0.0, where, -24.0, 24.0),
                "humanize_ms": _number(t, "humanize_ms", 0.0, where, 0.0, 30.0),
                "humanize_velocity": _number(t, "humanize_velocity", 0.0, where, 0.0, 40.0)}
        for name, b in buses.items():
            where = f"buses.{name}"
            _keys(b, BUS_KEYS, where)
            key = b.get("key")
            if key is not None and key not in tracks:
                _fail(f"{where}.key", f"no track named {key!r}")
            chain, ordered = fx_list(b.get("fx"), f"{where}.fx")
            self.buses[name] = {"level": _number(b, "level", 0.0, where, -60.0, 12.0), "mute": bool(b.get("mute", False)),
                                "fx": chain, "fx_ordered": ordered, "key": key}
        m = data.get("master", {})
        _keys(m, MASTER_KEYS, "master")
        chain, ordered = fx_list(m.get("fx"), "master.fx")
        norm = m.get("normalize", -1.0)
        if norm is not None and norm is not False and (isinstance(norm, bool) or not isinstance(norm, (int, float)) or norm > 0):
            _fail("master.normalize", "the peak level to reach, in dBFS (-1), or false to leave the level as it is")
        self.master = {"level": _number(m, "level", 0.0, "master", -60.0, 6.0), "fx": chain, "fx_ordered": ordered,
                       "normalize": None if norm in (None, False) else float(norm),
                       "fade_in": _number(m, "fade_in", 0.0, "master", 0.0, 600.0),
                       "fade_out": _number(m, "fade_out", 0.0, "master", 0.0, 600.0),
                       "tail": _number(m, "tail", 3.0, "master", 0.0, 60.0)}

        patterns = data.get("patterns", {})
        if not isinstance(patterns, dict):
            _fail("song.patterns", "an object of patterns is expected")
        if REST in patterns:
            _fail(f"patterns.{REST}", f'"{REST}" is the built-in rest of one bar: choose another name')
        self.patterns = {name: Pattern(name, spec, swing) for name, spec in patterns.items()}
        self.patterns[REST] = Pattern.rest(self.beats_per_bar)

        sections = data.get("sections")
        if not isinstance(sections, list) or not sections:
            _fail("song.sections", 'at least one section is expected: [{"name": "intro", "bars": 8, "play": {...}}]')
        names = {"track": self.track_names, "bus": self.bus_names}
        self.sections, self.notes, self.automation = [], [], []
        beat = 0.0
        for i, s in enumerate(sections):
            where = f"sections[{i}]"
            _keys(s, SECTION_KEYS, where)
            bars = _number(s, "bars", None, where, 0.25, 4096.0) if "bars" in s else _fail(where, '"bars" is expected')
            length = bars * self.beats_per_bar
            play = s.get("play", {})
            if not isinstance(play, dict):
                _fail(f"{where}.play", 'an object is expected: {"bass": "bass_a", "drums": ["beat", "beat", "fill"]}')
            for track, what in play.items():
                if track not in self.tracks:
                    _fail(f"{where}.play.{track}", f"no track named {track!r}")
                seq = [what] if isinstance(what, str) else what
                if not isinstance(seq, list) or not seq or not all(isinstance(p, str) for p in seq):
                    _fail(f"{where}.play.{track}", "a pattern's name, or a list of them played one after the other")
                for p in seq:
                    if p not in self.patterns:
                        _fail(f"{where}.play.{track}", f"no pattern named {p!r}")
                self._lay(track, [self.patterns[p] for p in seq], beat, length)
            autos = s.get("automation", [])
            if not isinstance(autos, list):
                _fail(f"{where}.automation", "a list of curves is expected")
            for k, a in enumerate(autos):
                self.automation.append(Automation(a, f"{where}.automation[{k}]", beat, names))
            self.sections.append({"name": str(s.get("name", f"section {i + 1}")), "start": beat, "beats": length})
            beat += length
        self.beats = beat
        autos = data.get("automation", [])
        if not isinstance(autos, list):
            _fail("song.automation", "a list of curves is expected")
        for k, a in enumerate(autos):
            self.automation.append(Automation(a, f"automation[{k}]", 0.0, names))
        self.notes.sort(key=lambda n: n[1])
        self._humanize()
        self.notes.sort(key=lambda n: n[1])

    def _humanize(self):
        """Moves each note of a humanized track in time and velocity. One generator per track, seeded by the track's
        place, drawn in the order of the notes: the same song gives the same notes."""
        tracks = self.tracks
        rngs = {n: random.Random(7919 * (i + 1)) for i, (n, t) in enumerate(tracks.items())
                if t["humanize_ms"] or t["humanize_velocity"]}
        if not rngs:
            return
        beats_per_ms = self.bpm / 60000.0
        for k, (track, start, length, note, vel) in enumerate(self.notes):
            rng = rngs.get(track)
            if rng is None:
                continue
            t = tracks[track]
            dt = max(-2.0, min(2.0, rng.gauss(0.0, 1.0))) * t["humanize_ms"] * beats_per_ms
            dv = rng.uniform(-1.0, 1.0) * t["humanize_velocity"]
            self.notes[k] = (track, max(0.0, start + dt), length, note, int(max(1, min(127, round(vel + dv)))))

    def _lay(self, track, patterns, start, length):
        """The patterns one after the other, again and again, from `start` for `length` beats; a note that would
        go past the end of the section stops there."""
        at, i = 0.0, 0
        while at < length - 1e-9:
            p = patterns[i % len(patterns)]
            for note, s, ln, vel in p.events:
                if s >= p.length or at + s >= length - 1e-9:
                    continue
                self.notes.append((track, start + at + s, min(ln, length - at - s), note, vel))
            at += p.length
            i += 1

    def _patch(self, ref, where):
        if isinstance(ref, dict):
            return ref
        if not isinstance(ref, str):
            _fail(where, "a patch's name, a file, or the patch itself is expected")
        candidates = [self.base / ref, self.base / f"{ref}.json"]
        d = paths.patches_dir()
        if d:
            candidates += [d / f"{ref}.json", d / ref]
        for c in candidates:
            if c.is_file():
                try:
                    return json.loads(c.read_text())
                except json.JSONDecodeError as e:
                    _fail(where, f"{c}: not valid JSON ({e})")
        _fail(where, f"no patch named {ref!r} (see `oasynth list`)")

    @property
    def seconds(self):
        return self.beats * 60.0 / self.bpm

    def summary(self):
        return {"name": self.name, "bpm": self.bpm, "bars": self.beats / self.beats_per_bar,
                "seconds": round(self.seconds, 3), "tracks": {n: t["patch"].get("name", "?") for n, t in self.tracks.items()},
                "buses": self.bus_names, "notes": len(self.notes),
                "sections": [{"name": s["name"], "start_s": round(s["start"] * 60.0 / self.bpm, 3),
                              "bars": s["beats"] / self.beats_per_bar} for s in self.sections]}


def load_song(path):
    """A song from a file; patches named in it are looked for next to it, then among the bundled ones."""
    path = Path(path)
    try:
        data = json.loads(path.read_text())
    except FileNotFoundError:
        raise SongError(f"{path}: no such file")
    except json.JSONDecodeError as e:
        raise SongError(f"{path}: not valid JSON ({e})")
    return Song(data, path.parent)
