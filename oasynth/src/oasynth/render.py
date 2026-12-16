"""Renders a song from start to end through the player (player.py), then its fades and its normalization."""
import math
import wave
from dataclasses import dataclass, field

import numpy as np

from .player import Player
from .song import SongError  # noqa: F401 (render raises it)


@dataclass
class Audio:
    samples: np.ndarray           # frames x 2, float32
    sr: int
    info: dict = field(default_factory=dict)  # the gain applied, the peak before it, the engine's warnings

    @property
    def seconds(self):
        return len(self.samples) / self.sr


def render(song, sample_rate=48000, duration=None, only=None, master=True):
    """Renders a song. duration: its exact length in seconds (cut with a fade, or silence added); by default the
    song then its tail. only: a track's name, to hear it alone (a stem: the others muted, their sidechain keys
    kept). master: False leaves out the master's level, effects and normalization and the master's automation: what
    reaches the master, as it is before the master changes it (a stem's true level). Returns an Audio."""
    sr = int(sample_rate)
    natural = song.seconds + song.master["tail"]
    total = int(round((duration if duration else natural) * sr))
    with Player(song, sr, only=only, master=master) as p:
        x = p.render(total)
        warnings = p.warnings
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
