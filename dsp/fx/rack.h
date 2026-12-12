/* rack.h — the synth's effect rack: effects on the bus (phaser, flanger, chorus, tape delay, reverb of four types
 * with its shimmer, tape machine, gain, distortion, a four-band equalizer, an auto-pan, a stereo width, a rotary
 * speaker, a compressor, a ducker (the kick's pump, a drawn gain curve), and the output
 * filter, crush and limiter of the mix) run in the order of its places, with their parameter descriptors. The delay and
 * the reverb add their wet to the signal; the reverb takes what reaches it, the echoes too when it follows the
 * delay. Delay, reverb, shimmer and tape memory comes from a caller-provided arena; if it is too small the reverb
 * size and the maximum delay time shrink. An effect whose mix stays at 0 is fed silence, then stops being
 * computed after its tail (CPU). */
#ifndef RACK_H
#define RACK_H

#include "../core/smooth.h"
#include "../mod/params.h"
#include "../mod/tempo.h"
#include "busfx.h"
#include "chorus.h"
#include "comp.h"
#include "delay.h"
#include "duck.h"
#include "dist.h"
#include "eq.h"
#include "spatial.h"
#include "flanger.h"
#include "phaser.h"
#include "reverb.h"
#include "rotary.h"
#include "tape.h"

/* parameters: the bus effects first (the order of SYNTH_PARAM_CHORUS_MODE.. in synth.h), then the others (the order
 * of SYNTH_PARAM_PHASER_MIX..) */
enum {
    RACK_P_CHORUS_MODE = 0, RACK_P_CHORUS_MIX,
    RACK_P_DELAY_MIX, RACK_P_DELAY_TIME, RACK_P_DELAY_RATIO, RACK_P_DELAY_FEEDBACK, RACK_P_DELAY_TONE,
    RACK_P_DELAY_DRIVE, RACK_P_DELAY_WOW, RACK_P_DELAY_PINGPONG,
    RACK_P_REVERB_MIX, RACK_P_REVERB_DECAY, RACK_P_REVERB_DAMPING, RACK_P_REVERB_PREDELAY, RACK_P_REVERB_FREEZE,
    RACK_P_BUS_COUNT,
    RACK_P_PHASER_MIX = RACK_P_BUS_COUNT, RACK_P_PHASER_RATE, RACK_P_PHASER_CENTER, RACK_P_PHASER_DEPTH,
    RACK_P_PHASER_FEEDBACK, RACK_P_PHASER_STAGES,
    RACK_P_FLANGER_MIX, RACK_P_FLANGER_RATE, RACK_P_FLANGER_DELAY, RACK_P_FLANGER_DEPTH, RACK_P_FLANGER_FEEDBACK,
    RACK_P_SLOT_1, RACK_P_SLOT_6 = RACK_P_SLOT_1 + 5,
    RACK_P_TAPE, RACK_P_TAPE_WOW, RACK_P_TAPE_FLUTTER, RACK_P_TAPE_DRIVE, RACK_P_TAPE_HISS, RACK_P_TAPE_TONE,
    RACK_P_REVERB_SHIMMER, RACK_P_REVERB_SHIMMER_PITCH,
    RACK_P_SLOT_7, /* the seventh place, for the gain (added after the others: their ids stay) */
    RACK_P_GAIN,
    RACK_P_REVERB_TYPE, RACK_P_REVERB_SIZE, RACK_P_REVERB_LOWCUT, RACK_P_REVERB_WIDTH, /* appended: the ids stay */
    RACK_P_TAPE_MIX,
    RACK_P_SLOT_8, /* the eighth place, for the distortion */
    RACK_P_DRIVE_MODE, RACK_P_DRIVE_AMOUNT, RACK_P_DRIVE_TONE, RACK_P_DRIVE_MIX,
    RACK_P_TAPE_RATE, RACK_P_TAPE_SAG, /* appended: the ids stay */
    RACK_P_SLOT_9, RACK_P_SLOT_12 = RACK_P_SLOT_9 + 3, /* the places of the output filter, crush, saturation, limiter */
    RACK_P_EQ, RACK_P_EQ_LOW_FREQ, RACK_P_EQ_LOW_GAIN, RACK_P_EQ_MID1_FREQ, RACK_P_EQ_MID1_GAIN, RACK_P_EQ_MID1_Q,
    RACK_P_EQ_MID2_FREQ, RACK_P_EQ_MID2_GAIN, RACK_P_EQ_MID2_Q, RACK_P_EQ_HIGH_FREQ, RACK_P_EQ_HIGH_GAIN, /* the equalizer */
    RACK_P_DRIVE_LEVEL, /* the distortion's output level (appended: the ids stay) */
    RACK_P_AUTOPAN_DEPTH, RACK_P_AUTOPAN_RATE, RACK_P_AUTOPAN_SYNC, RACK_P_AUTOPAN_SHAPE, RACK_P_WIDTH, /* placing it */
    RACK_P_SLOT_13, RACK_P_SLOT_14, /* the places of the auto-pan and the width */
    RACK_P_SLOT_15, /* the place of the rotary speaker */
    RACK_P_ROTARY_MIX, RACK_P_ROTARY_SPEED, RACK_P_ROTARY_ACCEL, RACK_P_ROTARY_DRIVE, RACK_P_ROTARY_BALANCE,
    RACK_P_ROTARY_SPREAD,
    RACK_P_ROTARY_SLOW, RACK_P_ROTARY_FAST, /* the horn's speeds (the drum's follow), appended: the ids stay */
    RACK_P_SLOT_16, /* the place of the compressor */
    RACK_P_COMP_MIX, RACK_P_COMP_THRESHOLD, RACK_P_COMP_RATIO, RACK_P_COMP_KNEE, RACK_P_COMP_ATTACK, RACK_P_COMP_RELEASE,
    RACK_P_COMP_AUTO_RELEASE, RACK_P_COMP_MAKEUP, RACK_P_COMP_AUTO_MAKEUP, RACK_P_COMP_DETECTOR, RACK_P_COMP_SIDECHAIN,
    RACK_P_SLOT_17, /* the place of the ducker */
    RACK_P_DUCK_DEPTH, RACK_P_DUCK_ATTACK, RACK_P_DUCK_HOLD, RACK_P_DUCK_RELEASE, RACK_P_DUCK_CURVE, RACK_P_DUCK_TRIGGER,
    RACK_P_DUCK_SENS,
    RACK_P_COUNT
};
extern const param_desc_t rack_params[RACK_P_COUNT];
/* the effects, by the value of a place (RACK_P_SLOT_n) */
enum { RACK_PHASER = 0, RACK_FLANGER, RACK_CHORUS, RACK_DELAY, RACK_REVERB, RACK_TAPE, RACK_GAIN, RACK_DRIVE,
       RACK_OUTFILTER, RACK_CRUSH, RACK_LIMITER, RACK_EQ, RACK_AUTOPAN, RACK_WIDTH, RACK_ROTARY, RACK_COMP, RACK_DUCK, RACK_UNITS };
/* (the master's saturation is the distortion now) */
/* the parameter of place k (0..RACK_UNITS-1) */
static inline int rack_slot_param(int k)
{
    return k < 6 ? RACK_P_SLOT_1 + k : k == 6 ? RACK_P_SLOT_7 : k == 7 ? RACK_P_SLOT_8 : k < 12 ? RACK_P_SLOT_9 + k - 8
                                                                         : k < 15 ? RACK_P_SLOT_13 + k - 12 : k == 15 ? RACK_P_SLOT_16 : RACK_P_SLOT_17;
}

#define RACK_SHIMMER_LEN 4096 /* a power of two: the transposer's window, in samples at 48 kHz (85 ms) */

typedef struct {
    float sr;
    float p[RACK_P_COUNT]; /* physical values */
    uint8_t order[RACK_UNITS]; /* the effects in the order they run: each once (rack_resolve) */
    phaser_t phaser;
    flanger_t flanger;
    tape_t tape;
    dist_t drive[2]; /* the distortion, one per side */
    eq_t eq;
    float drive_mix, drive_lev; /* the distortion's mix as it glides (5 ms), and its output gain last block (linear) */
    float drive_x;              /* 0 idle .. 1 running: the fade between the signal and the distortion's output */
    float glide_k;              /* one-pole coefficient per block, 5 ms */
    autopan_t autopan;
    rotary_t rotary;
    comp_t comp;
    duck_t duck;
    const float *keyL, *keyR;   /* the compressor's and the ducker's key for this block (NULL: the signal itself), set by the owner */
    float width_prev;
    float beat, bpm;            /* where the tempo is (beats) and how fast (bpm), set by the synth each block */
    int has_tape;
    chorus_t chorus;
    delay_t delay;
    reverb_t reverb;
    int has_delay, has_reverb;
    float delay_max_s;
    smooth_t sm_dmix, sm_rmix, sm_gain;
    float dmix_prev, rmix_prev, gain_prev, tmix_prev; /* gain: linear */
    float delay_idle_s, reverb_idle_s; /* time spent with mix 0 */
    int dirty;
    float pl[SYNTH_BLOCK], pr[SYNTH_BLOCK]; /* echoes of this block not added to the signal yet */
    /* shimmer: the reverb's own output, transposed, comes back into it (a block late) */
    float *sh_buf, sh_fb[SYNTH_BLOCK]; /* the transposer's line: the last sh_len floats of the arena */
    int sh_len;                        /* RACK_SHIMMER_LEN, doubled at 96 kHz and above */
    float sh_amount, sh_rate, sh_ph; /* 0..1; delay slope (ratio - 1) / window per sample; phase of the two taps */
    int sh_w, sh_run;
    int pending;
    /* the effects on the whole mix; their settings come from the synth's own parameters (synth.c) */
    busfx_filter_t outf;
    busfx_crush_t crush;
    busfx_lim_t lim;
} rack_t;

/* mem/mem_floats: arena for the tape's and the shimmer's lines, the reverb and the delay (may be NULL/0: then only
 * the phaser, the flanger and the chorus are available). */
void rack_init(rack_t *f, float sample_rate, float *mem, size_t mem_floats, float max_delay_s, float reverb_size);
/* Something went non-finite: every line and filter emptied, the settings kept. */
void rack_recover(rack_t *f, float *mem, size_t mem_floats, float max_delay_s, float reverb_size);
/* Parameter index (RACK_P_...), normalized value. */
void rack_set_param(rack_t *f, int id, float norm);
/* Where the tempo is, before a block: the auto-pan's grid, and the echo time when it follows a division of the
 * tempo (delay_div: an index of tempo_div_labels, 0 = free). */
void rack_tempo(rack_t *f, const tempo_t *t, int delay_div);
/* Processes one block in place (n <= SYNTH_BLOCK): the effects in the order of the places. */
void rack_process(rack_t *f, float *L, float *R, int n);

#endif /* RACK_H */
