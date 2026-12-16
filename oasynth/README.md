# oasynth

Songs as JSON, rendered by the OASynth engine: instruments, a mixing desk (strips, buses, sends, sidechain),
automation, and a listening report in numbers.

```sh
just build                     # builds the engine's shared library (build-host/oasynth/)
.venv/bin/pip install -e oasynth
.venv/bin/oasynth guide        # the song format
.venv/bin/oasynth list --tag bass
.venv/bin/oasynth render oasynth/examples/first_light.json --report
```

From Python:

```python
from oasynth import load_song, render, write_wav, analyze
audio = render(load_song("song.json"))
write_wav("song.wav", audio.samples, audio.sr)
print(analyze(audio.samples, audio.sr)["findings"])
```

## Playing live

`Player` is the loop of `render()` in an object: it plays a song block after block and is steered while it plays.
`render()` is a `Player` run from start to end, then the fades and the normalization.

```python
from oasynth import Player, load_song
p = Player(load_song("song.json"), 48000)
x = p.render(256)                 # frames x 2, float32; any number of frames per call
p.mute("bass"); p.mute("bass", False)
p.solo("lead"); p.solo(None)      # the others muted, their sidechain keys kept (a stem)
p.swap(load_song("song_v2.json"), p.next_bar())
p.seek(32.0)                      # beats
p.position()                      # beat, bar, section, tracks sounding, pending swap, done
p.warnings
```

- **Any chunk size.** The curves are read and the notes sent on a fixed grid of 128 frames, whatever the size of
  the calls: a song played in 7, 128, 4096 and 333 frames at a time is the same to the sample as `render()`
  (without its fades and normalization).
- **seek(beat)** starts the engine again at that beat: no note or tail of before, the curves at their value there
  from the first block. It is the same as a song that would begin at that beat. It takes 7 to 14 ms on graphite,
  more than one 256-frame block: do it between renders with a few blocks buffered, not inside a tight callback.
- **mute / solo** go through the faders, 5 ms: about -100 dB under the mix without the track after 50 ms, exactly
  that mix after 200 ms. What a muted track sent to a bus rings out there, as on a console. Set before the first
  render, they start the song muted (a solo is then the stem of `render(only=...)`).
- **swap(song, at_beat)**: the new version is checked and prepared in the call (about 8 ms for an 11-track song,
  on a spare instance: an error raises there, never while playing). The render that reaches the beat (rounded up
  to the grid) applies it in under 1 ms. Same name, same patch, same effects and same named settings: the track
  keeps its voices and tails, and its other settings move (level, pan, sends, macros, settings' values). A changed
  track is reset and takes its patch again. A note that is not in the new song stops at the swap; one that is goes
  on to its new end. Swapping in the same song changes nothing, to the sample.
- **Level.** `render()` normalizes on the whole song; live, nothing can. `Player(gain_db=...)` applies a fixed gain:
  give it `render(song).info["gain_db"]` to sound as loud as the rendered WAV (graphite renders in 2.5 s). Left at
  0, the level is the engine's, before normalization, and the remaining gap to the WAV is exactly that number.
  The master's fades are not applied live.
- **Real time.** On graphite (11 tracks, buses, master chain) a 256-frame call takes 0.22 ms in the median and
  0.34 ms at the 99th percentile, against a budget of 5.33 ms. Python is not hard real time: a rare call can take a
  few milliseconds (the garbage collector, the system), so a server should keep a few blocks ahead in a ring buffer.
- Not thread-safe: call it from one thread (the audio one), or steer it between two renders.

The package calls the engine through `host/oasynth.h` (ctypes). In a checkout it finds the library, the patches
and the kits in the source tree; `OASYNTH_HOME` points it to another folder holding `lib/`, `patches/`, `kits/`
and `catalog.json`. Tests: `.venv/bin/python -m unittest discover oasynth/tests`.
