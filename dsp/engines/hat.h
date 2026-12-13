/* hat.h — hi-hat and cymbal designer: six square oscillators on the ratios of the classic analog metal (dosed against
 * white noise), a high-pass and a low-pass that open at the hit, a band of body under them (the "tss" of an open
 * hat), a drawn level envelope (up to 8 points with curves: a soft attack, a tail with two slopes), stereo width
 * (noise decorrelated between the channels, partials detuned between them), the closed and the open hat on two
 * ranges of notes (a new hit chokes the previous one), and the variation per hit or with the velocity one asks for.
 * Every hit is the same waveform but for that asked-for variation, which is the same at every playback.
 * References: the six-square metal of analog drum machines (published circuit analyses: 205.3, 304.4, 369.6, 522.7,
 * 540, 800 Hz); stereo noise as two uncorrelated sources (perc.h); envelope segments as dsp/env/mseg.h. */
#ifndef ENGINE_HAT_H
#define ENGINE_HAT_H

#include "../osc/polyblep.h"
#include "../voice/perc.h"
#include "engine.h"

#define HAT_VOICES 2
#define HAT_METALS 6
#define HAT_OPEN_NOTE 46 /* A#2 (General MIDI open hat) and above: the open hat; below: the closed one (General MIDI's 42 and 46) */

enum {
    HAT_P_VOLUME = 0, HAT_P_VELOCITY, HAT_P_LENGTH, HAT_P_OPEN_LENGTH, HAT_P_CHOKE,
    HAT_P_METAL_LEVEL, HAT_P_METAL_TUNE, HAT_P_METAL_SPREAD, HAT_P_NOISE_LEVEL,
    HAT_P_HP, HAT_P_LP, HAT_P_BP_FREQ, HAT_P_BP_Q, HAT_P_BP_LEVEL,
    HAT_P_FENV, HAT_P_FENV_DECAY, HAT_P_WIDTH,
    HAT_P_VARY_LEVEL, HAT_P_VARY_TONE, HAT_P_VARY_DECAY, HAT_P_VELOCITY_TONE, HAT_P_VELOCITY_DECAY,
    HAT_P_AMP_ENV,
    HAT_P_COUNT = HAT_P_AMP_ENV + PERC_ENV_PARAMS
};

extern const param_desc_t hat_params[HAT_P_COUNT];
extern const engine_ops_t hat_engine;

typedef struct {
    osc_t metal[2][HAT_METALS]; /* left, right */
    uint32_t na, nb;             /* the two noises, started again on every hit */
    float hp[2][2], lp[2][2];    /* the high- and low-pass integrators, per channel */
    svf_t bp[2];
    perc_line_t amp;
    float stretch;               /* of the envelope, for this hit */
    float gain;                  /* velocity and variation */
    float tone;                  /* octaves added to the filters, for this hit */
    float fenv;                  /* the filters' opening still left, in octaves */
    float choke;
    int32_t age;                 /* samples since the hit */
    int16_t skip;
    uint8_t on, choking;
} hat_voice_t;

typedef struct {
    float sr, inv_sr;
    float p[HAT_P_COUNT];
    mseg_shape_t amp;
    float amp_len;
    float vol_prev;
    uint32_t hits;               /* hits since the start: the variation's draw */
    int dirty;
    vpoly_t poly;
    hat_voice_t v[HAT_VOICES];
} hat_t;

#endif /* ENGINE_HAT_H */
