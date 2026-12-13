/* synth.h — the single public API of the synthesis engine.
 * The calls on one instance must come from one thread at a time (normally the audio thread): a multi-threaded
 * host forwards MIDI and parameter changes to it through a lock-free queue (see host/).
 * Parameter names, ranges and help: docs/catalog.md (generated from the descriptor tables). */
#ifndef SYNTH_H
#define SYNTH_H

#include <stddef.h>
#include <stdint.h>

#include "core/dsp.h" /* SYNTH_BLOCK */

typedef enum {
    SYNTH_ENGINE_NONE = -1, /* a part with no engine (off) */
    SYNTH_ENGINE_VA = 0,   /* subtractive: 2 oscillators (unison, sync, poly-mod) + noise, SVF / ladder / formant, 2 ADSR, LFOs */
    SYNTH_ENGINE_MODAL,    /* physical modelling: struck/bowed resonator banks (bells, bars, glass, piano) */
    SYNTH_ENGINE_DRUMS,    /* drum machine: analog, hybrid and glitch kits, GM drum notes */
    SYNTH_ENGINE_MONO,     /* classic monosynth: 3 oscillators, 24 dB ladder, contours, glide */
    SYNTH_ENGINE_FM6,      /* 6-operator FM: 32 algorithms, rate/level envelopes, sysex import */
    SYNTH_ENGINE_WT,       /* wavetable: 2 morphing wavetable oscillators, warps, unison, mod matrix */
    SYNTH_ENGINE_SAMPLER,  /* drum sampler: a kit of samples (synth_part_kit), 16 pads with their own settings */
    SYNTH_ENGINE_DRONE,    /* drone machine: wandering partials, warm body, air, sparkles; glacial .. warm */
    SYNTH_ENGINE_MICRO,    /* precision sines: per-sample envelopes, fixed pitch, clicks, bursts, ratchets, gates */
    SYNTH_ENGINE_PIANO,    /* modal piano: inharmonic string modes struck by a nonlinear felt hammer, unison, dampers */
    SYNTH_ENGINE_KICK,     /* kick drum designer: a sine body under drawn pitch and level envelopes, click, drive */
    SYNTH_ENGINE_GRAIN,    /* granular: clouds of grains cut from a sample of the part's kit (synth_part_kit) */
    SYNTH_ENGINE_HAT,      /* hi-hat and cymbal designer: metal squares and stereo noise, filters, drawn envelope */
    SYNTH_ENGINE_SNARE,    /* snare and clap designer: a drawn body, the wires' noise, clap bursts, stereo width */
    SYNTH_ENGINE_COUNT
} synth_engine_t;

/* Parameter identifiers:
 *   0 .. 255  : parameters of the current engine (e.g. VA_P_CUTOFF in engines/va.h);
 *   >= 256    : global parameters below (master and effect bus), independent of the engine. */
#define SYNTH_PARAM_GLOBAL 256
enum {
    SYNTH_PARAM_MASTER_DB = SYNTH_PARAM_GLOBAL, /* -60 .. +6 dB, default 0 dB */
    /* effect bus: chorus, tape delay, plate reverb (all off by default; their order: SYNTH_PARAM_FX_SLOT_1..6) */
    SYNTH_PARAM_CHORUS_MODE,     /* off, I, II, I+II, ensemble          (CC 93 sets the mix) */
    SYNTH_PARAM_CHORUS_MIX,
    SYNTH_PARAM_DELAY_MIX,       /* CC 94 */
    SYNTH_PARAM_DELAY_TIME,      /* seconds */
    SYNTH_PARAM_DELAY_RATIO,
    SYNTH_PARAM_DELAY_FEEDBACK,
    SYNTH_PARAM_DELAY_TONE,
    SYNTH_PARAM_DELAY_DRIVE,
    SYNTH_PARAM_DELAY_WOW,
    SYNTH_PARAM_DELAY_PINGPONG,
    SYNTH_PARAM_REVERB_MIX,      /* CC 91 */
    SYNTH_PARAM_REVERB_DECAY,
    SYNTH_PARAM_REVERB_DAMPING,
    SYNTH_PARAM_REVERB_PREDELAY,
    SYNTH_PARAM_REVERB_FREEZE,   /* CC 69 >= 64 */
    /* tempo: internal BPM or MIDI clock (0xF8 ticks, 0xFA start, 0xFB continue, 0xFC stop via synth_midi) */
    SYNTH_PARAM_TEMPO,           /* 20 .. 300 BPM, default 120 */
    SYNTH_PARAM_CLOCK,           /* internal / midi */
    SYNTH_PARAM_DELAY_SYNC,      /* off, or a division (1/16, 1/8d, 1/4...): the delay time follows the tempo */
    /* microtuning (octave-repeating, 12 notes): a preset or 12 custom offsets in cents */
    SYNTH_PARAM_TUNING,          /* equal, just, pythagorean, meantone, werckmeister, custom */
    SYNTH_PARAM_TUNING_ROOT,     /* pitch class the tuning is built on (C .. B) */
    SYNTH_PARAM_TUNE_0,          /* custom: offset of each degree from root, -100 .. +100 cents (12 ids) */
    SYNTH_PARAM_TUNE_11 = SYNTH_PARAM_TUNE_0 + 11,
    SYNTH_PARAM_A4_HZ,           /* concert pitch: frequency of A4, 415 .. 466 Hz, default 440 */
    /* output filter: on every part's output, after its engine and before the effects (off by default) */
    SYNTH_PARAM_OUT_FILTER,      /* off, lp, hp, bp (12 dB state-variable) */
    SYNTH_PARAM_OUT_CUTOFF,      /* 20 .. 20000 Hz */
    SYNTH_PARAM_OUT_RESO,        /* 0 .. 1 */
    /* crush: after the output filter, the resolution and the sample rate brought down (24 bits, 48 kHz = off) */
    SYNTH_PARAM_CRUSH_BITS,      /* 2 .. 24 bits */
    SYNTH_PARAM_CRUSH_RATE,      /* 200 .. 48000 Hz (sample and hold) */
    /* master: after the master level, a saturation (2x oversampled) then a look-ahead limiter (both off by default) */
    SYNTH_PARAM_SATURATION,      /* off, soft, tube, hard: kept for older patches and the API, it sets the rack's distortion
                                    (SYNTH_PARAM_DRIVE_*: that mode, the drive + 9 dB, the tone, all wet, its level
                                    -9 dB: the old saturation's scaling into and out of it; off: dry) */
    SYNTH_PARAM_SATURATION_DRIVE, /* 0 .. 24 dB */
    SYNTH_PARAM_SATURATION_TONE, /* 1000 .. 20000 Hz (low-pass after the shaper) */
    SYNTH_PARAM_LIMITER,         /* off, on */
    SYNTH_PARAM_LIMITER_GAIN,    /* 0 .. 18 dB into the limiter */
    SYNTH_PARAM_LIMITER_CEILING, /* -12 .. 0 dBFS, the highest peak out */
    SYNTH_PARAM_LIMITER_RELEASE, /* 0.01 .. 1 s */
    /* phaser and flanger, first on the effect bus by default (off at mix 0, the default) */
    SYNTH_PARAM_PHASER_MIX,      /* 0 .. 1 (1: half dry, half phased) */
    SYNTH_PARAM_PHASER_RATE,     /* 0.02 .. 10 Hz */
    SYNTH_PARAM_PHASER_CENTER,   /* 100 .. 5000 Hz, the middle of the sweep */
    SYNTH_PARAM_PHASER_DEPTH,    /* 0 .. 1 (up to 4 octaves of sweep) */
    SYNTH_PARAM_PHASER_FEEDBACK, /* -0.9 .. 0.9 */
    SYNTH_PARAM_PHASER_STAGES,   /* 2, 4, 6, 8, 10, 12 all-pass stages */
    SYNTH_PARAM_FLANGER_MIX,     /* 0 .. 1 (1: half dry, half delayed) */
    SYNTH_PARAM_FLANGER_RATE,    /* 0.02 .. 10 Hz */
    SYNTH_PARAM_FLANGER_DELAY,   /* 0.5 .. 10 ms, the longest delay of the sweep */
    SYNTH_PARAM_FLANGER_DEPTH,   /* 0 .. 1 */
    SYNTH_PARAM_FLANGER_FEEDBACK, /* -0.9 .. 0.9 */
    /* the effect rack: which effect sits at each place of the bus, in the order the signal goes through */
    SYNTH_PARAM_FX_SLOT_1,       /* phaser, flanger, chorus, delay, reverb, tape, gain, drive, outfilter, crush, limiter, eq, autopan, width, rotary, comp, duck (default: in that order; the 7th to 15th places: SYNTH_PARAM_FX_SLOT_7 .. _15) */
    SYNTH_PARAM_FX_SLOT_6 = SYNTH_PARAM_FX_SLOT_1 + 5,
    /* tape: wow, flutter, saturation, loss of highs and hiss on the whole signal (a place of the rack) */
    SYNTH_PARAM_TAPE,            /* off, on */
    SYNTH_PARAM_TAPE_WOW,        /* 0 .. 1 (1: about 2 % of slow pitch wander) */
    SYNTH_PARAM_TAPE_FLUTTER,    /* 0 .. 1 (1: about 0.15 % of fast pitch flutter) */
    SYNTH_PARAM_TAPE_DRIVE,      /* 0 .. 1 (0 .. 18 dB into the saturation) */
    SYNTH_PARAM_TAPE_HISS,       /* 0 .. 1 */
    SYNTH_PARAM_TAPE_TONE,       /* 1000 .. 18000 Hz (the loss of highs) */
    /* shimmer: the reverb's tail comes back into it transposed */
    SYNTH_PARAM_REVERB_SHIMMER,  /* 0 .. 1 */
    SYNTH_PARAM_REVERB_SHIMMER_PITCH, /* octave up, fifth up, twelfth up, octave down */
    /* gain: a plain level at its place of the rack (its seventh effect, at the end by default) */
    SYNTH_PARAM_FX_SLOT_7,       /* the seventh place of the rack (default: gain) */
    SYNTH_PARAM_GAIN_DB,         /* -24 .. +24 dB, default 0 (untouched) */
    /* the reverb's kind and space */
    SYNTH_PARAM_REVERB_TYPE,     /* plate, room, hall, spring (default plate) */
    SYNTH_PARAM_REVERB_SIZE,     /* 0 .. 1: half to twice its type's size (0.5) */
    SYNTH_PARAM_REVERB_LOWCUT,   /* 20 (off) .. 1000 Hz */
    SYNTH_PARAM_REVERB_WIDTH,    /* 0 (mono) .. 1 (its own stereo) */
    SYNTH_PARAM_TAPE_MIX,        /* dry / wet of the tape: 0 .. 1 (default 1, all through it) */
    /* distortion: a drive into a shape, oversampled, at its place of the rack (the eighth, at the end by default) */
    SYNTH_PARAM_FX_SLOT_8,       /* the eighth place of the rack (default: drive) */
    SYNTH_PARAM_DRIVE_MODE,      /* soft, tube, hard, fold */
    SYNTH_PARAM_DRIVE_AMOUNT,    /* 0 .. 36 dB */
    SYNTH_PARAM_DRIVE_TONE,      /* 500 .. 20000 Hz */
    SYNTH_PARAM_DRIVE_MIX,       /* dry / wet: 0 (off, default) .. 1 */
    SYNTH_PARAM_TAPE_RATE,       /* speed of the tape's wow: 0.1 .. 4 Hz (default 0.55) */
    SYNTH_PARAM_TAPE_SAG,        /* the tape now and then drags, the pitch dips: 0 (never, default) .. 1 */
    SYNTH_PARAM_FX_SLOT_9,       /* places 9 .. 12 of the rack: the output filter, the crush, the limiter and the equalizer
                                    are effects of the rack too (outfilter, crush, limiter, eq); by default these places
                                    name nothing, so the filter and the crush run first, the equalizer and the limiter last */
    SYNTH_PARAM_FX_SLOT_12 = SYNTH_PARAM_FX_SLOT_9 + 3,
    /* equalizer: a low shelf, two bells and a high shelf on the whole signal, at its place of the rack (by
       default it runs after the distortion, before the limiter) */
    SYNTH_PARAM_EQ,              /* off (default), on */
    SYNTH_PARAM_EQ_LOW_FREQ,     /* 20 .. 1000 Hz (100) */
    SYNTH_PARAM_EQ_LOW_GAIN,     /* -18 .. +18 dB (0) */
    SYNTH_PARAM_EQ_MID1_FREQ,    /* 30 .. 16000 Hz (500) */
    SYNTH_PARAM_EQ_MID1_GAIN,    /* -18 .. +18 dB (0) */
    SYNTH_PARAM_EQ_MID1_Q,       /* 0.3 .. 12 (1) */
    SYNTH_PARAM_EQ_MID2_FREQ,    /* 30 .. 16000 Hz (2500) */
    SYNTH_PARAM_EQ_MID2_GAIN,    /* -18 .. +18 dB (0) */
    SYNTH_PARAM_EQ_MID2_Q,       /* 0.3 .. 12 (1) */
    SYNTH_PARAM_EQ_HIGH_FREQ,    /* 1000 .. 20000 Hz (8000) */
    SYNTH_PARAM_EQ_HIGH_GAIN,    /* -18 .. +18 dB (0) */
    SYNTH_PARAM_DRIVE_LEVEL,     /* the distortion's output level: -24 .. +12 dB (0), following its mix */
    /* placing the sound: an auto-pan and a stereo width, at their places of the rack */
    SYNTH_PARAM_AUTOPAN_DEPTH,   /* 0 (off, default) .. 1 (side to side) */
    SYNTH_PARAM_AUTOPAN_RATE,    /* 0.05 .. 10 Hz (0.5), when not synced */
    SYNTH_PARAM_AUTOPAN_SYNC,    /* off, or a tempo division (one cycle, locked to the beat) */
    SYNTH_PARAM_AUTOPAN_SHAPE,   /* sine, triangle */
    SYNTH_PARAM_WIDTH,           /* 0 mono .. 1 as it is (default) .. 2 twice as wide */
    SYNTH_PARAM_FX_SLOT_13,      /* places 13 and 14 of the rack (default: none) */
    SYNTH_PARAM_FX_SLOT_14,
    SYNTH_PARAM_FX_SLOT_15,      /* place 15 of the rack (default: none) */
    /* a rotary speaker cabinet: a horn and a drum turning, heard by two microphones (by default before the delay) */
    SYNTH_PARAM_ROTARY_MIX,      /* 0 (off, default) .. 1 (all through the cabinet) */
    SYNTH_PARAM_ROTARY_SPEED,    /* stop, slow (default), fast */
    SYNTH_PARAM_ROTARY_ACCEL,    /* 0.25 .. 4 (1): how quickly the rotors reach a new speed */
    SYNTH_PARAM_ROTARY_DRIVE,    /* 0 (clean, default) .. 1: the cabinet's tube amplifier */
    SYNTH_PARAM_ROTARY_BALANCE,  /* -1 (drum only) .. 0 (default) .. 1 (horn only) */
    SYNTH_PARAM_ROTARY_SPREAD,   /* 0 (mono) .. 1 (microphones on opposite sides), 0.8 */
    SYNTH_PARAM_ROTARY_SLOW,     /* the horn's slow speed, 0.2 .. 3 Hz (0.8); the drum turns a little slower */
    SYNTH_PARAM_ROTARY_FAST,     /* the horn's fast speed, 2 .. 10 Hz (6.7) */
    SYNTH_PARAM_FX_SLOT_16,      /* place 16 of the rack (default: none) */
    /* a compressor (by default after the width, before the limiter); off at mix 0 */
    SYNTH_PARAM_COMP_MIX,        /* 0 (off, default) .. 1 (all compressed); between: parallel compression */
    SYNTH_PARAM_COMP_THRESHOLD,  /* -60 .. 0 dBFS (-18) */
    SYNTH_PARAM_COMP_RATIO,      /* 1 .. 20 (4) */
    SYNTH_PARAM_COMP_KNEE,       /* 0 (hard) .. 24 dB (6): the width of the soft knee */
    SYNTH_PARAM_COMP_ATTACK,     /* 0.0001 .. 0.3 s (0.01) */
    SYNTH_PARAM_COMP_RELEASE,    /* 0.01 .. 2 s (0.15) */
    SYNTH_PARAM_COMP_AUTO_RELEASE, /* off, on (default): a quick and a slow release together */
    SYNTH_PARAM_COMP_MAKEUP,     /* -12 .. 24 dB (0) after the compression */
    SYNTH_PARAM_COMP_AUTO_MAKEUP, /* off, on (default): half the reduction of a full-scale sound added back */
    SYNTH_PARAM_COMP_DETECTOR,   /* peak (default), rms */
    SYNTH_PARAM_COMP_SIDECHAIN,  /* 20 .. 500 Hz (60): the lows left out of the measure */
    SYNTH_PARAM_FX_SLOT_17,      /* place 17 of the rack (default: none) */
    /* a ducker, the kick's pump drawn as a gain curve (by default after the width, before the compressor); off at depth 0 */
    SYNTH_PARAM_DUCK_DEPTH,      /* 0 (off, default) .. 48 dB at each hit */
    SYNTH_PARAM_DUCK_ATTACK,     /* 0.0005 .. 0.05 s (0.002) */
    SYNTH_PARAM_DUCK_HOLD,       /* 0 .. 0.25 s (0.01) */
    SYNTH_PARAM_DUCK_RELEASE,    /* 0.02 .. 1 s (0.2) */
    SYNTH_PARAM_DUCK_CURVE,      /* -1 (quick then slow) .. 0 (straight in dB) .. 1 (late) */
    SYNTH_PARAM_DUCK_TRIGGER,    /* off (the key's hits, default) or a division of the tempo */
    SYNTH_PARAM_DUCK_SENS,       /* -60 .. 0 dBFS (-30): the key's level that counts as a hit */
    SYNTH_PARAM_GLOBAL_END
};

/* ---- Parts (multitimbral) ----
 * SYNTH_PARTS parts play at the same time, each with its own engine, parameters, MIDI channel, key range
 * and mixer strip; they share the effect bus. At init only part 0 is on (engine va, omni, send 1), so the
 * single-part functions below behave as before: synth_set_engine and synth_set_param address part 0. */
#ifndef SYNTH_PARTS
#define SYNTH_PARTS 8 /* a target lowers it: one part's state is ~40 KB (the largest engine), an instance ~340 KB */
#endif

#define SYNTH_PART_PARAM 512
enum {
    SYNTH_PART_LEVEL = SYNTH_PART_PARAM, /* -60 .. +12 dB, default 0 */
    SYNTH_PART_PAN,                      /* -1 .. 1 balance, default 0 */
    SYNTH_PART_MUTE,                     /* off / on */
    SYNTH_PART_CHANNEL,                  /* 0 = omni, 1..16; default: part k listens to channel k + 1, part 0 omni */
    SYNTH_PART_KEY_LO,                   /* lowest note played by the part (splits), default 0 */
    SYNTH_PART_KEY_HI,                   /* highest note, default 127 */
    SYNTH_PART_TRANSPOSE,                /* -48 .. +48 semitones */
    SYNTH_PART_FX_SEND,                  /* 0..1 of the part into the effect bus (the rest bypasses it), default 1 */
    SYNTH_PART_MPE,                      /* off / on: notes on channels 2..16 carry their own bend, pressure, slide (CC 74) */
    SYNTH_PART_MPE_BEND,                 /* per-note bend range, 0 .. 96 semitones, default 48 */
    /* the note effects, between the keys and the engine, in this order (dsp/mod/notefx.h); all off by default */
    SYNTH_PART_CHORD,                    /* off, octave, fifth, power, major, minor, sus2, sus4, maj7, min7, dom7, triad, seventh */
    SYNTH_PART_SCALE,                    /* off, major, minor, dorian, phrygian, lydian, mixolydian, harmonic_minor, ... blues */
    SYNTH_PART_SCALE_ROOT,               /* C .. B */
    SYNTH_PART_ARP,                      /* off, up, down, updown, played, random */
    SYNTH_PART_ARP_RATE,                 /* 1/4, 1/8, 1/8t, 1/16, 1/16t, 1/32 of the tempo, default 1/16 */
    SYNTH_PART_ARP_OCTAVES,              /* 1 .. 4 */
    SYNTH_PART_ARP_GATE,                 /* 0.05 .. 1 of a step, default 0.5 */
    SYNTH_PART_ARP_HOLD,                 /* off / on: the notes kept after the keys are released, until the next key */
    SYNTH_PART_RANDOM,                   /* off / on */
    SYNTH_PART_RANDOM_VELOCITY,          /* 0 .. 1, default 0.3 */
    SYNTH_PART_RANDOM_SKIP,              /* 0 .. 1: the chance a note is not played */
    SYNTH_PART_RANDOM_PITCH,             /* 0 .. 1: the chance a note moves one step of the scale */
    /* dynamics: the velocities as they come in, before the other note effects (appended: the ids stay) */
    SYNTH_PART_DYNAMICS,                 /* off / on */
    SYNTH_PART_VELOCITY_GAIN,            /* -64 .. +64 velocity steps added, default 0 */
    SYNTH_PART_VELOCITY_COMPRESS,        /* 0 .. 1: brought toward the middle (64), 1 = all alike; default 0 */
    SYNTH_PART_VELOCITY_CURVE,           /* -1 (softer) .. 0 .. +1 (harder), default 0 */
    SYNTH_PART_VELOCITY_MIN,             /* 1 .. 127, default 1 */
    SYNTH_PART_VELOCITY_MAX,             /* 1 .. 127, default 127 */
    SYNTH_PART_PARAM_END
};

/* Modulation of a part (same for every engine): 8 macros, 2 LFOs (free or tempo-synced), 2 MSEGs, MIDI
 * sources, 8 routes onto the engine's realtime parameters. Ids SYNTH_MOD_PARAM + index; names, ranges and
 * help in docs/catalog.md ("macro1", "mlfo1_sync", "mseg1_t2", "route1_destination"...). */
#define SYNTH_MOD_PARAM 1024

/* ---- Mixer (optional) ----
 * A mixing desk around the parts, for a host that plays several instruments together (a song): each part gets a
 * strip with an effect rack of its own, and SYNTH_MIX_BUSES buses with theirs collect groups and sends; the synth's
 * own effects (the SYNTH_PARAM_* above) and master level follow, as the master of the desk. A strip: the part
 * through its rack, then its fader (SYNTH_PART_LEVEL, PAN, MUTE), then to the master (through SYNTH_PART_FX_SEND, as
 * without the mixer) or to a bus, and to any bus by a send. A bus: what it got through its rack, its level, into the
 * master. The compressor of a channel can listen to a part instead of itself (SYNTH_MIX_KEY). It lives in memory the
 * caller gives (synth_mixer_attach); without it the synth runs as before, and synth_mix_param does nothing. */
#ifndef SYNTH_MIX_BUSES
#define SYNTH_MIX_BUSES 4 /* 1 .. 8 */
#endif
#define SYNTH_MIX_STRIP(part) (part)   /* channel numbers for synth_mix_param: the strip of a part, 0 .. SYNTH_PARTS - 1 */
#define SYNTH_MIX_BUS(bus) (64 + (bus)) /* a bus, 0 .. SYNTH_MIX_BUSES - 1 */
#define SYNTH_MIX_PARAM 2048
enum {
    SYNTH_MIX_LEVEL = SYNTH_MIX_PARAM, /* a bus: -60 .. +12 dB into the master, default 0 */
    SYNTH_MIX_MUTE,                    /* a bus: off / on */
    SYNTH_MIX_OUT,                     /* a strip: master (default), bus1 .. (not faded: set it before playing) */
    SYNTH_MIX_KEY,                     /* what the channel's compressor listens to: 0 itself (default), n part n */
    SYNTH_MIX_SEND_1,                  /* a strip: 0 (default) .. 1 of it, after the fader, also into bus 1 .. */
    SYNTH_MIX_PARAM_END = SYNTH_MIX_SEND_1 + SYNTH_MIX_BUSES
};

/* ---- Instances ----
 * Every function takes the instance it acts on. An instance lives in memory the caller provides (dsp/ never
 * allocates): synth_create places one in synth_size() bytes (a plugin: one per plugin instance); synth_default
 * is a ready static instance (the board, the tools, the tests). Instances are independent, except the engines'
 * read-only tables (wavetables...), shared and built by the first synth_init: initialize the first instance
 * before using several from different threads. One instance is used by one thread at a time. */
typedef struct synth synth_t;

/* Bytes one instance needs (its state and its effect memory). */
size_t synth_size(void);
/* Places an instance in mem (synth_size() bytes, 16-byte aligned) and initializes it; NULL if mem does not fit. */
synth_t *synth_create(void *mem, size_t bytes, float sample_rate);
/* The static instance (DSP_FAST_DATA state, DSP_LARGE_DATA effect memory); call synth_init on it first. */
synth_t *synth_default(void);

/* 1 if this build has the engine. A build may leave engines out (a board with one instrument: SYNTH_NO_<NAME>,
 * engines/registry.h); their identifiers stay, and asking for one changes nothing. */
int synth_engine_available(synth_engine_t engine);

/* Sets the engine of a part (SYNTH_ENGINE_NONE switches it off); same fade as synth_set_engine. An engine this
 * build does not have is ignored: the part keeps the one it has. */
void synth_part_engine(synth_t *s, int part, synth_engine_t engine);

/* Sets a parameter of a part: an engine parameter id (0..255), a SYNTH_PART_* id or a modulation id
 * (SYNTH_MOD_PARAM + index); value normalized in
 * [0, 1] like synth_set_param. Global ids (SYNTH_PARAM_GLOBAL..) are accepted and ignore the part. */
void synth_part_param(synth_t *s, int part, int id, float value);

/* Gives a part a sample kit (format: core/kit.h), played by the engines that play samples (sampler). The kit
 * is read where it lies, never copied: it must stay valid and unchanged until the part gets another one (or
 * NULL) or synth_init is called. Notes sounding on the part stop at once. Invalid kits are ignored (no
 * samples). synth_init removes every part's kit. */
void synth_part_kit(synth_t *s, int part, const void *kit, size_t bytes);

/* Bytes the mixer of an instance needs (several megabytes: a full effect memory per strip and per bus). */
size_t synth_mixer_size(void);
/* Gives the instance its mixer, placed in mem (synth_mixer_size() bytes, 16-byte aligned, valid as long as the
 * instance is used) and at its defaults: every strip to the master, racks off, so the sound is the same (to the last
 * bit or two) until something is set. NULL takes it away. Returns 1 if the instance has a mixer afterwards. Not while another thread
 * renders. synth_init puts an attached mixer back to its defaults; synth_create starts without one. */
int synth_mixer_attach(synth_t *s, void *mem, size_t bytes);
/* Sets a parameter of a mixer channel (SYNTH_MIX_STRIP(part), SYNTH_MIX_BUS(bus)): a SYNTH_MIX_* id, an effect of
 * its rack by the same id as the synth's (SYNTH_PARAM_CHORUS_MODE .. SYNTH_PARAM_REVERB_FREEZE,
 * SYNTH_PARAM_DELAY_SYNC, SYNTH_PARAM_OUT_FILTER .. SYNTH_PARAM_CRUSH_RATE, SYNTH_PARAM_LIMITER and above); value
 * normalized in [0, 1] like synth_set_param. Ignored without a mixer. */
void synth_mix_param(synth_t *s, int channel, int id, float value);

/* Initializes all state (no allocation). Default engine: SYNTH_ENGINE_VA (the first engine of the build if it has
 * no va), effects off. The sample rate is taken between SYNTH_SR_MIN and SYNTH_SR_MAX (48 kHz if it is not a positive
 * number). */
#define SYNTH_SR_MIN 8000.0f
#define SYNTH_SR_MAX 384000.0f
void synth_init(synth_t *s, float sample_rate);

/* Switches engine. If voices are sounding, they fade out first (3 ms, as stolen voices do);
 * subsequent events wait until the switch is done. Effects keep running (tails continue). */
void synth_set_engine(synth_t *s, synth_engine_t engine);

/* Complete MIDI message (status + data, running status already resolved), 1 to 3 bytes; real-time clock
 * messages (1 byte) drive the tempo when SYNTH_PARAM_CLOCK = midi.
 * sample_offset: offset in samples from the start of the next synth_render
 * (0 if unknown). Time resolution is one block (SYNTH_BLOCK samples). */
void synth_midi(synth_t *s, const uint8_t *msg, int len, int sample_offset);

/* Sets a parameter; value is normalized in [0, 1] (descriptor curve). Smoothed internally. */
void synth_set_param(synth_t *s, int id, float value);

/* Produces n stereo samples (any n; split internally into SYNTH_BLOCK blocks). */
void synth_render(synth_t *s, float *L, float *R, int n);

#endif /* SYNTH_H */
