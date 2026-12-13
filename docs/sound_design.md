# Sound design guide

How the parameters translate into sound, and starting recipes. Ranges and units: `docs/catalog.md`.
Measurements quoted here come from `tools/analyze.py` on a single held C3 (the "probe").

## Signal flow

```
osc1 (sine/saw/pulse/tri) ─┐
osc2 ─────────────────────┼─> SVF (lp/bp/hp/notch) ─> amp ADSR ─> pan ─> mix ─> [song reverb]
noise ─────────────────────┘     ^ cutoff = base + fenv + keytrack + velocity + LFO 1 + drift
per voice: LFO 2 -> osc 2 detune, LFO 3 -> osc 1 detune, LFO 4 -> whole-voice detune (desynchronized)
LFO 1 (global, slow) ──> pitch, cutoff, pulse width, and rate/depth of LFOs 2-4 ("LFO of LFO")
```

## What each control does to the ear

| Want | Turn |
|---|---|
| brighter / darker | `cutoff` (main control), `keytrack` (keeps high notes bright), `fenv_amount` |
| "pew", pluck, acid squelch | `fenv_amount` 3–6 oct, `fenv_decay` 0.1–0.3 s, `fenv_sustain` 0, `resonance` 5–12 |
| softer onset | `amp_attack` 20–80 ms; swell > 0.5 s |
| percussive | `amp_sustain` 0, `amp_decay` 0.2–1 s |
| fat / wide | two saws, `osc2_detune` 5–12 cents, `pan_spread` 0.5–1, `drift` 4–8 |
| **moving, breathing detune (lush pads)** | `lfo2_detune` 8–20 cents, `lfo2_rate` 0.1–0.4 Hz, `lfo2_spread` 1 |
| **unison swarm** | `osc1_wave` `saw` (and `osc2` too, maybe `osc2_oct` -1) with `osc1_unison` 5–9 (up to 16): `osc1_unison_detune` 15–40, `osc1_unison_blend` 0.6–0.9, `osc1_unison_width` 0.5–1 (0 keeps the voice mono and cheaper), `unison_motion` 3–8 cents for a stack that breathes |
| denser, never-repeating detune | add `lfo3_detune` 5–12 (osc 1) and `lfo4_detune` 3–6 (whole voice); keep the default irrational rate ratios |
| movement that itself evolves | LFO 1 slow (`lfo_rate` 0.02–0.08 Hz) + `lfo2_rate_mod` 1–2 oct + `lfo2_depth_mod` 0.5–0.8 (acts on LFOs 2–4, in opposite directions) |
| slow filter breathing | `lfo_cutoff` 0.3–1 oct with slow `lfo_rate` |
| vibrato | `lfo_pitch` 0.1–0.3 st at 5–6 Hz, or `wheel_vibrato` + mod wheel |
| tape-like instability | `drift` 6–10 cents |
| hollow / reedy | `pulse` waves; `osc*_pw` away from 0.5; `lfo_pwm` 0.2–0.4 for ensemble motion |
| sub weight | `osc2_oct` -1 with `sine`/`pulse`, keep `cutoff` low |
| living sub | two sines, `osc2_detune` 3–5 cents, `osc2_level` ~0.5 (not 1: equal levels cancel at each beat), small `lfo2_detune` |
| breath, air, hiss | `noise_level` with `filter_mode` `bp` |

Pitfalls: high `resonance` with high `fenv_amount` gets loud — check `peak_dbfs`. Very short
`amp_release` (< 5 ms) on low notes can click. Voices sit at -18 dBFS each; chords of 8 notes still
leave headroom.

## Recipes (starting points, see `patches/`)

- `va_acid_bass` — saw + sub pulse, `cutoff` ~200, `resonance` 8, `fenv_amount` 4.5, `fenv_decay` 0.18, accents.
- `va_sub_bass` — tri + sine -1 oct, closed filter, no resonance.
- a pluck — saw + tri +1 oct + a bit of noise, `fenv_decay` 0.2, `amp_sustain` 0.
- a brass — two saws, `fenv_attack` 40–80 ms gives the "blat".
- `va_pwm_strings` — two pulses + `lfo_pwm`, soft attack.
- `va_warm_pad` — two detuned saws, slow attack, slowly opening filter.
- `va_saw_pad` — two saws, **three desynchronized per-voice detune LFOs + LFO-of-LFO**, slow swell, big reverb
  in a song. Few chords: the movement carries the music.
- `va_swarm_pad` — 2 x 7-saw unison (one octave apart, spread wide), per-voice motion + LFOs 2–4.
- `va_saw_drone`, `va_soft_bell`, `va_air` — drone, glass bells, breathing hiss.

- **Warm monosynth bass or lead** (`mono_warm_*`): two or three oscillators a few cents apart, `mixer_drive` 0.5-0.9, `stage_saturation` stages, cutoff low (150-300 Hz for a bass, 500-800 Hz for a lead) with a contour of 2-3 octaves, emphasis under 0.3, drift 3-5 cents. For more weight feed some of the output back (`feedback` 0.2-0.4) and keep `volume` near 0-4 dB: the loop's gain follows the volume; take the loudness from the master.

- **Progressive-house set on the monosynth** (`mono_prog_*`): a pluck is a contour of 3-4 octaves with no sustain and a decay of 0.1-0.3 s, over a cutoff of 200-400 Hz that the Brightness macro opens over a build; the echo is a dotted eighth (0.35 s at 128 bpm). A chord from one key: `osc2_detune` 3 and `osc3_detune` 7 (minor), 4 and 7 (major). The bass sits off the beat with an attack of 5-10 ms; the sub is a triangle at 16' behind a ladder at 160 Hz.

## Reading a patch (tools/patch_view.py)

`python3 tools/patch_view.py patches/<name>.json --html [--render]`: every setting in its unit with its help,
changed values highlighted, envelopes drawn, modulation matrix as arrows; `--render` adds the measured sound.

## Judging a render (tools/analyze.py)

| Metric | Reads as |
|---|---|
| `attack_ms`, `decay_to_-20dB_s`, `sustain_ratio` | envelope as heard (probe only) |
| `centroid_hz` (start/mid/end) | brightness and how it evolves; < 500 dark, 1–3 k bright, > 4 k harsh |
| `noisiness` | 0 tonal … 0.3+ noisy |
| `band_energy_pct` | balance; `sub`+`low` > 80 % = bass-heavy |
| `harmonicity`, `cents_off` | pitched? in tune? (drift adds a few cents on purpose) |
| `am_rate_hz`, `am_depth_db` | movement: beating / LFO; 0.1–1 Hz slow, 4–7 Hz vibrato-like |
| `lr_correlation`, `width` | 1/0 = mono; < 0.5 / > 0.5 = wide |
| `peak_dbfs`, `clipped_samples` | headroom; must stay 0 clipped |
| `--ref`: `logmel_distance_db` | timbre distance to a reference: < 3 close, > 8 different |

## The `modal` engine (bells, bars, glass, membranes)

Each note is a bank of resonators. Choose the **object** with `model`, then shape it:

| Want | Turn |
|---|---|
| church bell | `model` bell, `decay` 8–12 s, `damping` 0.5, `hardness` 0.8+ |
| marimba / wood | `model` marimba, `decay` 0.8–1.5 s, `damping` 2+, `hardness` 0.4 |
| kalimba / music box | `model` bar, `position` 0.1–0.2, `decay` 2–3 s, `hardness` 0.7 |
| singing bowl, glass | `model` bowl, `decay` 10+ s, `damping` 0.3–0.5, soft `hardness` |
| bowed glass / endless drone | `bow` 0.6–1, `bow_attack` 1–3 s (+ chorus ensemble) |
| gong / tam-tam | `model` membrane, `stretch` 0.03–0.08, `decay` 10+, `noise` 0.3, soft `hardness` |
| invented materials | `stretch` ±0.1–0.3 bends all partial ratios |
| dull ↔ glassy | `brightness`, `hardness`, `vel_brightness` |
| alive, beating partials | `variation` 3–8 cents |
| key-up damper | `release` shorter than `decay` |

Struck notes decay by themselves even when the key is held; bowed notes sustain while held.

## Effect bus (any engine, any patch)

`phaser_*`, `flanger_*`, `chorus_*`, `delay_*`, `reverb_*`, `saturation*` and `limiter*` can be set in any patch (and per song track via `params`).

The six effects of the bus form a rack whose order is free: `fx_slot1` .. `fx_slot6` name the effect at each place (`phaser`, `flanger`, `chorus`, `delay`, `reverb`, `tape`; that order by default). Each effect takes what comes out of the one before it, so the order is heard as soon as two are on: `"fx_slot1": "reverb", "fx_slot2": "delay"` puts the echoes on the reverb's tail instead of the reverb on the echoes; a phaser placed after the reverb sweeps the whole tail. Naming only the first places is enough: an effect no place names goes just before the one that usually follows it, so the others keep their usual order. There is one of each effect.

Three tools for ambient and electronica, on any engine:

- **Shimmer** (`reverb_shimmer`, `reverb_shimmer_pitch`): the reverb's tail comes back into it transposed (an octave up by default; a fifth up stacks into chords, an octave down sinks). 0.3 is a halo, 0.6 and more a tail that keeps climbing. Its return follows the decay, so it cannot run away; it needs a long `reverb_decay` (0.9 and more) and an open `reverb_damping` to be heard (`drone_halo`).
- **Tape** (`tape` on, `tape_wow`, `tape_flutter`, `tape_drive`, `tape_hiss`, `tape_tone`): a worn machine on the whole signal. Last in the rack (the default) the reverb wobbles with the notes; first (`"fx_slot1": "tape"`) the echoes and the reverb stay steady behind a worn source (`va_worn_tape_keys`, `modal_piano_dream`).
- **Wander** (`wander`, `wander_rate`; "Drift" in the browser): each of the eight macros follows its own slow random walk, at rates that share no period, up to a third of its travel either way. A sound with macros on its tone, its echoes and its space moves by itself and never comes back the same way; 0.2 is alive, 0.6 always changing. A patch needs `macros` for it to do anything (`wt_drifting_glass`). `wander` is also a route source (the first walk).
- **Slip** (`slip_pause`, `slip_vary`, `slip_chance`, `slip_time`, `slip_curve`, `slip_direction`; source `slip` of a route): nothing moves, then now and then one movement out and back, then nothing again. Unlike an LFO the sound is steady between two movements. On a detune, a few tens of cents downward with `time` 0.5-1 s: a tape that slips; on a cutoff or a wavetable position: an event now and then. `vary` 0 makes it regular, 1 leaves pauses and depths to chance; route its range around the setting's value (it rests in the middle of the range).

| Want | Set |
|---|---|
| slow swirl (pads, keys) | `phaser_mix` 0.6–1, `phaser_rate` 0.1–0.3 Hz, `phaser_feedback` 0.3–0.6, 4 stages |
| singing sweep | `phaser_feedback` 0.8, `phaser_stages` 8–12, `phaser_center` 1–2 kHz |
| jet (pads, drums, guitars-like) | `flanger_mix` 0.8–1, `flanger_rate` 0.1–0.2 Hz, `flanger_delay` 3–6 ms, `flanger_feedback` 0.6–0.8 |
| metallic, ringing | `flanger_delay` 1–2 ms, `flanger_feedback` 0.85 |
| hollow | `flanger_feedback` -0.6 to -0.85 |
| analog width on anything | `chorus_mode` I or I+II, `chorus_mix` 0.4–0.6 |
| string-machine shimmer | `chorus_mode` ensemble |
| ambient echoes | `delay_mix` 0.25–0.35, `delay_feedback` 0.4–0.6, `delay_tone` 2–4 kHz, `delay_wow` 0.2–0.4 |
| dub | `delay_pingpong` on, `delay_feedback` 0.6–0.75, `delay_drive` 0.5, dark `delay_tone` |
| tempo sync | `delay_time` = 60 / bpm × beats (0.75 = dotted eighth) |
| space | `reverb_mix` 0.3–0.6, `reverb_decay` 0.85–0.95, `reverb_damping` 3–5 kHz |
| infinite pad | play, then `reverb_freeze` on (CC 69): the tail holds, new notes play dry on top |
| glue, warmth | `saturation` soft or tube, `saturation_drive` 3–6 dB; tape: `saturation_tone` 8–12 kHz |
| driven mix | `saturation` tube or hard, `saturation_drive` 12–18 dB |
| hold a mix together | `comp_mix` 1, `comp_threshold` -18 to -24 dB, `comp_ratio` 2–4, `comp_attack` 10–30 ms (the transients pass), automatic release |
| tame peaks | `comp_attack` 0.5–1 ms, `comp_ratio` 4–8, `comp_knee` 6 dB (the first half millisecond of a click still passes: the limiter is for that) |
| parallel (dense but alive) | `comp_mix` 0.3–0.5, `comp_threshold` -36 dB, `comp_ratio` 10, `comp_attack` 1 ms |
| less pumping from kick and bass | `comp_sidechain` 100–200 Hz |
| the kick's pump on a held bass or pad | ducker keyed by the kick: `duck_depth` 12–16 dB, `duck_attack` 2–12 ms, `duck_hold` 10 ms, `duck_release` 0.25–0.3 s at 128 bpm, `duck_curve` 0 (the same curve at every hit, whatever the levels) |
| pump without a kick (a break) | `duck_trigger` 1/4: on the tempo |
| a soft clipper before the limiter | `drive` soft, `drive_amount` 3–6 dB, `drive_tone` 20 kHz, `drive_mix` 1, then the limiter 2 dB less driven: louder for the same crest |
| louder, no clipping | `limiter` on, `limiter_gain` 3–6 dB, `limiter_ceiling` -1 dB, `limiter_release` 0.1–0.2 s |

The compressor (`comp_*`, off at `comp_mix` 0) sits after the width and before the limiter by default, like any
effect of the rack it can be moved. Its automatic make-up adds half of what a full-scale sound would lose: check the
level after turning it on (`tools/analyze.py`).

Songs also have their own shared reverb (`"reverb"` block); the per-patch bus reverb is for the
sound itself (and for live play).

## Piano (`modal`, model `string`)

Start from `modal_piano_grand` (concert), `modal_piano_felt` (soft felt, intimate) or `modal_piano_ambient` (pedal,
haze: the owner's favourite). Key controls: `inharmonicity` 3e-4..1e-3, `unison` 0.8-2 cents,
`aftersound` (attack/aftersound contrast), `decay` + `decay_keytrack` ~0.85, `position` 0.12
(hammer at 1/8), `hardness` + `vel_brightness`, `release` = damper (0.15-0.4 s) or pedal (2-3 s).
Use `modes` 32 and `humanize_velocity` / `humanize_ms` in phrases.

## String nonlinearity (`modal` `tension`)

A loud note stretches the string: the tension rises with the energy (mostly the low partials), so every partial
starts sharp and they all glide down together as the note decays. 0.3-0.6 for a piano (a few cents:
`modal_piano_ambient`), 1 for gongs and tam-tams (`modal_tam_tam`). Stable at any setting.

## Drums and glitch (`va` + `pitch_env`)

`va_drum_kick` (sine, +30 st in 35 ms, play G1), `va_drum_snare` (tri + noise, D3), `va_drum_hat` /
`va_drum_open_hat` (high-passed noise), `va_zap` (falling saw + ping-pong echo). Program beats at 1/16
or 1/32 steps; ghost notes with `?`, accents with `!`; see `tools/compose_warp_piano.py`.

## Drum machine (`drums`)

`kit` analog = deep long kick (tune it to the key of the song), soft snare, silky hats, cowbell,
toms: electro, hip-hop, ambient. `kit` hybrid = punchy clicky kick, bright snappy snare, gritty
6-bit hats and ride: house, techno. Per instrument: `<name>_level`, `_tune`, `_decay`, `_tone`
(kick: click; snare: snappy; hats/cymbal: brightness). `accent` makes velocity matter; `drive` glues
the kit. Program with step grids (see `docs/patch_format.md`), add `swing` 0.12-0.2 for house,
`pump` on chords and bass for sidechain feel.

## Monophonic play, glide, slides (`va`)

`voice_mode`: poly, mono (last note wins, retriggers), legato (overlapping notes slide without
retriggering; releasing returns to the previous held key). `glide` 0.03-0.08 s = acid slide,
0.2-0.5 s = lazy lead; `glide_mode` legato = only tied notes glide. In phrases, `~` after a note
slides into the next one: `"C2! C2 C3~ D#2"`. See `va_acid_slide`.

## Glitch kit (`drums`, `kit` glitch)

Microsound palette on the GM drum notes: kick = gated sub sine pulse, snare = white burst (tone =
sample-rate reduction), clap = single-sample click + 8 kHz blip, chat = micro tick, ohat = 12 kHz
beep, toms = gated data tones 220/440/880 Hz (tone adds harmonics), cymbal = decimated 2-bit data
noise, cowbell = ring-modulated modem chirp, clave = sub pop. Decay = gate length. Use precise
grids, silences and pure sine drones (`va_sine_drone`).

## Classic instruments

- Acid bass lines (on `mono`): ride `cutoff`, `emphasis` 0.7-0.9, `contour` 2-3.5 oct, `fenv_decay` short,
  `glide_mode` legato so that only tied notes (`~`) slide, `velocity` up so that accents (`!`) are louder and
  brighter. Patches `mono_acid_classic`, `mono_acid_square`; song `acid_jam`.
- `mono` (early-70s monosynth spirit): footage `16`/`32` for basses, push `mixer_drive` for the fat
  overdriven ladder, `emphasis` ~0.95 self-oscillates, `release` on = notes ring with the decay time,
  `osc3_keytrack` off + range `32` = osc 3 as LFO for the mod wheel. Patches `mono_bass`, `mono_d_lead`.
- `va`, what was `poly` (late-70s polysynth spirit): `osc1_sync` + `polymod_env` (target pitch) = the sync lead; `polymod_osc2` = audio-rate clangs and bells; `filter_mode` ladder = the round 24 dB low-pass; `osc1_unison` / `osc2_unison` with a width = the old voice-stacking unison, `drift` = analog slop. Sounds `va_brass`, `va_strings`, `va_sync_lead`, `va_polymod_bell`, `va_unison_bass`; song `synthwave_drive`.
- Drum machines: `drums` kits `analog` and `hybrid` (see above).

## Wavetable (`wt`)

- **Position is the main knob**: each table is a morph, so modulating `a_position` / `b_position` with an
  envelope (plucks: `harmonics` falling), an LFO (growls, pads) or velocity is what makes the sound move.
  Tables: `basic` (sine 0 -> triangle 0.33 -> saw 0.67 -> square 1), `pwm` (50 % -> 4 %), `sync` (ratio
  1 -> 8), `harmonics` (1 -> 64 harmonics), `vowel` (a-e-i-o-u), `fold`, `growl` (phase-modulation index
  0 -> 6), `resonant` (window x sine, 1 -> 16), `digital` (random spectra).
- **Warps** reshape the phase: `sync` brightens and screams when swept (env2 or mod wheel -> `a_warp`),
  `mirror` and `bend` add even/odd motion, `fm` lets osc B (or the sub, for osc B) phase-modulate, `ring`
  multiplies by it. Osc B at level 0 still feeds osc A's `fm`/`ring`.
- **Unison** 4-8 with 10-25 cents = width and density (supersaw-like with the saw frame); voices are mono,
  so width comes from the effect bus (chorus `I+II` or `ensemble`), `pan_spread` and the reverb.
- **Matrix**: 6 slots `modN_source -> modN_destination x modN_amount (x modN_via)`. Full scale: pitch
  +/-24 st, cutoff +/-8 oct, detune +/-50 cents, others +/-1. `via` = mod wheel turns a slot into a
  performance control (vibrato depth, warp amount).
- Recipes: `wt_hyper_lead`, `wt_growl_bass`, `wt_reese`, `wt_frozen_choir`, `wt_pluck`, `wt_sync_lead`,
  `wt_digital_pad`, `wt_talking_fold`.

## Per-voice movement, comb filters, tunings, MPE (every engine)

- **Per-voice modulation** (`vmseg_*`, `vlfo_*`, `vroute1..4_*`): every note gets its own MSEG and LFO, so the
  notes of a chord move independently. Destinations: `pitch` (+/-12 st), `level` (+/-24 dB), `pan`,
  `brightness` (+/-4 oct of the engine's main brightness: filter cutoff, FM modulator index, modal brightness,
  the comb's tuning in `wt`) and `timbre` (wavetable position in `wt`, strike/bow position in `modal`).
  Small amounts go far: brightness 0.03-0.06 = a few semitones of wandering.
- **Comb** (`wt` `filter_type` comb / comb_neg): cutoff = the comb's tuning (keytrack 1 = on the note; one or two
  octaves above sounds colder), resonance = feedback (0.8-0.9 = singing), drive = damping (low = glassy). Noise
  or digital tables through a wandering comb = metallic, frozen textures (`deep_comb_*`).
- **Glide**: every parameter moved while notes sound glides in ~5 ms (knobs, CCs, macros, routes), in every engine.
- **Tunings**: `tuning` (equal, just, pythagorean, meantone, werckmeister, custom) from `tuning_root`; pure
  intervals make long ambient chords beat less or differently. Scala files: `tools/scala_to_patch.py`.
- **MPE** (`part_mpe` on): per-note pitch bend, pressure and slide; pressure and slide are per-voice sources.

## More filter characters (`va`, `wt`)

- **formant**: three band-passes at the formants of a vowel; `filter_character` (va) or `drive` (wt) = vowel
  (0 a, 0.25 e, 0.5 i, 0.75 o, 1 u), cutoff = size of the "throat" (1 kHz = adult voice), resonance = sharpness.
  Route an MSEG or an LFO onto the vowel and the sound speaks (`va_talking_pad`).
- **scream**: 2-pole low-pass with a saturating feedback node (2x oversampled): rough, screaming resonance, self-
  oscillates from ~0.9; character/drive = how hard the node is pushed.
- **va second filter** (`filter2_*`, `filter_routing`): series (e.g. hp then lp = a band, lp then formant) or
  parallel (two formants = two voices, lp + hp mixed = a notch-like hole). It follows filter 1's envelope,
  keytracking and modulation.


## Precision sines (`micro`)

Everything that shapes a hit runs per sample: envelope lengths are exact to the sample (a 0.2 s decay ends on
sample 9600), notes start on the sample the sequencer asked for, curves go from linear (0) to analog (> 0: fast
then slow) or gate-like (< 0). For exact rhythms built from pure tones.

- **Kick**: `pitch_mode` fixed (40–55 Hz), `pitch_amount` +30..+40 st, `pitch_time` 30–60 ms, `pitch_curve`
  0.6–0.8, `phase` 90 (the transient), a short `amp_hold`, `amp_decay` 0.3–0.6 s, `env_mode` one_shot, an
  impulse click at 2–4 kHz, a little `drive` (`micro_deep_kick`). Note: the drive's oversampling delays the
  sound by 0.24 ms.
- **Sub**: keyed, legato with a 50–100 ms `glide`, `sub_level` −6 dB, a few dB of drive so small speakers hear
  it (`micro_sub_pressure`).
- **Beating between the ears**: `osc2_mode` hz, `osc2_offset` 0.5–3 Hz, `osc2_split` on (`micro_beating_pair`).
- **Ticks**: `burst` 1–4 cycles of a fixed 2–5 kHz sine plus a noise click of 1–3 ms (`micro_click_grid`);
  `sine_level` at the bottom leaves the click alone.
- **Rolls**: `ratchet` 4–8 on 1/32 with `ratchet_decay` −2 dB (`micro_data_ratchet`).
- **Carved tones**: a held sine cut by a gate LFO (`pulse1`: `mode` sync, a 16-bit `pattern`, step 1 = lowest
  bit, `open` main and sine 2, a sub-millisecond `edge`; `micro_gated_tone`); `mode` free at 20–2000 Hz stutters
  a note or, fast, becomes a rhythmic ring modulation (`micro_high_tone`).
- **Tone against noise**: a gate LFO opens layers as binary masks: `open` on its open steps, `open_not` on its
  closed ones (the pulse inverted, NOT). The tone on `open` and the noise on `open_not` interlock exactly, the
  noise in the tone's holes; `noise_env` step gives each step that opens the noise its own tick (`noise_decay`
  10–80 ms). Two pulses on a layer multiply (AND); with NOT, OR and XOR come from two pulses. `stepped`
  noise at 8–16 kHz through a high-pass at 4–6 kHz sounds like digital grain (`micro_noise_interlock`). A
  `periodic` noise (a 7-bit register: a buzz at `noise_rate` / 127) through a band-pass, on its own pulse
  and panned away from the tone, sounds like a data stream (`micro_data_burst`). The stepped
  and periodic kinds are not band-limited on purpose; their high-passed steps make sharp peaks, so start low
  with `noise_level`.
- **Low layer** (`low_level` up from its bottom): the weight, a sine between 20 and 160 Hz apart from the rest
  (in the centre, out of the drive). Every hit restarts it at `low_phase` (0 = soft, 90 = its own click) and
  runs its own attack / hold / decay, counted in samples: two hits are the same samples, and the decay ends on
  its last one. `low_drop` and `low_drop_time` are the punch (24 st in 30 ms = a kick, 7 st in 15 ms = a pluck);
  `low_curve` towards 1 leaves a tail, towards -1 holds then cuts; `low_drive` adds the harmonics small speakers
  need. `low_mode` note brings any key into the octave above `low_freq`: a bass line that stays between 41 and
  82 Hz (`micro_low_line`). A pulse with `low hit` (32) in a mask gives it a hit on every step that
  opens it: on the pulse's steps, or in its holes with `open_not` (`micro_low_pulse`; with the tone and the
  noise, `micro_low_interlock`). Long attack and hold make pressure instead of hits (`micro_low_pressure`). `low_beat`
  adds a second low sine an exact number of hertz away: the two interfere and the level swells `low_beat` times
  a second; both restart together, so the swell falls on the same samples at every hit (`micro_low_beating`:
  3 Hz under a higher pair split left and right at 2 Hz). `low_beat_mix` 0.5 falls to silence at every beat,
  less is shallower.
- **The cold, exact register**: few materials, each one bare: a low sine as the only weight (`micro_low_pole`:
  started from its top, so the hit has its own click), white noise as rectangles cut on the sample
  (`micro_white_cut`: `noise_env` amp under an envelope of one sample of attack, a hold and a half-millisecond
  decay), pure tones of an exact number of cycles that start and end at zero (`micro_test_tone`: `burst` 24),
  ticks at the edge of hearing (`micro_ultra_tick`: 13 kHz, 3 ms, to one side), and silence between them. No
  reverb to speak of, hard pans, every length a number of samples.


- **The grid** (`lock`: 1/64 .. bar): each sine (the main one, the low layer) moves to the nearest frequency that makes a whole number of cycles in that length of the tempo (1003 Hz at 1/16 and 120 BPM: 1000 Hz, 125 cycles), and the beatings (`osc2_offset` in hz mode, `low_beat`) to a whole number of beats. With `phase_reset` on, a hit on the grid starts and ends on the same point of its wave: every repeat is identical to the sample. The pitch is set when the note starts, from the tempo then.
- **The space** (`space`): `hard` snaps every pan to left, centre or right, as exact gains (one side is exactly silent); `alternate` puts each hit, a note or a ratchet repeat, fully on the other side, the switch on the hit's own sample (the low layer stays in the centre). `space_delay` makes one channel late by an exact number of samples (positive: the right): a few samples widen, twenty and more split a click in two (`micro_grid_tick`).
- **Pulses** (`pulse1..4`): four on / off rhythms exact to the sample, each with its mode (on the beat, or free from the note up to audio rates), its step length or rate, its own pattern length (1..16), a pattern of 16 steps, an offset in steps, an edge (one sample: a cut with its click; a few milliseconds soften it), a depth, and two masks: `open`, what its open steps open, and `open_not`, what its closed ones open (the pulse inverted), with the bits 1 main (sine, sub and click), 2 sine 2, 4 noise, 8 low, 16 ortho, 32 a hit of the low layer, 64 a restart of the noise's own envelope (the web draws them as toggles). Several pulses on one layer multiply (AND): the layer sounds where all are open. Different lengths (16, 15, 13, 7) drift apart and meet again only after a long cycle (`micro_pulse_lattice`). On the beat they count whole samples from the song's beat 0, so a step of a whole number of samples (6000 at 1/16 and 120 BPM, 48 kHz) is exactly that, every time; free, a step counts from the note (48 samples at 1000 Hz).

**micro, sine to noise (`ortho`).** The main sine can turn into a band of noise centred exactly on the note: `ortho` 0 is the sine itself, then the band opens from 2 Hz wide (a sine that breathes, its amplitude and phase wandering) to 12 kHz (noise), the level kept at the sine's. `ortho_mode`: smooth (a breath), stepped (held values: a digital grain, clicks at twice the band's width per second) or sparse (impulses of random sign: a dry crackle). Each key draws the same noise every time. A macro on `ortho` sweeps a tone into noise and back (`micro_ortho_field`: 1 kHz, stepped, halfway). A gate LFO with ortho (16) in `open` switches it at each step: noise on the open steps, the sine on the closed ones; `low hit` (32) and `noise env` (64) make each step that opens hit the low layer and restart the noise's envelope.

## Kick designer (`kick`)

One hit is a sine whose pitch and level are drawn, plus a click and a drive; every hit is the same waveform, so what is exported (Menu, Export audio) is the sample.

- **Pitch envelope** (`pitch_env_*`, 1 = `pitch_range` semitones above the final frequency, 0 = the final frequency): the first 5-30 ms make the punch (a fast fall from 2-4 octaves), the rest the body's "boing"; a slow fall from 7 octaves is a laser (`kick_laser`).
- **Level envelope** (`amp_env_*`): a held first segment then a fast fall is a hard, gated kick (`kick_hard_techno`); a long curved fall is a sub (`kick_long_sub`). `length` stretches both envelopes together.
- **Final frequency**: `freq` (45-60 Hz for most styles) or `pitch_mode` key, which puts the body on the note played: a kick tuned to the song, or a sub bass line.
- **Click** (`click_type`, `click_level`, `click_tone`, `click_decay`): noise is a beater, impulse a tick; high tone and short decay cut through a mix without adding level.
- **Drive** (`drive_shape`, `drive`, `drive_filter`, `drive_blend`): on the body only, before the level envelope's end; soft thickens, hard squares the body (louder harmonics on small speakers), fold growls.

## Hi-hat and cymbal designer (`hat`)

White noise and six band-limited squares (the analog machine's metal) through a high-pass and a low-pass, a band
of body taken from the noise, a drawn level envelope. Notes below A#2 (46) play the closed hat, A#2 and above the
open one (`open_length` times longer); a hit chokes the previous one (`choke`).

- **Noise or metal**: recorded house hats are noise (under 2 % of their energy in sharp partials): `metal_level`
  -60 (`hat_wide_house`, `hat_dark_tight`); 0 dB is the analog machine's metal (`hat_metal_classic`).
- **Body**: the high-pass at 300-500 Hz and a wide band (`bp_level` +6 dB, `bp_freq` 1-2.5 kHz, `bp_q` 0.7)
  keep the spectrum within about 8 dB from 500 Hz to 16 kHz, like recorded hats; `hp` 7-9 kHz is the thin
  bright one. `lp` 3-4 kHz makes it dark.
- **Two slopes**: a fast fall to 0.1 in 30 ms then a slower one to the end (-20 dB near 40 ms, -40 dB near 120 ms).
- **Width** (`width`): the noise decorrelated between the channels; 0.85 gives side 1.6 dB under mid. `vary_*`
  changes level, brightness or length from hit to hit, the same at every playback; `velocity_tone` and
  `velocity_decay` make a hard hit brighter and longer.
- **Cymbal**: a long `open_length` (20), the metal spread wider, a band at 4-5 kHz (`cymbal_wash`).

## Snare and clap designer (`snare`)

A sine body that falls `body_pitch` semitones to `body_freq`, a second mode of the drum (`body2_ratio` 1.59), the
wires (white noise through a low-, band- or high-pass), each under its drawn envelope.

- **Two layers**: `noise_delay` +3-5 ms puts the wires just after the body, an attack in two layers; negative,
  the wires lead.
- **Bright and long** (`snare_bright_long`): the wires through a wide band at 7 kHz, their tail at 0.22 s with a
  strong curve (-40 dB near 190 ms), the body at 250 Hz 7 dB under.
- **Clap** (`clap_wide_body`): `clap_bursts` 4, `clap_spacing` 8 ms (the crest at 25 ms), the noise through a
  band at 2.5 kHz, `width` near 1, and a low body (190 Hz) as loud as the noise's strongest octave.
- `attack_sample` layers a sample of the part's kit (a recorded snare) as in `kick`; `drive_*` saturates both
  layers.

## Granular (`grain`)

A held note is a cloud of grains cut from one sample of the part's kit (`"kit": "synth_textures"`, or your own recordings: long and tonal work best).

- **Where**: `position` chooses the place, `spray` blurs it (0: every grain the same slice, a static buzz; 0.05-0.2: alive), `scan` travels through the sample while the note is held (0 frozen, 0.1-0.3 a slow time stretch, 1 as recorded), independent of the pitch. A macro or an LFO on `position` is the classic gesture.
- **Texture**: `size` x `density` is the number of grains overlapping. Under 1 the grains are separate events (rain); 3-8 a smooth cloud; `size` under 30 ms with `jitter` 0 gives the grain rate a pitch of its own (`grain_buzz_lead`). `jitter` near 1 removes that pitch.
- **Window** (`shape`): 0.5 smooth; near 0 each grain is plucked (`grain_glass_rain`); near 1 with `reverse` 1 each grain swells and cuts (`grain_reverse_swell`).
- **Pitch**: the key transposes (C3 = as recorded; `keytrack` off for a drone), `pitch_spray` of 0.05-0.1 st is a chorus, several semitones a swarm, `octaves` adds a shimmer an octave up.
- 6 notes share 24 grains: a chord of dense clouds drops grains; lower the density or the size for chords.
