"""A patch played alone and measured, so a composer knows a sound before it uses it: how loud it is, where its
energy sits, how fast it speaks and how long it rings, note by note."""
import math

import numpy as np

from . import info
from .analyze import analyze
from .render import render
from .song import Song, SongError

NOTE_BEATS, GAP_BEATS, BPM = 2.0, 2.0, 120.0


def _note_stats(x, sr, held_s):
    """Peak, attack (time to 90 % of the peak of the 5 ms envelope), length (until 40 dB under the peak) and
    brightness of one note; x: frames x 2 from the note's start to the next one."""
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
    spec = np.abs(np.fft.rfft(mono * np.hanning(len(mono))))
    freqs = np.fft.rfftfreq(len(mono), 1.0 / sr)
    power = spec ** 2
    return {"peak_dbfs": round(20 * math.log10(float(np.max(np.abs(x)))), 1),
            "rms_dbfs": round(20 * math.log10(math.sqrt(float(np.mean(mono[:int(held_s * sr)] ** 2))) + 1e-12), 1),
            "attack_ms": round(top * 5.0, 0), "length_s": round((above[-1] + 1) * 0.005, 2),
            "rings_past_window": bool(above[-1] >= k - 2),
            "centroid_hz": round(float(np.sum(freqs * power) / np.sum(power)), 0),
            "loudest_hz": round(float(freqs[int(np.argmax(power))]), 1)}


def audition(patch_name, notes=None, velocity=100, sample_rate=48000):
    """Plays a patch alone, each note held two beats at 120 BPM (1 s) with a second of silence after it, nothing
    normalized. notes: names ("C2", "kick"); by default the engine's drum names, or C2, C3, C4. Returns
    (Audio, report): the report has the patch's own level and bands and one entry per note."""
    p = info.patch(patch_name)
    if notes is None:
        notes = list(p["notes"]) if p.get("notes") else ["C2", "C3", "C4"]
    if not notes:
        raise SongError("at least one note is expected")
    slot = NOTE_BEATS + GAP_BEATS
    events = [[n, i * slot, NOTE_BEATS, velocity] for i, n in enumerate(notes)]
    song = Song({"oasynth": 1, "name": patch_name, "bpm": BPM, "tracks": {"a": {"patch": patch_name}},
                 "master": {"normalize": False, "tail": 0},
                 "patterns": {"p": {"events": events, "length": slot * len(notes)}},
                 "sections": [{"name": "audition", "bars": slot * len(notes) / 4.0, "play": {"a": "p"}}]})
    audio = render(song, sample_rate=sample_rate)
    r = analyze(audio.samples, audio.sr)
    spb = 60.0 / BPM
    per = {}
    for i, n in enumerate(notes):
        a, b = int(i * slot * spb * audio.sr), int((i + 1) * slot * spb * audio.sr)
        per[str(n)] = _note_stats(audio.samples[a:b], audio.sr, NOTE_BEATS * spb)
    report = {"patch": patch_name, "engine": p["engine"], "velocity": velocity, "held_s": NOTE_BEATS * spb,
              "level": {k: r[k] for k in ("peak_dbfs", "rms_dbfs", "loudness_lufs")}, "bands_dbfs": r["bands_dbfs"],
              "stereo": r["stereo"], "notes": per, "warnings": audio.info["warnings"]}
    return audio, report
