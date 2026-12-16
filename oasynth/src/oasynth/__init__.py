"""oasynth — songs as JSON, rendered by the OASynth engine.

    from oasynth import load_song, render, analyze
    song = load_song("song.json")
    audio = render(song)                 # numpy array, frames x 2, at audio.sr
    report = analyze(audio.samples, audio.sr)

The format is described in guide.md (`oasynth guide`).
"""
from .song import Song, SongError, load_song
from .render import Audio, render, write_wav
from .player import Player
from .analyze import analyze
from .audition import audition
from . import info

__version__ = "0.1.0"
__all__ = ["Song", "SongError", "load_song", "Audio", "Player", "render", "write_wav", "analyze", "audition", "info"]
