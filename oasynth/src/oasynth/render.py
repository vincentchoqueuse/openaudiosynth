"""Plays a song through the engine: the tracks' patches and the mix are set, then the notes and the automation are
sent as the audio is rendered, chunk by chunk."""
import ctypes
import json
import math
import wave
from dataclasses import dataclass, field

import numpy as np

from . import _engine, paths
from ._engine import BUS, MASTER, TRACK, Engine, EngineError
from .song import Song, SongError

CHUNK = 128        # frames between two readings of the automation (2.7 ms at 48 kHz)
PREROLL = 4096     # frames rendered and dropped before the song, while the settings settle
NOTE_GAP_S = 0.002  # a note ends this long before its length, so the same pitch can start again where it ends
SHORT = {TRACK: {"level": "part_level", "pan": "part_pan", "mute": "part_mute"}, BUS: {"level": "mix_level", "mute": "mix_mute"},
         MASTER: {"level": "master"}}

_globals = None


def _global_names():
    global _globals
    if _globals is None:
        f = paths.catalog_file()
        _globals = set(json.loads(f.read_text())["global"]["params"]) if f else set()
    return _globals


@dataclass
class Audio:
    samples: np.ndarray           # frames x 2, float32
    sr: int
    info: dict = field(default_factory=dict)  # the gain applied, the peak before it, the engine's warnings

    @property
    def seconds(self):
        return len(self.samples) / self.sr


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


def _auto_param(eng, song, a):
    """Where an automation acts: (scope, index, parameter)."""
    scope = {"track": TRACK, "bus": BUS, "master": MASTER}[a.scope]
    index = song.track_names.index(a.target) if scope == TRACK else song.bus_names.index(a.target) if scope == BUS else 0
    p = a.param
    if p in SHORT[scope]:
        return scope, index, SHORT[scope][p]
    if scope == TRACK:
        macros = [m.lower() for m in eng.macros(index)]
        if p.lower() in macros and p:
            return scope, index, f"macro{macros.index(p.lower()) + 1}"
        if p.startswith("send:"):
            bus = p[5:]
            if bus not in song.bus_names:
                raise SongError(f"{a.where}.param: no bus named {bus!r}")
            return scope, index, f"mix_send{song.bus_names.index(bus) + 1}"
    if "." in p:  # "reverb.mix": a setting of an effect
        effect, key = p.split(".", 1)
        stages = {e["id"]: e for e in _engine.effects()}
        if effect in stages:
            return scope, index, _effect_param(stages[effect], key, f"{a.where}.param")
    return scope, index, p


def _setup(eng, song, only, master):
    for i, (name, t) in enumerate(song.tracks.items()):
        where = f"tracks.{name}"
        # a patch's tempo is its own audition's: in a song the tempo is the song's
        eng.track_patch(i, {k: v for k, v in t["patch"].items() if k != "tempo"}, f"{where}.patch")
        macros = [m.lower() for m in eng.macros(i)]
        for key, value in t["set"].items():
            eng.set(TRACK, i, key, value, f"{where}.set.{key}")
        for key, value in t["macros"].items():
            if key.lower() not in macros:
                named = ", ".join(m for m in eng.macros(i) if m) or "none"
                raise SongError(f"{where}.macros.{key}: this patch has no macro of that name ({named})")
            eng.set(TRACK, i, f"macro{macros.index(key.lower()) + 1}", value, f"{where}.macros.{key}")
        if t["transpose"]:
            eng.set(TRACK, i, "part_transpose", t["transpose"], f"{where}.transpose")
        eng.set(TRACK, i, "part_level", max(-60.0, min(12.0, t["level"] + t["trim"])), f"{where}.level")
        eng.set(TRACK, i, "part_pan", t["pan"], f"{where}.pan")
        muted = t["mute"] or (only is not None and name != only)
        eng.set(TRACK, i, "part_mute", "on" if muted else "off", f"{where}.mute")
        _apply_fx(eng, TRACK, i, t["fx"], t["fx_ordered"], f"{where}.fx")
        if t["out"] != "master":
            eng.set(TRACK, i, "mix_out", f"bus{song.bus_names.index(t['out']) + 1}", f"{where}.out")
        for bus, amount in t["sends"].items():
            eng.set(TRACK, i, f"mix_send{song.bus_names.index(bus) + 1}", amount, f"{where}.sends.{bus}")
        if t["key"]:
            eng.set(TRACK, i, "mix_key", song.track_names.index(t["key"]) + 1, f"{where}.key")
    for i, (name, b) in enumerate(song.buses.items()):
        where = f"buses.{name}"
        eng.set(BUS, i, "mix_level", b["level"], f"{where}.level")
        eng.set(BUS, i, "mix_mute", "on" if b["mute"] else "off", f"{where}.mute")
        _apply_fx(eng, BUS, i, b["fx"], b["fx_ordered"], f"{where}.fx")
        if b["key"]:
            eng.set(BUS, i, "mix_key", song.track_names.index(b["key"]) + 1, f"{where}.key")
    eng.set(MASTER, 0, "tempo", song.bpm, "bpm")
    if master:
        eng.set(MASTER, 0, "master", song.master["level"], "master.level")
        _apply_fx(eng, MASTER, 0, song.master["fx"], song.master["fx_ordered"], "master.fx")


def _events(eng, song, sr):
    """The notes as MIDI events: (frame, 0 off / 1 on, track, note, velocity), sorted, the offs first."""
    spb = 60.0 / song.bpm
    out = []
    for track, start, length, note, vel in song.notes:
        i = song.track_names.index(track)
        n = note if isinstance(note, int) else eng.note(i, note)
        if isinstance(note, float):
            n = int(note)
        if n < 0 or n > 127:
            raise SongError(f"track {track}: {note!r} is not a note this instrument knows (C2, F#3, or a drum's name)")
        on = int(round(start * spb * sr))
        off = max(on + 1, int(round((start + length) * spb * sr - NOTE_GAP_S * sr)))
        out.append((on, 1, i, n, max(1, min(127, int(vel)))))
        out.append((off, 0, i, n, 0))
    out.sort(key=lambda e: (e[0], e[1]))
    return out


def render(song, sample_rate=48000, duration=None, only=None, master=True):
    """Renders a song. duration: its exact length in seconds (cut with a fade, or silence added); by default the
    song then its tail. only: a track's name, to hear it alone (a stem: the others muted, their sidechain keys
    kept). master: False leaves out the master's level, effects and normalization and the master's automation: what
    reaches the master, as it is before the master changes it (a stem's true level). Returns an Audio."""
    if only is not None and only not in song.tracks:
        raise SongError(f"no track named {only!r}")
    sr = int(sample_rate)
    natural = song.seconds + song.master["tail"]
    total = int(round((duration if duration else natural) * sr))
    left = np.zeros(total, dtype=np.float32)
    right = np.zeros(total, dtype=np.float32)
    fp = ctypes.POINTER(ctypes.c_float)
    for d in getattr(song, "kit_dirs", []):  # before the engine reads the patches that name their kits
        _engine.add_kit_dir(d)
    with Engine(sr) as eng:
        try:
            _setup(eng, song, only, master)
            eng.render(PREROLL)
            events = _events(eng, song, sr)
            autos = [(a, *_auto_param(eng, song, a), [None]) for a in song.automation if master or a.scope != "master"]
        except EngineError as e:
            raise SongError(str(e)) from None
        trims = [t["trim"] for t in song.tracks.values()]
        beats_per_frame = song.bpm / 60.0 / sr
        ev = 0
        for pos in range(0, total, CHUNK):
            n = min(CHUNK, total - pos)
            beat = pos * beats_per_frame
            for a, scope, index, param, last in autos:
                v = a.value(beat)
                if v is not None and scope == TRACK and param == "part_level":
                    v = max(-60.0, min(12.0, v + trims[index]))
                if v is not None and (last[0] is None or abs(v - last[0]) > 1e-6):
                    try:
                        eng.set(scope, index, param, v, f"{a.where}.param")
                    except EngineError as e:
                        raise SongError(str(e)) from None
                    last[0] = v
            while ev < len(events) and events[ev][0] < pos + n:
                frame, on, track, note, vel = events[ev]
                eng.midi(track, 0x90 if on else 0x80, note, vel, max(0, frame - pos))
                ev += 1
            eng.L.oa_render(eng.h, left[pos:pos + n].ctypes.data_as(fp), right[pos:pos + n].ctypes.data_as(fp), n)
        warnings = list(dict.fromkeys(eng.warnings))
    x = np.stack([left, right], axis=1)
    m = song.master
    fade_out = m["fade_out"]
    if duration and duration < natural - 1e-6 and fade_out < 0.05:
        fade_out = min(2.0, duration / 4.0)  # cut before its end: never a click
    for seconds, reverse in ((m["fade_in"], False), (fade_out, True)):
        k = min(total, int(seconds * sr))
        if k > 1:
            ramp = (0.5 - 0.5 * np.cos(np.linspace(0.0, math.pi, k))).astype(np.float32)[:, None]
            if reverse:
                x[total - k:] *= ramp[::-1]
            else:
                x[:k] *= ramp
    peak = float(np.max(np.abs(x))) if total else 0.0
    info = {"seconds": total / sr, "peak_before_dbfs": round(20.0 * math.log10(peak), 2) if peak > 0 else None,
            "gain_db": 0.0, "warnings": warnings}
    if master and m["normalize"] is not None and peak > 1e-6:
        gain = min(10.0 ** (m["normalize"] / 20.0) / peak, 10.0 ** (24.0 / 20.0))
        x *= np.float32(gain)
        info["gain_db"] = round(20.0 * math.log10(gain), 2)
    return Audio(x, sr, info)


def write_wav(path, samples, sr):
    """A 24-bit WAV file."""
    x = np.clip(np.asarray(samples, dtype=np.float64), -1.0, 1.0)
    pcm = np.round(x * 8388607.0).astype("<i4")
    raw = pcm.reshape(-1).astype("<i4").tobytes()
    b = np.frombuffer(raw, dtype=np.uint8).reshape(-1, 4)[:, :3].tobytes()
    with wave.open(str(path), "wb") as w:
        w.setnchannels(x.shape[1] if x.ndim == 2 else 1)
        w.setsampwidth(3)
        w.setframerate(int(sr))
        w.writeframes(b)
