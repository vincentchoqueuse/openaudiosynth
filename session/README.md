# oasession: compose by clips and scenes

A **session** describes a piece the way it is composed in a clip-based DAW: instruments and mix, named
progressions, clips that loop on their own length, scenes that launch clips together, and an arrangement that
plays the scenes one after the other. `oasession` checks it and compiles it into an **oasynth song** (format 1),
which `oasynth` renders and measures. The engine keeps the sound, its note effects and its modulators.

```sh
cargo build --release --offline --manifest-path session/Cargo.toml
session/target/release/oasession check  my.session.json     # errors and warnings
session/target/release/oasession compile my.session.json    # writes my.session.song.json
session/target/release/oasession render my.session.json -o out.wav --report   # through oasynth
session/target/release/oasession import song.json -o my.session.json          # an oasynth song as a session
session/target/release/oasession schema                     # the format as a JSON Schema
```

## The format (version 0)

The JSON Schema (`oasession schema`) is the reference: it is generated from the types of `src/model.rs` and
carries their documentation. In short:

- `tracks`, `buses`, `master`: oasynth's own, unchanged (`oasynth info`).
- `harmony`: `{"NAME": {"length": beats, "changes": [{"at": beat, "chord": ["G3","Ab3","C4"], "bass": "F2"}]}}`.
  The beat of a change is the beat it belongs to.
- `clips`: `{"NAME": {"track": ..., "length": beats, <one source>, "envelopes": [...], "lfos": [...]}}`. The source
  is written notes (`events`, `grid`, `phrase`) or generated from a progression: `chords`, `bass`, `line`, each
  with a `rhythm` (`{"every": 3, "cycle": 32}`, `{"euclid": 5, "cycle": 16, "rotate": 2}`, `{"steps": [...]}`).
  A change sounds from the clip's last strike before its beat (`early`, 0.75 beat by default); a bass `follow`s
  the chords' rhythm to change with them.
- `scenes`: `{"NAME": {"clips": {"TRACK": "CLIP" or ["CLIP", "CLIP"]}, "automation": [...], "lfos": [...]}}`.
- `arrangement`: `[{"scene": ..., "bars": 16, "enter": {"TRACK": bars late}, "clips": {...}, "without": [...],
  "automation": [...], "lfos": [...]}]`.
- `automation_scope`: `"entry"` (default) starts every automated setting from its base value at each entry, so
  nothing leaks; `"song"` holds values, as oasynth does.

Each setting has one source per entry (a clip envelope, a clip or scene LFO, a scene's or the entry's curve); two
are an error that names both. Unknown keys are errors.

## Why Rust

`~/Code/oahub`, the live sequencer, is in Rust and has clips and scenes too: a session may one day be played live
on the boards from the same types. The measures stay in Python (`oasynth analyze`).
