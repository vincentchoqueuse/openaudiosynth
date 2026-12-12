"""The oasynth command: list the sounds, describe one, check a song, render it, and report on what was rendered."""
import argparse
import json
import sys
import wave
from pathlib import Path

import numpy as np

from . import _engine, paths
from .analyze import analyze
from .render import render, write_wav
from .song import SongError, load_song


def _catalog():
    f = paths.catalog_file()
    if not f:
        raise SongError("the catalog of parameters (catalog.json) was not found")
    return json.loads(f.read_text())


def _patches():
    d = paths.patches_dir()
    for f in sorted(d.glob("*.json")) if d else []:
        try:
            p = json.loads(f.read_text())
        except json.JSONDecodeError:
            continue
        if isinstance(p, dict) and "engine" in p:
            yield f.stem, p


def _param_line(name, d):
    rng = d.get("values") or d.get("labels") or d.get("range")
    unit = f" {d['unit']}" if d.get("unit") else ""
    return f"  {name:<26} {json.dumps(rng)}{unit}, default {json.dumps(d.get('default'))}: {d.get('help', '')}"


def cmd_list(a):
    rows = [(n, p) for n, p in _patches()
            if (not a.engine or p["engine"] == a.engine) and (not a.tag or a.tag in p.get("tags", []))
            and (not a.search or a.search.lower() in (n + " " + p.get("description", "")).lower())]
    if a.json:
        print(json.dumps([{"name": n, "engine": p["engine"], "tags": p.get("tags", []), "description": p.get("description", "")}
                          for n, p in rows], indent=1))
        return 0
    for n, p in rows:
        print(f"{n:<34} {p['engine']:<8} {','.join(p.get('tags', [])):<28} {p.get('description', '')[:110]}")
    print(f"{len(rows)} patches (oasynth describe NAME for its macros; --engine, --tag, --search to filter)")
    return 0


def cmd_describe(a):
    cat = _catalog()
    what = a.what
    if what == "effects":
        g = cat["global"]["params"]
        for e in _engine.effects():
            print(f"{e['id']}  (on: {e['enable']} = {e['on']})")
            for t in e["prefix"].split():
                for n, d in g.items():
                    if (t.endswith("_") and n.startswith(t)) or n == t:
                        print(_param_line(n[len(t):] if t.endswith("_") and n != t else n, d))
        return 0
    if what in ("mixer", "part", "modulation", "global"):
        print(cat[what].get("description", ""))
        for n, d in cat[what]["params"].items():
            print(_param_line(n, d))
        return 0
    if what in cat["engines"]:
        e = cat["engines"][what]
        print(f"{what}: {e.get('description', '')}")
        for n, d in e["params"].items():
            print(_param_line(n, d))
        return 0
    for n, p in _patches():
        if n == what:
            print(f"{n} ({p['engine']}): {p.get('description', '')}")
            print(f"tags: {', '.join(p.get('tags', []))}")
            for m in p.get("macros", []):
                targets = ", ".join(f"{t.get('param')} {t.get('from')}..{t.get('to')}" for t in m.get("targets", []))
                print(f"  macro {m.get('name')!r} (0..1, now {m.get('value', 0)}): {targets}")
            if not p.get("macros"):
                print("  no macro: automate its parameters by name (oasynth describe " + p["engine"] + ")")
            return 0
    raise SongError(f"{what!r} is not a patch, an engine ({', '.join(cat['engines'])}), or one of: effects, mixer, part, "
                    "modulation, global")


def cmd_validate(a):
    song = load_song(a.song)
    out = render(song, duration=min(2.0, song.seconds))  # sets everything up: the engine checks the names and values
    print(json.dumps({"ok": True, **song.summary(), "warnings": out.info["warnings"]}, indent=1))
    return 0


def _sections(song):
    spb = 60.0 / song.bpm
    return [{"name": s["name"], "start_s": round(s["start"] * spb, 3), "seconds": s["beats"] * spb} for s in song.sections]


def cmd_render(a):
    song = load_song(a.song)
    out_path = Path(a.out) if a.out else Path(a.song).with_suffix(".wav")
    audio = render(song, sample_rate=a.rate, duration=a.duration)
    write_wav(out_path, audio.samples, audio.sr)
    result = {"wav": str(out_path), **audio.info}
    stems = None
    if a.stems or a.report:
        stems = {}
        for name in song.tracks:
            s = render(song, sample_rate=a.rate, duration=a.duration, only=name)
            s.samples *= np.float32(10.0 ** (audio.info["gain_db"] / 20.0) / 10.0 ** (s.info["gain_db"] / 20.0))
            stems[name] = s.samples
            if a.stems:
                p = out_path.with_name(f"{out_path.stem}_{name}.wav")
                write_wav(p, s.samples, s.sr)
                result.setdefault("stems", []).append(str(p))
    if a.report:
        result["report"] = analyze(audio.samples, audio.sr, stems=stems, sections=_sections(song))
    print(json.dumps(result, indent=1))
    return 0


def _read_wav(path):
    with wave.open(str(path), "rb") as w:
        ch, width, sr, n = w.getnchannels(), w.getsampwidth(), w.getframerate(), w.getnframes()
        raw = w.readframes(n)
    if width == 2:
        x = np.frombuffer(raw, dtype="<i2").astype(np.float64) / 32768.0
    elif width == 3:
        b = np.frombuffer(raw, dtype=np.uint8).reshape(-1, 3).astype(np.int32)
        x = ((b[:, 0] | (b[:, 1] << 8) | (b[:, 2] << 16)) << 8 >> 8).astype(np.float64) / 8388608.0
    elif width == 4:
        x = np.frombuffer(raw, dtype="<i4").astype(np.float64) / 2147483648.0
    else:
        raise SongError(f"{path}: {8 * width}-bit WAV files are not read (16, 24 or 32-bit PCM)")
    return x.reshape(-1, ch)[:, :2], sr


def cmd_analyze(a):
    path = Path(a.file)
    if path.suffix.lower() == ".json":
        song = load_song(path)
        audio = render(song)
        gain = 10.0 ** (audio.info["gain_db"] / 20.0)
        stems = {}
        for name in song.tracks:
            s = render(song, only=name)
            stems[name] = s.samples * np.float32(gain / 10.0 ** (s.info["gain_db"] / 20.0))
        report = analyze(audio.samples, audio.sr, stems=stems, sections=_sections(song))
        report["render"] = audio.info
    else:
        try:
            x, sr = _read_wav(path)
        except (wave.Error, FileNotFoundError) as e:
            raise SongError(f"{path}: {e}")
        report = analyze(x, sr)
    print(json.dumps(report, indent=1))
    return 0


def cmd_guide(a):
    print((Path(__file__).parent / "guide.md").read_text())
    return 0


def main(argv=None):
    ap = argparse.ArgumentParser(prog="oasynth", description="Songs as JSON, rendered by the OASynth engine.")
    sub = ap.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("list", help="the bundled patches")
    p.add_argument("--engine"), p.add_argument("--tag"), p.add_argument("--search"), p.add_argument("--json", action="store_true")
    p.set_defaults(fn=cmd_list)
    p = sub.add_parser("describe", help="a patch (its macros), an engine (its parameters), effects, mixer, part, modulation, global")
    p.add_argument("what")
    p.set_defaults(fn=cmd_describe)
    p = sub.add_parser("validate", help="check a song without rendering it whole")
    p.add_argument("song")
    p.set_defaults(fn=cmd_validate)
    p = sub.add_parser("render", help="render a song to a WAV file")
    p.add_argument("song"), p.add_argument("-o", "--out"), p.add_argument("--rate", type=int, default=48000)
    p.add_argument("--duration", type=float, help="exact length in seconds")
    p.add_argument("--stems", action="store_true", help="also one file per track")
    p.add_argument("--report", action="store_true", help="also the listening report")
    p.set_defaults(fn=cmd_render)
    p = sub.add_parser("analyze", help="the listening report of a WAV file, or of a song (with its tracks compared)")
    p.add_argument("file")
    p.set_defaults(fn=cmd_analyze)
    p = sub.add_parser("guide", help="the song format")
    p.set_defaults(fn=cmd_guide)
    a = ap.parse_args(argv)
    try:
        return a.fn(a)
    except (SongError, _engine.EngineError, FileNotFoundError) as e:
        print(f"error: {e}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
