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
        def text(s):
            lines = [f"{s['name']}: {s['bpm']:g} BPM, {s['bars']:g} bars, {s['seconds']} s"]
            for n, tr in s["tracks"].items():
                extra = "".join(f", {k} {tr[k]}" for k in ("trim", "out", "sends", "fx", "key", "macros", "set") if tr[k] and tr[k] != "master")
                lines.append(f"  track {n:<8} {tr['patch']} ({tr['engine']}), level {tr['level']:g} dB, pan {tr['pan']:g}{extra}")
            for n, b in s["buses"].items():
                lines.append(f"  bus {n:<10} level {b['level']:g} dB, fx {b['fx']}" + (f", key {b['key']}" if b["key"] else ""))
            lines.append(f"  master         level {s['master']['level']:g} dB, fx {s['master']['fx']}")
            for sec in s["sections"]:
                lines.append(f"bars {sec['start_bar']:g}-{sec['start_bar'] + sec['bars'] - 1:g}  {sec['name']} ({sec['start_s']} s)")
                for tr, d in sec["tracks"].items():
                    lines.append(f"    {tr:<8} {d['notes']:>4} notes, bars {d['bars']}  {d['play']}")
                for au in sec["automation"]:
                    lines.append(f"    ~ {au}")
            return "\n".join(lines + [f"~ {au}" for au in s["automation"]])
        return _out(a, info.song_structure(load_song(what)), text)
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


def _pairs(items, what):
    """["Brightness=0.6", "cutoff=800"] as a dict; numbers when they read as numbers."""
    out = {}
    for item in items or []:
        if "=" not in item:
            raise SongError(f"{what} {item!r}: NAME=VALUE is expected")
        k, v = item.split("=", 1)
        try:
            out[k] = float(v)
        except ValueError:
            out[k] = v
    return out


def cmd_audition(a):
    audio, report = audition(a.patch, a.notes.split() if a.notes else None, a.velocity, macros=_pairs(a.macro, "--macro"),
                             settings=_pairs(a.set, "--set"), held_beats=a.beats, tail_s=a.tail)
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


def _stems(song, rate=48000, duration=None):
    """Each track alone as it reaches the master (before the master's level, effects and normalization)."""
    return {name: render(song, sample_rate=rate, duration=duration, only=name, master=False) for name in song.tracks}


def _report(song, audio, stems):
    r = analyze(audio.samples, audio.sr, stems={n: s.samples for n, s in stems.items()}, sections=_sections(song))
    r["stems_note"] = ("each track alone, before the master (its level, effects and normalization): the numbers follow the "
                       "faders; they do not add up to the whole, which the master has changed")
    return r


def cmd_render(a):
    song = load_song(a.song)
    out_path = Path(a.out) if a.out else Path(a.song).with_suffix(".wav")
    audio = render(song, sample_rate=a.rate, duration=a.duration)
    write_wav(out_path, audio.samples, audio.sr)
    result = {"wav": str(out_path), **audio.info}
    if a.stems or a.report:
        stems = _stems(song, a.rate, a.duration)
        if a.stems:
            for name, s in stems.items():
                p = out_path.with_name(f"{out_path.stem}_{name}.wav")
                write_wav(p, s.samples, s.sr)
                result.setdefault("stems", []).append(str(p))
        if a.report:
            result["report"] = _report(song, audio, stems)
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
        report = _report(song, audio, _stems(song))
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
    p.add_argument("--macro", action="append", help="NAME=VALUE, a macro of the patch (repeat for several)")
    p.add_argument("--set", action="append", help="NAME=VALUE, a parameter of the instrument (repeat for several)")
    p.add_argument("--beats", type=float, default=2.0, help="how long each note is held, in beats at 120 BPM (2: one second)")
    p.add_argument("--tail", type=float, default=3.0, help="seconds measured after each note")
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
