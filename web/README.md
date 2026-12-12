# web — browser prototype (WebAssembly + Web Audio)

The `dsp/` engine compiled as is to WebAssembly and played in an **AudioWorklet** at 48 kHz, with a Svelte
interface generated from the parameter descriptor tables. For prototyping sounds and sharing them with no install.

```sh
brew install emscripten && just setup      # once
just web                                    # builds synth.wasm, then http://localhost:5173 (Chrome or Edge for MIDI)
just web-dist                               # static build in web/ui/dist (wasm and patches included)
node web/test_wasm.mjs                      # smoke test: every patch loads and renders under Node (in `just check`)
```

## Features

- Sound library as on the board: instruments first (one per engine, with its number of presets), the presets
  of the open one below; the search box lists matching sounds of every instrument. Each instrument has its
  color (the same as on the board's screen, `lib/engines.js`) and the whole interface takes the color of the
  one playing. Space bar or ▶ plays the patch's audition phrase, or a phrase you type with the same syntax
  (`C3 E3! _ G3~ C3+E3 -`), optionally looped.
- The current sound: name, description, how many parameters were moved since it was loaded, **Revert**.
- Output: waveform (zero-crossing trigger, automatic gain), log-frequency spectrum with falling peaks, level
  meter with peak hold.
- **Save to library** (development server only): writes the current sound into `patches/` (name checked, no
  silent overwrite), from which the board's presets are generated: `just build`, then `just flash`.
- Every engine parameter, grouped by name prefix (`osc1_` → *Osc 1*); tabs for effects, part and modulation.
  Double-click a label or slider to reset it; changed parameters are highlighted; the help text is the tooltip. Sliders are exact to set (`lib/slider.js`): Shift while dragging is ten times finer, the arrows step 1 % (Shift 0.1 %, Page Up / Down 10 %), a double-click on the value types it. The top bar walks the library (previous / next), shows a dot when the sound is edited (a click reverts it).
- **Signal chain** (always in view, above the editors): a display-only view of the engine's stages and the effect bus along the signal,
  modulators below with dashed links to what they act on (the active part routes too); a stage that is off is
  drawn dashed. Below it, the parameters are grouped by stage, and a stage that can be switched off has an on/off
  switch in its section header (Sound and Effects tabs). The chain comes from the stage descriptors
  (`engine_stage_t`, `dsp/engines/engine.h`): `va`, `drone` and the effect bus among others; other engines group
  their parameters by name.
- **Library**: chips above the sounds find them by Favorites (the star on a sound, kept in this browser) or by a tag
  (the patch's `tags`, edited in the Info tab); the search reads names, instruments, descriptions and tags.
- **Audition** (in the Live player's bar): a phrase (a note low, middle or high, a chord, repeats, a long note)
  replays by itself on the tempo while a sound is shaped, and while the library is stepped through; the clip stops it.
- **MIDI files** (the piano roll's Edit menu, or a .mid dropped on the roll): Import replaces the clip with the file's
  notes, tempo and length (formats 0 and 1, every track and channel merged; Undo brings the clip back); Export writes
  the clip as a .mid (format 0, 480 ticks a beat, its tempo) (`lib/midifile.js`).
- **Right-click on a setting**: back to the sound's value or to the default, copy and paste a value, a modulator to
  move it (a new route) or a macro to move it.
- **Macros**, in the Synth view's Macros tab: the sound's 8 live controls with their names (the patch's
  `macros`), each a row with its slider, set right in the table, and what it moves (Wander, which moves them, is
  with them); a row opens the editor: rename, set the MIDI CC that turns
  it, add or remove targets (engine parameters, the master or an effect), set each target's value at 0 and at 1 in
  its own units. A macro follows its CC from a MIDI controller. *Save to library* and *Export* write them back as the
  readable `macros` section.
- **Undo / redo** (Cmd+Z, Shift+Cmd+Z, the arrows in the transport): every edit of the sound (parameters, engine,
  preset loaded) and of the clip; a knob turned or a note dragged is one step, a key or a button one step
  (`lib/history.svelte.js`). Text fields and the code editor keep their own undo.
- **JSON tab**: the current sound as its patch file, to read or edit by hand in a code editor (CodeMirror 6:
  line numbers, the cursor's line highlighted, JSON colors, matching brackets, folding, search, syntax errors
  underlined where they are; loaded with the tab, outside the main bundle). The text is checked as JSON while typing; *Apply* (Cmd/Ctrl+Enter) loads it through the engine's own
  patch reader, which says what is wrong (an unknown parameter, a value out of range, a target that cannot move
  live). *From the sound* rewrites the text from what plays.
- **Granular source** (the `grain` engine's Source stage): the sample the grains are cut from, drawn with the position (a line, moved by a click or a drag) and the spray (a band); the kit's samples and the demo kits to choose from, and audio files dropped there as a new kit (`GrainSource.svelte`).
- **Kit** (the `sampler` engine's Sound tab): its 16 pads (click one to play and select it), the selected pad's
  waveform with its start and end points dragged with the pointer and the region played lit, its settings and
  the kit's. Drop audio files on the panel, or use *Load samples…*, to make a new kit (the browser decodes WAV,
  AIFF, FLAC or MP3 and resamples to 48 kHz; `36_kick.wav` keeps its note, the others follow from C2). A patch
  that names a kit loads it from `kits/NAME.oidk` (the demo kits, built by `just build`). A dropped kit cannot
  be saved with the patch yet: the patch keeps the name of a built kit only.
- **Modulation tab**: a graphical editor for each multi-segment envelope (part MSEG 1 and 2, per-note MSEG):
  drag points (Shift snaps), drag a segment's middle handle to bend its curve (the same curve as `dsp/env/mseg.c`),
  double-click to add or remove a point, click a point to make it the sustain point or a loop boundary, loop mode
  (one shot, loop held, loop free), seconds or beats, starting shapes. Under it, the routes that envelope drives;
  then every route as a readable row (source → parameter by name, amount shown in the destination's units, via).
- **Layout**: the sound library on the left (it also picks the instrument); one top bar, read from the left: the Menu (Save, Export sound, Export
  song, Revert, Share (QR code), Undo / Redo, Shortcuts, Report a bug), a rule, the three views, pills of one width (**Sequence**, **Synth**, **Analyse**), a rule
  and Preset with the sound's name; on the right the
  CPU load (time spent rendering over the audio's time, measured in the worklet) and the output level as meters,
  the volume and Sequencer ▶, each set apart by a rule (play / stop). **Sequence**: Live, wave or spectrum, then the sequencer
  (tempo, loop, position, piano roll). **Synth**: laid out like a database admin. Its title is a path (instrument / sound / module open). Its tabs:
  Event (the note's way to the engine: the part's input (channel, keys, transposition, MPE), the note effects
  chord, scale, arpeggiator and random, then the voice), Instrument (the instrument's modules, every one listed on or off, as the records of one table: `SynthTable` on
  `DataTable`), Effects (the chain in its order: `EffectChain`), Modulation (envelopes, LFOs and the controllers in
  one table), Macros, Graph, Code and Info (the sound as fields). The table's columns are fields: Name, Type (source: makes the sound;
  transform: filters, amp and every effect up to the output; modulation; macro), On, Summary (the main settings), Moves (what a source or a macro moves); a click on a head sorts, the count is
  under the table. Its toolbar: a search (names, settings, what a module moves), then Init,
  Randomize and Add effect. Every row has a switch (`lib/onoff.js`), or a lock when the module is always on. The
  effects of the rack are records: Add effect adds one after those in use, Remove in its panel takes it out
  (`lib/rack.svelte.js`). A row's cog, or a click on it, opens the record in the side panel (`SidePanel`), on
  Settings: a stage's settings as a table, then Modulation, what moves them (routes set in place, macros: `ModLinks`);
  a modulator's editor and its routes; a macro's targets; the kit. General there: what the module does, its role,
  where its signal goes, each setting's help (`ModuleGeneral`). The panel's footer is the same everywhere: what can be
  added, Reset to defaults, Remove. Every table, in the page and in the panel, is one style (`.dt`). The Sequence
  view's toolbar has the clip's own Init and Randomize. **Code**: the sound (the patch file) or the clip, in an editor as tall as
  the page. Each view starts with its title and its icon. On a phone the page is for playing only: the top bar (the sound, the tempo, play, the menu), the live display
  and the keyboard, with the library in its drawer; no Synth or Code view, no piano roll (the clip plays
  from the top bar), no macro CC, no shortcuts sheet. Along the bottom, the Live player folds (remembered): the keyboard, which lights the notes the clip
  plays.
- **Address**: `?sound=NAME` opens a preset, `?q=TEXT` fills the library search, `?view=sequence|synth|code` opens a
  view (e.g. `/?sound=drone_glacial&view=synth`); the address bar follows the sound playing, and Share's QR code
  opens on it (`lib/urlparams.js`).
- **Interface rules** (every part of the page follows them):
  - one component per kind of control, used everywhere: `Pills` (the views, size lg; the Synth view's pills, md,
    with an icon; drawn choices of a waveform or a shape, icon), `Tabs` (an editor's own views, small and
    underlined), `Seg` (a mode or a value among a few words: one shot / loop held / loop free, Hz / beats, the sampler's pads), `Switch` (every on / off), `Icon` (every icon, named in `lib/icons.js`), `Param`
    (a parameter row, reading and writing the session unless told otherwise);
  - three levels of navigation, each its own look: the views as pills in the top bar (Sequence, Synth, Code); then
    the Synth view's table, searched and filtered by tag; then a row opened in the side panel, in two tabs;
  - one toolbar (`.toolbar`): settings on the left as a label then its control, actions on the right as plain
    text buttons, one height; a help line, when there is one, under the content in small muted text;
  - a choice of waveforms or shapes is a row of drawn buttons (`lib/waves.js`: oscillators, LFOs, envelope starting
    shapes); the envelope editor shows a playhead while the envelope runs (`synth_probe.h`, `w_mseg`);
  - every list is a table (`DataTable`, `.dt`), in the page and in the panel (`.ptable`): a row reads in one line
    (its name, its tag, its switch, the line of its main settings or what it moves, `lib/stages.js`), the cog at its
    end opens it in the side panel, where every setting is; routes are set in the panel of their source;
  - Effects reads as the signal: Input (output filter, crush), six blocks, Output (master, saturation, limiter). The effects of the rack are added with Add effect and removed from their panel, (`session.rack`, `setRack`, the parameters `fx_slot1..6`); the signal path of Summary follows that order;
  - in the panel, parameters are rows (label without the stage's own words, control, value in its unit), one stage
    of the engine at a time (every engine with stages gives each parameter to one, tested), all in view, the main
    ones first (`lib/engineui.js`, which also hides what the present choices do not use); a dot after a label: moved since the sound was loaded,
    double-click puts it back; on / off is always a switch;
  - text on the accent color is dark or white by the accent's brightness; everything is in English.
- **Top bar**: a click on the sound's name opens its description; **?** (or the ? key) the sheet of shortcuts.
- **Settings** (the gear at the bottom of the sidebar): the part (MIDI channel, keys, transposition, MPE), the
  tempo and the tuning, apart from the sound's design.
- **Theme**: the sun / moon icon at the bottom of the sidebar cycles auto (as the system), light and dark; kept
  in the browser.
- **Transport** (on top, always in view): play / stop the clip (Space), tempo, loop on / off (off: it plays once),
  position (bar . beat . sixteenth), and the listening volume (after the synth and its meter, kept in the browser,
  untouched by sounds and patches; double-click: 0 dB).
- **Sequence section**: a MIDI clip played with the current sound (each preset brings its own: its `clip`, else its
  audition phrase as notes; the audition bar is gone, the transport plays the clip), on a piano roll with a velocity lane below. Draw
  tool: click to draw a note and drag to stretch it; Select tool (or Cmd-drag): a rectangle selects. A click
  selects a note (Shift adds), dragging moves the selected notes (time and pitch), their right edge stretches
  them, Alt-drag or the velocity lane sets their velocity, double-click deletes. Once the roll has the focus:
  Delete, Cmd+A, Cmd+C / X / V, Cmd+D (duplicate after the selection), arrows (a grid step, a semitone, Shift an
  octave), Cmd+U (quantize); the computer keyboard keeps its letters for playing. Everything snaps to the grid
  (Shift: finer). The clip's length
  is its loop (the brace on the ruler, drag its end, or the Length menu); the key colors the rows. It plays through
  the worklet's sample-accurate player (`w_notes`), edits take over in place, and it keeps playing while the sound
  is edited and through patch loads. Clips are kept in this browser (New, Save, the saved list; the step grids of
  before are converted), **Export audio (WAV)** renders the clip once on the current sound, off line on a second
  instance of the engine, until the sound has died away (24 bits, 48 kHz; an empty clip: one note; `lib/wavExport.js`),
  and **Export song** writes a self-contained song (`songs/` format, the sound inline).
- **Code tab**: the documents the page is made of, by file name in an explorer (`NAME.json`, the sound's patch;
  `NAME.clip.json`, its clip), opened
  in a code editor and applied back (Cmd/Ctrl+Enter). The clip is plain MIDI, one note per line:

  ```json
  { "name": "riff", "bpm": 96, "length": 8, "loop": true, "grid": "1/16", "key": "E minor",
    "notes": [
      { "pitch": 64, "start": 0, "length": 1.5, "velocity": 100 },
      { "pitch": 59, "start": 2, "length": 0.5, "velocity": 127 }
    ] }
  ```

  pitch: MIDI (60 = C4); start and length in beats; velocity 1..127 (`docText` / `fromDoc` in `lib/seqExport.js`;
  a wrong document says what is wrong and where). The same note fields as OAHub's clips.
- **Code**: `lib/session.svelte.js` (the sound and its actions) and `lib/sequence.svelte.js` (the sequence) hold
  the state, and the components read them directly (props only for what differs between two uses: a modulator's
  prefix, a matrix's kind, an editor's tab). The session decodes the macros' 32 target slots once (`macroMaps`).
  Styles: `src/app.css`, by part (tokens, shared controls, layout, editors); a component keeps only what is its own.
- **Export** downloads (and copies) the current sound as a patch file in the format of
  `docs/patch_format.md`, ready for `patches/` and `synth_render`.
- Web MIDI input (MiniLab 3 included), on-screen keyboard, computer keyboard (physical key positions, so
  AZERTY and QWERTY both work; arrow keys shift octaves).

## Architecture

| File | Role |
|---|---|
| `wasm/synth_wasm.c` | C exports: render, MIDI, parameters, catalog as JSON, patches (`host/patch.c`), audition and sequencer player |
| `wasm/CMakeLists.txt` | standalone wasm module (`STANDALONE_WASM`), no emscripten JS runtime |
| `ui/public/synth-worklet.js` | AudioWorkletProcessor: instantiates the module, handles port messages, renders each quantum |
| `ui/src/lib/synth.js` | AudioContext, loading, normalized/physical conversions, Web MIDI |
| `ui/vite.config.js` | serves `synth.wasm` from `build-wasm` and the sounds from `patches/` (index generated), no copies; `POST /api/patches` saves a sound (dev only) |
| `ui/src/App.svelte` | the page: `Sidebar` + `Library`, `TopBar`, the views `ClipTab` (SequenceTab + PianoRoll), `SynthTab` (GraphView: the signal on one line; SynthTable on `DataTable`; the `SidePanel` and its bodies StagePanel, ModulatorPanel (MsegEditor, LfoView, RouteList), MacroPanel, KitPanel, AboutPanel; `lib/stages.js`, `lib/routes.js`, `lib/about.js`), `CodeView`, `Analyse` (waveform, spectrum and RMS; `lib/meter.js` for the top bar's meter); `Keyboard` at the bottom; the dialogs |
| `ui/src/lib/*.svelte.js`, `*.js` | state (`session`, `sequence`, `history`, `theme`), data (`engines`, `icons`, `waves`, `mseg`, `kit`, `naming`, `seqExport`), browser storage (`prefs`) |

- The main thread compiles the module and hands it to the worklet. Every API call goes through the worklet's
  port, so the API stays single-threaded as `synth.h` requires.
- A patch loads exactly as in `synth_render` (fresh `synth_init`, then engine and parameters), so it sounds
  the same as the WAV renders.
- The wasm output is **bit-identical** to the host (checked on `va_acid_bass`, `fm6_bass`, `wt_digital_pad`,
  `drums_analog`, `modal_alien_bell`), thanks to `-ffp-contract=off`. WebAssembly has no flush-to-zero, so only
  denormals (below −300 dB) could ever differ.
- Measured costs: first init (wavetables) 136 ms in the worklet constructor; loading a patch 0.6 ms (less
  than one 2.7 ms quantum); rendering about 200× faster than real time under Node.
