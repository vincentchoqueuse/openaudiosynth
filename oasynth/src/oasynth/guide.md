# oasynth: the song format

A song is one JSON file. `oasynth render song.json` makes `song.wav`; `--report` adds a listening report in
numbers; `oasynth analyze song.json` gives the report alone. Rendering is deterministic: the same file gives the
same samples.

```json
{
  "oasynth": 1,
  "name": "sketch", "bpm": 122, "beats_per_bar": 4, "swing": 0,
  "tracks":   { "bass": { "patch": "mono_warm_sub_bass", "level": -6 } },
  "buses":    { "space": { "fx": [ { "reverb": { "mix": 1 } } ] } },
  "master":   { "fx": [ { "limiter": {} } ] },
  "patterns": { "line": { "notes": "A1 - A1 C2" } },
  "sections": [ { "name": "intro", "bars": 4, "play": { "bass": "line" } } ]
}
```

## What there is to compose with

Every answer exists as text and, with `--json`, as data (`oasynth.info` gives the same from Python):

| command | what it tells |
| --- | --- |
| `oasynth info` | the map: engines, number of patches, tags, effects, limits, and these commands |
| `oasynth list --engine mono --tag bass --search warm` | the patches: name, engine, tags, description, macros |
| `oasynth describe PATCH` | a patch: its macros and what they move, its settings, its own effects, drum names |
| `oasynth describe ENGINE` | an engine's synthesis parameters: range or choices, unit, default, help |
| `oasynth describe effects` | every effect and its settings |
| `oasynth describe mixer`, `part`, `modulation`, `global` | the other groups of parameters |
| `oasynth describe format` | this format, key by key |
| `oasynth describe SONG.json` | a song already written: tracks, routing, patterns, sections, automation |
| `oasynth audition PATCH --notes "C2 A3+C4+E4"` | the patch played alone and measured, each note (or chord) on its own from silence: level, bands, attack, length, brightness, strongest partial. `--macro Brightness=0.8`, `--set glide=0.04`, `--beats 0.25` (a sixteenth at 120 BPM) play it as the song will; `-o` writes the WAV. PATCH may be a file: a project's own sound (`sounds/mine.json`), which a song names relative to its own folder (`"patch": "../sounds/mine.json"`); `describe` reads it too |

An audition tells what a description cannot: how loud a patch is next to another, whether a bass has its weight at
30 Hz or at 60, whether a sound rings past the note.

A song can bring its own samples: `"kit_dirs": ["samples"]` lists folders, relative to the song's file, where the
kits its patches name (`"kit": "NAME"`: `NAME.oidk`, or a folder `NAME` of WAV files) are looked for after the
bundled ones; `OASYNTH_KITS` (folders separated by `:`) adds more for every song. A kit is known by its name for the
whole run: give a song's kits names of their own.

## Tracks (16 at most)

One track is one instrument and one strip of the mixing desk.

| key | meaning |
| --- | --- |
| `patch` | a bundled patch's name, a patch file next to the song, or the patch itself as an object |
| `level` | dB, -60 .. 12 (0) |
| `trim` | dB added to the level and to every point of a level automation of this track: moves the whole track without rewriting its curves |
| `humanize_ms`, `humanize_velocity` | each note a little early or late (about so many ms) and a little louder or softer (up to so much velocity); random but the same at every render. 3 to 8 ms and 6 to 15 on hats, percussion and plucks; leave the kick and the sub at 0 |
| `pan` | -1 left .. 1 right |
| `mute` | true or false |
| `out` | `"master"` (default) or a bus's name |
| `sends` | `{ "space": 0.3 }`: how much of the track also goes to a bus (0 .. 1, after the fader) |
| `fx` | the strip's effects, see below. A patch's own effects (its echo, its reverb) are these same effects on this same strip, already set by the patch: a setting written here replaces the patch's, it does not add a second effect |
| `key` | another track's name: the compressor of this strip listens to that track (sidechain), even if it is muted |
| `macros` | `{ "Brightness": 0.2 }`: the patch's macros by name, 0 .. 1 |
| `set` | `{ "cutoff": 800 }`: any parameter of the instrument, in its units, over the patch |
| `transpose` | semitones |

## Buses (4 at most) and master

A bus has `level`, `mute`, `fx`, `key`. It receives the tracks sent to it and goes to the master.
The master has `level` (dB), `fx`, `tail` (seconds rendered after the last section, 3), `fade_in`, `fade_out`
(seconds), and `normalize` (the peak in dBFS the file is brought to, -1; `false` to leave the level alone).

## Effects

`fx` is a list, played in that order; each entry names an effect and its settings. Naming an effect switches it on.

```json
"fx": [ { "eq": { "low_gain": -6 } }, { "comp": { "threshold": -20, "ratio": 4 } }, "reverb" ]
```

The effects and their settings: `oasynth describe effects`. Values are in physical units (dB, Hz, seconds) or one
of the labels listed. A wrong name or value is an error that says where; a value out of range is clamped with a
warning.

## Patterns

A pattern is a few notes over a length in beats. Three ways to write one:

- `"notes"`: a phrase, one token per step (`"step"`: 0.25 beat by default, a sixteenth). `C2` a note, `-` a rest,
  `_` holds the note before it, `A2+C3+E3` a chord, `|` is ignored (a bar line for the eye). After a note: `!`
  accent, `?` soft, `~` slide into the next step (a mono instrument glides).
- `"grid"`: rows of steps for drums, `{ "kick": "x...x...", "chat": "..x...X." }`: `x` hit, `X` accent, `o` soft,
  `.` rest. Note names take sharps and flats (`F#3`, `Bb1`). Row names are the instrument's drum names (kick, snare, clap, rim, chat, ohat, ltom, mtom, htom,
  cymbal, cowbell, clave) or notes.
- `"events"`: `[[note, start, length, velocity], ...]` in beats, for free timing; the note is a name or a MIDI
  number.

A pattern written as `events` ends with its last note unless `length` says otherwise: give `"length": 16` to a
four-bar chord, or it repeats early and drifts.

Options: `step`, `velocity` (1 .. 127, 100), `gate` (the part of a step a note sounds), `swing` (0 .. 0.5: every
second step late by that part of a step), `length` (beats; by default the number of steps).

## Sections

The song is its sections one after the other. Each has `bars`, a `name`, and `play`: for each track, a pattern or
a list of patterns played one after the other, repeated until the section ends. In a list, `"-"` is one bar of silence (`["-", "-", "riff"]` starts the riff
in bar 3). A track not named is silent. A note is cut at the end of its section.

## Automation

A curve on one setting, in a section (beats counted from the section's start) or at the song's level (from the
start of the song):

```json
"automation": [ { "track": "pluck", "param": "Brightness", "points": [[0, 0.1], [16, 0.8, 0.5]] } ]
```

- what it is on: `"track": NAME`, `"bus": NAME` or `"master": true`;
- `param`: a macro's name (the best choice: one musical gesture, already scaled), `level`, `pan`, `mute`,
  `send:BUS`, an effect's setting (`reverb.mix`, `comp.threshold`), or any parameter's name;
- `points`: `[beat, value]` or `[beat, value, curve]`; the curve (-1 .. 1) bends the segment that arrives at the
  point: above 0 slow then fast, under 0 fast then slow. Before its first point a curve does nothing; after its
  last it holds, into the next sections too: a level, a send or a macro moved in one section stays there until
  another curve gives it a point (put one at beat 0 of the next section to bring it back).
- the master's `level` can be automated (`"master": true, "param": "level"`), as can its effects' settings.

## The listening report

Numbers a sound engineer checks: peak, RMS, integrated loudness (LUFS, ITU-R BS.1770), loudness range, crest
factor, the level of seven bands (sub 20-60 Hz, bass, low_mid, mid, high_mid, high, air), stereo correlation and
width, silences, a level per section, and per track when a song is analyzed. Each track's numbers are taken
before the master (its level, effects and normalization), so they follow the faders; the whole song's numbers are
after it. `findings` are sentences on what
departs from a usual mix (too much sub, two tracks competing in one band, a track probably inaudible, mono, out of
phase, clipping). They are measures, not taste: a finding can be a choice.

A working loop: write, `oasynth validate`, `oasynth render --report`, read the findings, change the levels, the
equalizers or the notes, render again.
