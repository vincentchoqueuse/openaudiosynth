"""The oasynth command: list the sounds, describe one, check a song, render it, and report on what was rendered."""
import argparse
import json
import sys
import wave
from pathlib import Path

import numpy as np

from . import _engine, info
from .analyze import analyze
from .audition import audition
from .render import render, write_wav
from .song import SongError, load_song


def _out(a, data, text):
    """The data as JSON (--json), or as text for a reader."""
    if getattr(a, "json", False):
        print(json.dumps(data, indent=1))
    else:
        print(text(data) if callable(text) else text)
    return 0


def _param_lines(params):
    lines = []
    for name, d in params.items():
        rng = d.get("choices") or d.get("range")
        unit = f" {d['unit']}" if d.get("unit") else ""
        lines.append(f"  {name:<26} {json.dumps(rng)}{unit}, default {json.dumps(d.get('default'))}: {d.get('help', '')}")
    return lines


def cmd_info(a):
    def text(o):
        lines = [o["what"], f"limits: {o['limits']}", f"{o['patches']} patches; engines:"]
        lines += [f"  {n:<8} {e['patches']:>3} patches  {e['description']}" for n, e in o["engines"].items()]
        lines += ["tags: " + ", ".join(f"{t} {c}" for t, c in o["tags"].items()), "effects: " + ", ".join(o["effects"]), "more:"]
        lines += [f"  {cmd:<62} {what}" for cmd, what in o["more"].items()]
        return "\n".join(lines)
    return _out(a, info.overview(), text)


def cmd_list(a):
    rows = info.patches(a.engine, a.tag, a.search)

    def text(rows):
        lines = [f"{r['name']:<34} {r['engine']:<8} {','.join(r['tags']):<28} {r['description'][:110]}" for r in rows]
        return "\n".join(lines + [f"{len(rows)} patches (oasynth describe NAME for its macros; --engine, --tag, --search to filter)"])
    return _out(a, rows, text)


def cmd_describe(a):
    what = a.what
    if what == "effects":
        return _out(a, info.effects(), lambda fx: "\n".join(
            line for n, e in fx.items() for line in [f"{n}  (on: {e['on']})"] + _param_lines(e["params"])))
    if what == "format":
        return _out(a, info.song_format(), lambda f: "\n".join(
            line for part, keys in f.items() if isinstance(keys, dict) and part != "limits"
            for line in [f"{part}:"] + [f"  {k:<14} {v}" for k, v in keys.items()]))
    if what in ("mixer", "part", "modulation", "global"):
        return _out(a, info.group(what), lambda g: "\n".join([g["description"]] + _param_lines(g["params"])))
    if what in info.engines():
        return _out(a, info.engine(what), lambda e: "\n".join(
            [f"{e['name']}: {e['description']}"] + ([f"notes: {e['notes']}"] if e.get("notes") else []) + _param_lines(e["params"])))
    if what.endswith(".json") and Path(what).is_file() and "oasynth" in json.loads(Path(what).read_text()):
        return _out(a, info.song_structure(load_song(what)), lambda s: json.dumps(s, indent=1))
    try:
        p = info.patch(what)
    except SongError:
        raise SongError(f"{what!r} is not a patch, an engine ({', '.join(info.engines())}), a song file, or one of: effects, "
                        "format, mixer, part, modulation, global") from None

    def text(p):
        lines = [f"{p['name']} ({p['engine']}): {p['description']}", f"tags: {', '.join(p['tags'])}"]
        for m in p["macros"]:
            targets = ", ".join(f"{t.get('param')} {t.get('from')}..{t.get('to')}" for t in m["targets"])
            lines.append(f"  macro {m['name']!r} (0..1, now {m['value']}): {targets}")
        if not p["macros"]:
            lines.append(f"  no macro: automate its parameters by name (oasynth describe {p['engine']})")
        if p.get("notes"):
            lines.append(f"  notes: {', '.join(p['notes'])}")
        if p["effects"]:
            lines.append(f"  its own effects: {', '.join(p['effects'])}")
        return "\n".join(lines)
    return _out(a, p, text)


def cmd_audition(a):
    audio, report = audition(a.patch, a.notes.split() if a.notes else None, a.velocity)
    if a.out:
        write_wav(a.out, audio.samples, audio.sr)
        report["wav"] = a.out
    print(json.dumps(report, indent=1))
    return 0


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
    p = sub.add_parser("info", help="the map: engines, patches, tags, effects, and where to ask for more")
    p.add_argument("--json", action="store_true")
    p.set_defaults(fn=cmd_info)
    p = sub.add_parser("list", help="the bundled patches")
    p.add_argument("--engine"), p.add_argument("--tag"), p.add_argument("--search"), p.add_argument("--json", action="store_true")
    p.set_defaults(fn=cmd_list)
    p = sub.add_parser("describe", help="a patch, an engine, a song file, or: effects, format, mixer, part, modulation, global")
    p.add_argument("what"), p.add_argument("--json", action="store_true")
    p.set_defaults(fn=cmd_describe)
    p = sub.add_parser("audition", help="a patch played alone and measured (level, bands, attack, length per note)")
    p.add_argument("patch"), p.add_argument("--notes", help='names separated by spaces: "C2 C3" or "kick snare"')
    p.add_argument("--velocity", type=int, default=100), p.add_argument("-o", "--out", help="also write the WAV file")
    p.set_defaults(fn=cmd_audition)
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
