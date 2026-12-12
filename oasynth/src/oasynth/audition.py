"""A patch played alone and measured, so a composer knows a sound before it uses it: how loud it is, where its
energy sits, how fast it speaks and how long it rings, note by note."""
import math

import numpy as np

from . import info
from .analyze import analyze
from .render import render
from .song import Song, SongError

NOTE_BEATS, BPM = 2.0, 120.0


def _note_stats(x, sr, held_s):
    """Peak, attack (time to 90 % of the peak of the 5 ms envelope), length (until 40 dB under the peak) and
    brightness of one note; x: frames x 2, the note from its start with the silence after it."""
    mono = np.mean(x, axis=1).astype(np.float64)
    w = max(1, int(0.005 * sr))
    k = len(mono) // w
    if k < 2:
        return None
    env = np.sqrt(np.mean(mono[:k * w].reshape(k, w) ** 2, axis=1))
    peak = float(env.max())
    if peak < 1e-5:
        return {"silent": True}
    top = int(np.argmax(env >= 0.9 * peak))
    above = np.nonzero(env > peak * 0.01)[0]
    power = np.abs(np.fft.rfft(mono)) ** 2  # no window: a click at the first sample counts in full
    freqs = np.fft.rfftfreq(len(mono), 1.0 / sr)
    power[freqs < 15.0] = 0.0
    held = mono[:max(1, int(held_s * sr))]
    return {"peak_dbfs": round(20 * math.log10(float(np.max(np.abs(x)))), 1),
            "rms_dbfs": round(20 * math.log10(math.sqrt(float(np.mean(held ** 2))) + 1e-12), 1),
            "attack_ms": round(top * 5.0, 0), "length_s": round((above[-1] + 1) * 0.005, 2),
            "rings_past_window": bool(above[-1] >= k - 2),
            "centroid_hz": round(float(np.sum(freqs * power) / np.sum(power)), 0),
            "loudest_hz": round(float(freqs[int(np.argmax(power))]), 1)}


def audition(patch_name, notes=None, velocity=100, sample_rate=48000, macros=None, settings=None, held_beats=NOTE_BEATS,
             tail_s=3.0):
    """Plays a patch alone and measures it, nothing normalized, no master. Each note is played on its own, from
    silence (so a mono patch or a long tail never colours the next one), held `held_beats` beats at 120 BPM (2: one
    second) and followed by `tail_s` seconds. notes: names ("C2", "kick"), a chord as "A3+C4+E4"; by default the
    engine's drum names, or C2, C3, C4. macros and settings: as a track's "macros" and "set", to hear the patch as
    it will be played. Returns (Audio of the notes one after the other, report)."""
    p = info.patch(patch_name)
    if notes is None:
        notes = list(p["notes"]) if p.get("notes") else ["C2", "C3", "C4"]
    if not notes:
        raise SongError("at least one note is expected")
    spb = 60.0 / BPM
    held_s = held_beats * spb
    track = {"patch": patch_name, "macros": macros or {}, "set": settings or {}}
    per, parts, warnings, sr = {}, [], [], sample_rate
    for n in notes:
        events = [[int(x) if x.lstrip("-").isdigit() else x, 0, held_beats, velocity] for x in str(n).split("+")]
        song = Song({"oasynth": 1, "name": patch_name, "bpm": BPM, "tracks": {"a": track},
                     "master": {"normalize": False, "tail": tail_s},
                     "patterns": {"p": {"events": events, "length": max(held_beats, 1.0)}},
                     "sections": [{"name": "audition", "bars": max(held_beats / 4.0, 0.25), "play": {"a": "p"}}]})
        a = render(song, sample_rate=sample_rate, master=False)
        sr = a.sr
        parts.append(a.samples)
        per[str(n)] = _note_stats(a.samples, a.sr, held_s)
        warnings += a.info["warnings"]
    samples = np.concatenate(parts)
    r = analyze(samples, sr)
    report = {"patch": patch_name, "engine": p["engine"], "velocity": velocity, "held_s": held_s, "tail_s": tail_s,
              "macros": macros or {}, "set": settings or {},
              "level": {k: r[k] for k in ("peak_dbfs", "rms_dbfs", "loudness_lufs")}, "bands_dbfs": r["bands_dbfs"],
              "stereo": r["stereo"], "notes": per, "warnings": list(dict.fromkeys(warnings)),
              "reading": "each note alone from silence; loudest_hz is the strongest partial, not always the note "
                         "(an oscillator an octave down, a filter peak); rings_past_window: the tail is longer than tail_s"}
    from .render import Audio
    return Audio(samples, sr, {"warnings": report["warnings"]}), report
