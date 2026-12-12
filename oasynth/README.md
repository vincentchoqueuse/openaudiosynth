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

The package calls the engine through `host/oasynth.h` (ctypes). In a checkout it finds the library, the patches
and the kits in the source tree; `OASYNTH_HOME` points it to another folder holding `lib/`, `patches/`, `kits/`
and `catalog.json`. Tests: `.venv/bin/python -m unittest discover oasynth/tests`.
