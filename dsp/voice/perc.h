/* perc.h — what the one-shot percussion engines share (kick, hat, snare): drawn envelopes as parameters (up to 8
 * points with curves, the segments of dsp/env/mseg), an attack read from a sample of the part's kit (osc/splay with
 * a high- and a low-pass), a fixed draw per hit for an asked-for variation, stereo noise decorrelated between the
 * channels, and the reading of an envelope every PERC_STEP samples joined by lines.
 * References: envelope segments as dsp/env/mseg.h; band-limited sample playback as dsp/osc/splay.h. */
#ifndef VOICE_PERC_H
#define VOICE_PERC_H

#include "../core/fastmath.h"
#include "../core/kit.h"
#include "../env/mseg.h"
#include "../filter/svf_tpt.h"
#include "../mod/params.h"
#include "../osc/splay.h"

#define PERC_ENV_POINTS 8
#define PERC_STEP 8          /* samples between two readings of an envelope */
#define PERC_CHOKE_S 0.003f  /* fade of the previous hit when a new one starts */
#define PERC_OFF_DB (-59.5f) /* a layer's level at or below this: the layer is off */

/* the settings of an envelope: its number of points, then time, level and curve of each (PERC_ENV(base, i, f)) */
enum { PERC_PT_TIME = 0, PERC_PT_LEVEL, PERC_PT_CURVE, PERC_PT_COUNT };
#define PERC_ENV_PARAMS (1 + PERC_ENV_POINTS * PERC_PT_COUNT)
#define PERC_ENV(base, i, f) ((base) + 1 + (i) * PERC_PT_COUNT + (f))

/* the descriptors of point I (1-based) of an envelope whose first parameter is BASE, named P ("amp_env") with the
 * role R ("hat.amp_env") */
#define PERC_PT(BASE, P, R, I, t, l, c)                                                                              \
    PARAM(PERC_ENV(BASE, I - 1, PERC_PT_TIME), P "_t" #I, R ".point" #I ".time", 0.0f, 4.0f, t, PARAM_LIN, "s", 0,   \
          NULL, "time to reach point " #I " from the previous one (before the length setting)"),                     \
    PARAM(PERC_ENV(BASE, I - 1, PERC_PT_LEVEL), P "_l" #I, R ".point" #I ".level", 0.0f, 1.0f, l, PARAM_LIN, "", 0,  \
          NULL, "level of point " #I),                                                                               \
    PARAM(PERC_ENV(BASE, I - 1, PERC_PT_CURVE), P "_c" #I, R ".point" #I ".curve", -1.0f, 1.0f, c, PARAM_LIN, "", 0, \
          NULL, "curve of the segment ending at point " #I " (0 straight, + fast start, - slow start)")
#define PERC_ENV_REST(BASE, P, R, from)                                                                              \
    PERC_PT_REST_##from(BASE, P, R)
#define PERC_PT_REST_4(BASE, P, R)                                                                                   \
    PERC_PT(BASE, P, R, 4, 0.1f, 0.0f, 0.0f), PERC_PT_REST_5(BASE, P, R)
#define PERC_PT_REST_5(BASE, P, R)                                                                                   \
    PERC_PT(BASE, P, R, 5, 0.1f, 0.0f, 0.0f), PERC_PT(BASE, P, R, 6, 0.1f, 0.0f, 0.0f),                               \
    PERC_PT(BASE, P, R, 7, 0.1f, 0.0f, 0.0f), PERC_PT(BASE, P, R, 8, 0.1f, 0.0f, 0.0f)
/* the points parameter of an envelope */
#define PERC_ENV_COUNT(BASE, P, R, n, what)                                                                          \
    PARAM(BASE, P "_points", R ".points", 2.0f, (float)PERC_ENV_POINTS, n, PARAM_INT, "", 0, NULL, what)

/* An envelope's shape from its parameters (p: its points parameter, then the points); its last point is silence
 * when ends (a hit's level envelope), and *len its length in seconds. */
void perc_shape(mseg_shape_t *s, const float *p, int ends, float *len);

/* An envelope read at its exact time every PERC_STEP samples from the hit, joined by lines. */
typedef struct {
    float t, v, dv; /* seconds since the hit at the last reading, the level, its step per sample */
    int16_t left;   /* samples up to the next reading */
} perc_line_t;
/* From the hit: at the shape's start level. */
void perc_line_start(perc_line_t *l, const mseg_shape_t *s);
/* n samples of the envelope (times gain) into out, the shape's time scaled by stretch. */
void perc_line_run(perc_line_t *l, const mseg_shape_t *s, float stretch, float gain, float inv_sr, float *out, int n);

/* The attack read from a sample of the part's kit, with a high- and a low-pass. */
typedef struct {
    splay_t play;
    svf_t hp, lp;
} perc_attack_t;
/* Settings of an attack: which sample (1.., 0 none), level dB, start (fraction), length s, pitch st, hp, lp Hz. */
typedef struct {
    float sample, level, start, length, pitch, hp, lp;
} perc_attack_set_t;
/* the seven settings of an attack, read from the parameters that start at p (in the order of perc_attack_set_t) */
static inline perc_attack_set_t perc_attack_settings(const float *p)
{
    const perc_attack_set_t s = {p[0], p[1], p[2], p[3], p[4], p[5], p[6]};
    return s;
}
/* the descriptors of an attack's seven parameters, from BASE (named attack_*, roles R ".attack.*") */
#define PERC_ATTACK_PARAMS(BASE, R)                                                                                  \
    PARAM((BASE), "attack_sample", R ".attack.sample", 0.0f, (float)KIT_MAX, 0.0f, PARAM_INT, "", 0, NULL,           \
          "which sample of the part's kit is the attack, 1..: 0 none"),                                              \
    PARAM((BASE) + 1, "attack_level", R ".attack.level", -60.0f, 12.0f, 0.0f, PARAM_DB, "dB", 1, NULL,               \
          "level of the attack sample against the body"),                                                            \
    PARAM((BASE) + 2, "attack_start", R ".attack.start", 0.0f, 1.0f, 0.0f, PARAM_LIN, "", 0, NULL,                   \
          "where in the sample the attack starts (a fraction of it)"),                                               \
    PARAM((BASE) + 3, "attack_length", R ".attack.length", 0.002f, 2.0f, 0.1f, PARAM_EXP, "s", 0, NULL,              \
          "how much of the sample is read (it fades out over its last frames)"),                                     \
    PARAM((BASE) + 4, "attack_pitch", R ".attack.pitch", -24.0f, 24.0f, 0.0f, PARAM_LIN, "st", 0, NULL,              \
          "transposition of the attack (faster and shorter up)"),                                                    \
    PARAM((BASE) + 5, "attack_hp", R ".attack.hp", 20.0f, 16000.0f, 20.0f, PARAM_EXP, "Hz", 1, NULL,                 \
          "high-pass on the attack: keep its low end out of the body (20 Hz off)"),                                  \
    PARAM((BASE) + 6, "attack_lp", R ".attack.lp", 200.0f, 20000.0f, 20000.0f, PARAM_EXP, "Hz", 1, NULL,             \
          "low-pass on the attack (20 kHz off)")
void perc_attack_init(perc_attack_t *a, float sample_rate);
/* At the hit: starts reading the chosen sample of kit (kit_n samples, NULL for none). */
void perc_attack_start(perc_attack_t *a, const uint8_t *kit, int kit_n, const perc_attack_set_t *s);
/* Adds n samples of the attack into x from `from` (the hit's sample in the block). */
void perc_attack_add(perc_attack_t *a, const perc_attack_set_t *s, float sample_rate, float *x, int from, int n);
static inline void perc_attack_stop(perc_attack_t *a) { splay_init(&a->play); }
static inline int perc_attack_active(const perc_attack_t *a) { return a->play.active; }

/* The part's kit, kept by an engine that reads attacks from it. */
typedef struct {
    const uint8_t *kit;
    int n;
} perc_kit_t;
static inline void perc_kit_set(perc_kit_t *k, const uint8_t *kit, size_t bytes)
{
    const int n = kit ? kit_count(kit, bytes) : -1;
    k->kit = n > 0 ? kit : NULL;
    k->n = n > 0 ? n : 0;
}

/* A draw in [-1, 1) for the hit number `hit` and what is drawn: the same sequence every time the engine starts
 * again, so a loop that varies varies the same way at every playback. */
static inline float perc_draw(uint32_t hit, uint32_t what) { return dsp_deviate(0x5EC0u + hit, what); }

/* Stereo noise: two white noises mixed so that the channels are the same at width 0 and uncorrelated at width 1
 * (side as loud as mid), with the same power at every width and the same level per Hz at every rate (rate_gain:
 * fm_rate_gain of the sample rate). */
static inline void perc_noise_stereo(uint32_t *a, uint32_t *b, float width, float rate_gain, float *l, float *r,
                                     int from, int n)
{
    const float w = dsp_clampf(width, 0.0f, 1.0f) * 0.125f; /* 0 .. an eighth of a turn */
    const float c = rate_gain * fm_cos(w), s = rate_gain * fm_sin(w);
    for (int i = 0; i < from; i++)
        l[i] = r[i] = 0.0f;
    for (int i = from; i < n; i++) {
        const float m = dsp_rand_bipolar(a), d = dsp_rand_bipolar(b);
        l[i] = c * m + s * d;
        r[i] = c * m - s * d;
    }
}

#endif /* VOICE_PERC_H */
