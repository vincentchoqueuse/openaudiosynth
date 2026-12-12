"""What a composing program needs to know before it writes a song, as plain data (dicts and lists, ready for
JSON): the instruments (patches, their macros and settings), the engines and their synthesis parameters, the
effects, the mixer, the modulation, the song format, and the structure of a song already written. Everything comes
from the engine's own catalog and from the format's table (song.FORMAT): nothing is described twice."""
import json
from pathlib import Path
from collections import Counter

from . import _engine, paths
from .song import FORMAT, VERSION, MAX_BUSES, MAX_TRACKS, Song, SongError

PATCH_META = ("version", "engine", "name", "description", "tags", "kit", "macros")
_cache = {}


def catalog():
    if "catalog" not in _cache:
        f = paths.catalog_file()
        if not f:
            raise SongError("the catalog of parameters (catalog.json) was not found")
        _cache["catalog"] = json.loads(f.read_text())
    return _cache["catalog"]


def _all_patches():
    if "patches" not in _cache:
        out = {}
        d = paths.patches_dir()
        for f in sorted(d.glob("*.json")) if d else []:
            try:
                p = json.loads(f.read_text())
            except json.JSONDecodeError:
                continue
            if isinstance(p, dict) and "engine" in p:
                out[f.stem] = p
        _cache["patches"] = out
    return _cache["patches"]


def _param(d):
    """A parameter as the catalog gives it, without what a composer does not use."""
    out = {k: d[k] for k in ("range", "choices", "unit", "default", "help") if k in d}
    if d.get("role"):
        out["role"] = d["role"]
    return out


def patches(engine=None, tag=None, search=None):
    """The bundled patches: [{"name", "engine", "tags", "description", "macros": [names]}], filtered."""
    out = []
    for name, p in _all_patches().items():
        text = (name + " " + p.get("description", "")).lower()
        if (engine and p["engine"] != engine) or (tag and tag not in p.get("tags", [])) or (search and search.lower() not in text):
            continue
        out.append({"name": name, "engine": p["engine"], "tags": p.get("tags", []), "description": p.get("description", ""),
                    "macros": [m.get("name") for m in p.get("macros", [])]})
    return out


def patch(name):
    """One patch in full: what it is, its macros (the gestures to automate), the settings it makes, the effects it
    switches on, and its engine's named notes (drums)."""
    p = _all_patches().get(name)
    if p is None and Path(name).is_file():  # a project's own sound, by its file
        try:
            p = json.loads(Path(name).read_text())
        except json.JSONDecodeError as e:
            raise SongError(f"{name}: not valid JSON ({e})")
        if not isinstance(p, dict) or "engine" not in p:
            raise SongError(f"{name}: not a patch (no \"engine\")")
    if p is None:
        raise SongError(f"no patch named {name!r} (oasynth list), and no such file")
    eng = catalog()["engines"].get(p["engine"], {})
    fx = p.get("fx", {}) if isinstance(p.get("fx"), dict) else {}
    out = {"name": name, "engine": p["engine"], "engine_description": eng.get("description", ""), "voices": eng.get("voices"),
           "tags": p.get("tags", []), "description": p.get("description", ""),
           "macros": [{"name": m.get("name"), "value": m.get("value", 0), "targets": m.get("targets", [])} for m in p.get("macros", [])],
           "settings": {k: v for k, v in p.items() if k not in PATCH_META and k != "fx"},
           "effects": fx}
    if p.get("kit"):
        out["kit"] = p["kit"]
    if eng.get("notes"):
        out["notes"] = eng["notes"]
    return out


def engines():
    """The engines: {name: {"description", "voices", "patches": count, "notes": drum names}}."""
    count = Counter(p["engine"] for p in _all_patches().values())
    out = {}
    for name, e in catalog()["engines"].items():
        out[name] = {"description": e.get("description", ""), "voices": e.get("voices"), "patches": count.get(name, 0)}
        if e.get("notes"):
            out[name]["notes"] = e["notes"]
    return out


def engine(name):
    """One engine: its description and every synthesis parameter (range or choices, unit, default, help, role), to
    use in a track's "set" or in an automation."""
    e = catalog()["engines"].get(name)
    if e is None:
        raise SongError(f"no engine named {name!r} ({', '.join(catalog()['engines'])})")
    out = {"name": name, "description": e.get("description", ""), "voices": e.get("voices"),
           "params": {n: _param(d) for n, d in e["params"].items()}}
    if e.get("notes"):
        out["notes"] = e["notes"]
    return out


def effects():
    """The effects of a strip, a bus or the master, in their usual order: {id: {"on": how it is switched on,
    "params": {short name: ...}}}; the short names are the keys of an "fx" entry and of "EFFECT.NAME" automation."""
    g = catalog()["global"]["params"]
    out = {}
    for e in _engine.effects():
        params = {}
        for token in e["prefix"].split():
            for n, d in g.items():
                if token.endswith("_") and n.startswith(token):
                    params[n[len(token):]] = _param(d)
                elif n == token:
                    params[n] = _param(d)
        out[e["id"]] = {"on": f"{e['enable']} = {e['on']} (naming the effect in fx does it)", "params": params}
    return out


def group(name):
    """A group of the catalog: "mixer" (routing of a strip or a bus), "part" (a track's strip in the engine),
    "modulation" (macros, LFOs, MSEGs, routes of a track), "global" (master and effects by their full names)."""
    c = catalog()
    if name not in ("mixer", "part", "modulation", "global"):
        raise SongError(f"no group named {name!r} (mixer, part, modulation, global)")
    return {"name": name, "description": c[name].get("description", ""), "params": {n: _param(d) for n, d in c[name]["params"].items()}}


def song_format():
    """The song format, key by key."""
    return {"version": VERSION, "limits": {"tracks": MAX_TRACKS, "buses": MAX_BUSES}, **FORMAT}


def overview():
    """The map, in one call: what there is, how much of it, and where to ask for more."""
    tags = Counter(t for p in _all_patches().values() for t in p.get("tags", []))
    return {
        "oasynth": VERSION,
        "what": "songs as JSON rendered by a synthesizer engine: tracks (an instrument each), a mixing desk, patterns, "
                "sections, automation; deterministic render; a listening report in numbers",
        "limits": {"tracks": _engine.tracks(), "buses": _engine.buses(), "sample_rate": 48000},
        "engines": {n: {"description": e["description"].split(";")[0][:160], "patches": e["patches"]} for n, e in engines().items()},
        "patches": len(_all_patches()),
        "tags": dict(tags.most_common()),
        "effects": list(effects()),
        "more": {
            "oasynth list --tag bass --json": "patches, filtered by --engine, --tag, --search",
            "oasynth describe PATCH --json": "a patch: macros, settings, effects, drum names",
            "oasynth describe ENGINE --json": "an engine's synthesis parameters",
            "oasynth describe effects|mixer|part|modulation|global --json": "effects and the other parameter groups",
            "oasynth describe format --json": "the song format, key by key (oasynth guide: the same with examples)",
            "oasynth describe SONG.json --json": "the structure of a song already written",
            "oasynth audition PATCH": "a patch played alone, measured: level, bands, attack, length",
            "oasynth validate SONG.json": "check a song",
            "oasynth render SONG.json --report": "the WAV file and the listening report",
        },
    }


def _span(notes):
    midi = [n for n in notes if isinstance(n, int)]
    names = [n for n in notes if not isinstance(n, int)]
    return sorted(set(names), key=names.index)[:16] + sorted(set(midi))[:16]


def _bars(beats, per_bar):
    """Bars (1-based, within a section) that hold a note, as ranges: "1-4, 7"."""
    bars = sorted({int(b // per_bar) + 1 for b in beats})
    out, i = [], 0
    while i < len(bars):
        j = i
        while j + 1 < len(bars) and bars[j + 1] == bars[j] + 1:
            j += 1
        out.append(str(bars[i]) if i == j else f"{bars[i]}-{bars[j]}")
        i = j + 1
    return ", ".join(out)


def _curve(a):
    pts = a.get("points", [])
    ends = f"{pts[0][1]:g} -> {pts[-1][1]:g} over beats {pts[0][0]:g}-{pts[-1][0]:g}" if pts else ""
    vals = [p[1] for p in pts]
    span = f", between {min(vals):g} and {max(vals):g}" if len(pts) > 2 else ""
    return f"{a.get('track') or a.get('bus') or 'master'}.{a.get('param')}: {ends}{span} ({len(pts)} points)"


def song_structure(song):
    """A song already written, as a composer reads it: the tracks and where they go (with what was set on them), the
    patterns, and for each section what each track plays and in which bars it has notes, and the automation."""
    if not isinstance(song, Song):
        raise SongError("a Song is expected (load_song)")
    spb = 60.0 / song.bpm
    tracks = {}
    for name, t in song.tracks.items():
        p = t["patch"]
        tracks[name] = {"patch": p.get("name", "?"), "engine": p.get("engine"), "level": t["level"], "trim": t["trim"], "pan": t["pan"],
                        "out": t["out"], "sends": t["sends"], "fx": [{n: s} for n, s in t["fx"]], "key": t["key"],
                        "macros": t["macros"], "set": t["set"], "notes": sum(1 for n in song.notes if n[0] == name)}
    sections = []
    for i, s in enumerate(song.sections):
        raw = song.data["sections"][i]
        playing = {}
        for name, what in raw.get("play", {}).items():
            beats = [n[1] - s["start"] for n in song.notes if n[0] == name and s["start"] <= n[1] < s["start"] + s["beats"]]
            playing[name] = {"play": what, "notes": len(beats), "bars": _bars(beats, song.beats_per_bar)}
        sections.append({"name": s["name"], "start_bar": s["start"] / song.beats_per_bar + 1, "bars": s["beats"] / song.beats_per_bar,
                         "start_s": round(s["start"] * spb, 2), "tracks": playing,
                         "automation": [_curve(a) for a in raw.get("automation", [])]})
    return {
        "name": song.name, "bpm": song.bpm, "beats_per_bar": song.beats_per_bar, "bars": song.beats / song.beats_per_bar,
        "seconds": round(song.seconds, 2), "tracks": tracks,
        "buses": {n: {"level": b["level"], "fx": [{x: s} for x, s in b["fx"]], "key": b["key"]} for n, b in song.buses.items()},
        "master": {"level": song.master["level"], "fx": [{x: s} for x, s in song.master["fx"]]},
        "patterns": {n: {"beats": p.length, "notes": len(p.events), "pitches": _span([e[0] for e in p.events])}
                     for n, p in song.patterns.items() if n != "-"},
        "sections": sections,
        "automation": [_curve(a) for a in song.data.get("automation", [])],
    }
