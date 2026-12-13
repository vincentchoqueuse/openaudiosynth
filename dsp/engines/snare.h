/* snare.h — snare and clap designer: a body (a sine whose pitch falls at the hit, and an optional second mode of the
 * drum) under a drawn level envelope, the wires (white noise through a low-, band- or high-pass, its own drawn
 * envelope, before or after the body), a clap's bursts of noise before its tail, stereo width (the noise
 * decorrelated between the channels), a drive, an attack from a sample of the part's kit, and the variation per hit
 * or with the velocity one asks for. Every hit is the same waveform but for that asked-for variation.
 * References: the snare as a tone plus noise starting slightly before it (common subtractive recipes); a clap as
 * three or four short noise bursts before a decaying tail (analog drum machine clap circuits); a membrane's second
 * mode near 1.59 times the first (the circular membrane's Bessel zeros); envelope segments as dsp/env/mseg.h. */
#ifndef ENGINE_SNARE_H
#define ENGINE_SNARE_H

#include "../fx/dist.h"
#include "../voice/perc.h"
#include "engine.h"

#define SNARE_VOICES 2
#define SNARE_BURSTS 8

enum {
    SNARE_P_VOLUME = 0, SNARE_P_VELOCITY, SNARE_P_LENGTH,
    SNARE_P_BODY_LEVEL, SNARE_P_BODY_FREQ, SNARE_P_BODY_PITCH, SNARE_P_BODY_PITCH_DECAY,
    SNARE_P_BODY2_LEVEL, SNARE_P_BODY2_RATIO,
    SNARE_P_NOISE_LEVEL, SNARE_P_NOISE_FILTER, SNARE_P_NOISE_CUTOFF, SNARE_P_NOISE_Q, SNARE_P_NOISE_DELAY,
    SNARE_P_CLAP_BURSTS, SNARE_P_CLAP_SPACING, SNARE_P_CLAP_SPREAD,
    SNARE_P_WIDTH,
    SNARE_P_DRIVE_MODE, SNARE_P_DRIVE, SNARE_P_DRIVE_TONE, SNARE_P_DRIVE_MIX,
    SNARE_P_VARY_LEVEL, SNARE_P_VARY_TONE, SNARE_P_VARY_DECAY, SNARE_P_VELOCITY_TONE, SNARE_P_VELOCITY_DECAY,
    SNARE_P_ATTACK_SAMPLE, /* then the six other settings of the attack (perc_attack_settings) */
    SNARE_P_BODY_ENV = SNARE_P_ATTACK_SAMPLE + 7,
    SNARE_P_NOISE_ENV = SNARE_P_BODY_ENV + PERC_ENV_PARAMS,
    SNARE_P_COUNT = SNARE_P_NOISE_ENV + PERC_ENV_PARAMS
};

extern const param_desc_t snare_params[SNARE_P_COUNT];
extern const engine_ops_t snare_engine;

typedef struct {
    float ph, ph2;                /* the body's two phases, in turns */
    float drop;                   /* the pitch drop still left, in semitones */
    uint32_t na, nb;              /* the two noises, started again on every hit */
    svf_t nf[2];                  /* the wires' filter, per channel */
    dist_t dist[2];
    perc_line_t body, noise;
    perc_attack_t att;
    int32_t body_wait, noise_wait; /* samples before the body, before the noise */
    int32_t ns;                   /* samples since the noise started */
    int32_t burst_at[SNARE_BURSTS], tail_at; /* the clap's bursts and the start of the tail, in samples */
    float burst, burst_dec;       /* the current burst's level and its decay per sample */
    int16_t bursts_done, skip;
    float stretch, gain, tone;    /* this hit's envelope stretch, level and brightness (octaves) */
    float choke;
    uint8_t on, choking;
} snare_voice_t;

typedef struct {
    float sr, inv_sr;
    float p[SNARE_P_COUNT];
    mseg_shape_t body, noise;
    float body_len, noise_len;
    float vol_prev;
    uint32_t hits;
    int dirty;
    perc_kit_t kit;
    vpoly_t poly;
    snare_voice_t v[SNARE_VOICES];
} snare_t;

#endif /* ENGINE_SNARE_H */
