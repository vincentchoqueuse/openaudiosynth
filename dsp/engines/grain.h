/* grain.h — granular engine: a held note is a cloud of grains, short windowed readings of one sample of the part's
 * kit (core/kit.h). Each grain has its own place in the sample (position, spray, a scan that travels through it at
 * its own speed, whatever the pitch), its own pitch (key, transposition, random spread, octaves up), direction and
 * place in the stereo field; size, density, timing jitter and window shape make the cloud smooth or pointillistic.
 * Grains start on their sample inside the block and are read by the sampler's band-limited player (osc/splay.h).
 * References: C. Roads, "Microsound" (asynchronous granular synthesis of sampled sound); B. Truax, real-time
 * granular synthesis (grain size, density and time stretching as independent controls). */
#ifndef ENGINE_GRAIN_H
#define ENGINE_GRAIN_H

#include "../core/kit.h"
#include "../env/adsr.h"
#include "../osc/splay.h"
#include "engine.h"

#define GRAIN_VOICES 6
#define GRAIN_MAX 24 /* grains sounding at once, all notes together: bounds the work per block */

enum {
    GRAIN_P_VOLUME = 0,
    GRAIN_P_VELOCITY,
    GRAIN_P_SAMPLE,      /* which sample of the kit, 1.. */
    GRAIN_P_POSITION,    /* 0..1 of the sample */
    GRAIN_P_SPRAY,       /* random spread of each grain's place, 0..1 of the sample */
    GRAIN_P_SCAN,        /* speed of travel through the sample, 1 = as recorded, 0 = frozen */
    GRAIN_P_SIZE,        /* s */
    GRAIN_P_DENSITY,     /* grains per second and per note */
    GRAIN_P_JITTER,      /* 0 regular .. 1 random timing */
    GRAIN_P_SHAPE,       /* window: 0 percussive, 0.5 bell, 1 reversed */
    GRAIN_P_PITCH,       /* semitones */
    GRAIN_P_PITCH_SPRAY, /* semitones, random per grain */
    GRAIN_P_OCTAVES,     /* chance of a grain one octave up */
    GRAIN_P_REVERSE,     /* chance of a grain read backwards */
    GRAIN_P_SPREAD,      /* stereo, 0..1 */
    GRAIN_P_KEYTRACK,    /* on: the key transposes (C3 = as recorded) */
    GRAIN_P_ATTACK,
    GRAIN_P_DECAY,
    GRAIN_P_SUSTAIN,
    GRAIN_P_RELEASE,
    GRAIN_P_COUNT
};

extern const param_desc_t grain_params[GRAIN_P_COUNT];
extern const engine_ops_t grain_engine;

typedef struct {
    splay_t play;
    float ph, dph;    /* place in the window 0..1, and its step per sample */
    float up, down;   /* 0.5 / rise and 0.5 / fall of the window (fractions of its length) */
    float skew;       /* where the window peaks, 0..1 */
    float rate;       /* reading speed */
    float gl, gr;     /* gains to the left and the right */
    int8_t voice;     /* the note it belongs to, -1 free */
    int8_t skip;      /* samples of its first block before it starts */
} grain_g_t;

typedef struct {
    adsr_t env;
    float travel;     /* frames travelled through the sample since the note */
    float next;       /* samples to the next grain */
    float vel_gain;
    float gain_prev;
    uint32_t rng;
    uint8_t on;
} grain_voice_t;

typedef struct {
    float sr, rate_scale; /* KIT_RATE / sr */
    float p[GRAIN_P_COUNT];
    float bend_semi;
    int count;            /* samples in the kit */
    const uint8_t *kit;
    const int16_t *data;  /* the sample read, NULL none */
    int32_t frames;
    vpoly_t poly;
    grain_voice_t v[GRAIN_VOICES];
    grain_g_t g[GRAIN_MAX];
} grain_t;

#endif /* ENGINE_GRAIN_H */
