/* kick.h — kick drum designer: one hit = a sine body whose pitch and level each follow a drawn envelope (up to 8
 * points with curves, read at their exact time every eight samples from the hit), a click (a band of noise or a filtered
 * impulse, the same on every hit), a noise layer that lasts through the body (filtered, with its own drawn envelope or
 * following the body's, the same noise on every hit), an attack read from a sample of the part's kit, a delay of the
 * body behind those attacks, a second sine in the tail (its own pitch and drawn level, beating against the first or
 * holding the tail on another note), a drive on the body, and a length that stretches the envelopes. The body sits on
 * a fixed frequency or follows the key (a kick tuned to the song). A hit starts on its sample inside the block and
 * always from the same phase: every hit is the same waveform; a new hit fades the previous one out in 3 ms.
 * References: the swept-sine bass drum of analog drum machines (a damped oscillator whose pitch falls after the
 * trigger); envelope segments as dsp/env/mseg.h. */
#ifndef ENGINE_KICK_H
#define ENGINE_KICK_H

#include "../core/kit.h"
#include "../env/mseg.h"
#include "../filter/svf_tpt.h"
#include "../fx/dist.h"
#include "../osc/splay.h"
#include "engine.h"

#define KICK_VOICES 2
#define KICK_ENV_POINTS 8

/* the settings of an envelope: its number of points, then time, level and curve of each (KICK_ENV(base, i, f)) */
enum { KICK_PT_TIME = 0, KICK_PT_LEVEL, KICK_PT_CURVE, KICK_PT_COUNT };
#define KICK_ENV_PARAMS (1 + KICK_ENV_POINTS * KICK_PT_COUNT)
#define KICK_ENV(base, i, f) ((base) + 1 + (i) * KICK_PT_COUNT + (f))

enum {
    KICK_P_VOLUME = 0, KICK_P_VELOCITY,
    KICK_P_PITCH_MODE, KICK_P_FREQ, KICK_P_TUNE, KICK_P_PITCH_RANGE, KICK_P_PHASE, KICK_P_LENGTH,
    KICK_P_CLICK_TYPE, KICK_P_CLICK_LEVEL, KICK_P_CLICK_TONE, KICK_P_CLICK_DECAY,
    KICK_P_DRIVE_MODE, KICK_P_DRIVE, KICK_P_DRIVE_TONE, KICK_P_DRIVE_MIX,
    KICK_P_PITCH_ENV,
    KICK_P_AMP_ENV = KICK_P_PITCH_ENV + KICK_ENV_PARAMS,
    /* added after the first version: appended, so the earlier ids stay */
    KICK_P_NOISE_LEVEL = KICK_P_AMP_ENV + KICK_ENV_PARAMS, KICK_P_NOISE_FILTER, KICK_P_NOISE_CUTOFF, KICK_P_NOISE_Q,
    KICK_P_NOISE_FOLLOW, KICK_P_NOISE_FENV, KICK_P_NOISE_FENV_DECAY,
    KICK_P_NOISE_ENV,
    KICK_P_BODY_DELAY = KICK_P_NOISE_ENV + KICK_ENV_PARAMS,
    KICK_P_ATTACK_SAMPLE, KICK_P_ATTACK_LEVEL, KICK_P_ATTACK_START, KICK_P_ATTACK_LENGTH, KICK_P_ATTACK_PITCH,
    KICK_P_ATTACK_HP, KICK_P_ATTACK_LP,
    KICK_P_BODY2_LEVEL, KICK_P_BODY2_TUNE, KICK_P_BODY2_FINE, KICK_P_BODY2_SWEEP,
    KICK_P_BODY2_ENV,
    KICK_P_COUNT = KICK_P_BODY2_ENV + KICK_ENV_PARAMS
};
#define KICK_NOISE_OFF_DB (-59.5f) /* a noise level at or below this: the layer is off (and costs nothing) */
enum { KICK_PITCH_FIXED = 0, KICK_PITCH_KEY };
enum { KICK_CLICK_OFF = 0, KICK_CLICK_NOISE, KICK_CLICK_IMPULSE };

extern const param_desc_t kick_params[KICK_P_COUNT];
extern const engine_ops_t kick_engine;

typedef struct {
    float phase;        /* of the body, in cycles */
    float t;            /* seconds since the hit */
    float base_hz;      /* the body's frequency once the pitch envelope is at 0 */
    float w, dw;        /* the body's cycles per sample, and their step per sample up to the next reading */
    float a, da;        /* its level, likewise */
    float vel_gain;
    float click_env, choke;
    uint32_t rng;       /* the click's noise, started again on every hit */
    svf_t click_f;
    dist_t dist;
    /* the noise layer: its own time and envelope readings (from the hit, not delayed with the body) */
    float nt, n, dn;    /* seconds since the hit, its envelope level and step per sample */
    float fenv;         /* the filter's opening still left, in octaves */
    uint32_t nrng;      /* its noise, started again on every hit */
    svf_t noise_f;
    /* the sampled attack */
    splay_t att;
    svf_t att_hp, att_lp;
    int32_t wait;       /* samples before the body starts (body_delay) */
    float ph2, w2, dw2, a2, da2; /* the second body: phase, cycles per sample, level, and their steps */
    int16_t nleft;      /* samples up to the next reading of the noise envelope */
    int16_t skip;       /* samples of the first block before the hit */
    int16_t left;       /* samples up to the next reading of the envelopes (counted from the hit, not the block) */
    uint8_t on, choking, impulse;
} kick_voice_t;

typedef struct {
    float sr, inv_sr;
    float p[KICK_P_COUNT];
    mseg_shape_t pitch, amp, noise, body2;
    float amp_len;      /* seconds, before the length setting */
    float noise_len;    /* the noise envelope's, likewise */
    float body2_len;    /* the second body's level envelope's, likewise */
    const uint8_t *kit; /* the part's kit (attack samples), or NULL */
    int kit_n;
    float vol_prev, bend_semi;
    int dirty;          /* the shapes are to be rebuilt from the settings */
    vpoly_t poly;
    kick_voice_t v[KICK_VOICES];
} kick_t;

#endif /* ENGINE_KICK_H */
