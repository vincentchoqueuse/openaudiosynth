/* rotary.c — the rotating-speaker cabinet (see rotary.h). Per block: the rotors' speeds glide towards their targets,
 * their angles advance, and each microphone's two paths per rotor get a delay (distance over the speed of sound) and
 * a gain (the rotor's directivity); per sample these are ramped, the lines read with linear interpolation, and the
 * horn's sum goes through a low-pass that opens when the horn faces the microphone. */
#include "rotary.h"
#include "../core/fastmath.h"

#define XOVER_HZ 800.0f
#define SOUND_MPS 343.0f
#define BASE_S 0.0003f /* the shortest path: the rotor's mouth facing the microphone */
/* per rotor (drum, horn): radius of the mouth's circle (m), the wall reflection's extra path (s), the directivity
 * (gain 1 + a cos, at the angle from the microphone), the speeds slow and fast (Hz) and the time constants of the
 * inertia speeding up and slowing down (s) */
static const float RADIUS[2] = {0.10f, 0.15f};
static const float REFL_S[2] = {0.0016f, 0.0011f};
static const float DIRECT[2] = {0.2f, 0.55f};
#define REFL_G 0.2f /* the reflection's level against the direct sound */
static const float SLOW_HZ[2] = {0.67f, 0.80f};
static const float FAST_HZ[2] = {5.70f, 6.70f};
static const float TAU_UP[2] = {1.5f, 0.3f};
static const float TAU_DOWN[2] = {1.8f, 0.6f};
/* the horn's brightness: its low-pass from 2.5 kHz (facing away) to 14 kHz (facing the microphone) */
#define HORN_LP_LO 2500.0f
#define HORN_LP_OCT 2.485f

void rotary_init(rotary_t *r, float sr)
{
    r->sr = sr;
    r->inv_sr = 1.0f / sr;
    r->xg = fm_tan_pi(XOVER_HZ / sr);
    const float k = 1.41421356f; /* 1 / Q, Butterworth */
    r->xa1 = 1.0f / (1.0f + r->xg * (r->xg + k));
    dist_init(&r->drive, sr);
    r->mix = r->drive_amt = r->balance = 0.0f, r->accel = 1.0f, r->spread = 0.8f;
    r->speed = ROTARY_SLOW;
    r->mix_prev = r->drive_prev = 0.0f;
    rotary_reset(r);
}

void rotary_reset(rotary_t *r)
{
    for (int c = 0; c < 2; c++)
        for (int i = 0; i < ROTARY_LINE; i++)
            r->line[c][i] = 0.0f;
    for (int s = 0; s < 3; s++)
        r->xs[s][0] = r->xs[s][1] = 0.0f;
    r->ap[0][0] = r->ap[0][1] = r->ap[1][0] = r->ap[1][1] = 0.0f;
    r->w = 0;
    for (int k = 0; k < 2; k++) {
        r->ph[k] = 0.0f;
        r->f[k] = r->speed == ROTARY_FAST ? FAST_HZ[k] : r->speed == ROTARY_SLOW ? SLOW_HZ[k] : 0.0f;
        r->lp[k] = 0.0f;
    }
    r->primed = 0;
    dist_reset(&r->drive);
}

void rotary_set(rotary_t *r, float mix, int speed, float accel, float drive, float balance, float spread)
{
    r->mix = dsp_clampf(mix, 0.0f, 1.0f);
    r->speed = dsp_clampi(speed, ROTARY_STOP, ROTARY_FAST);
    r->accel = dsp_clampf(accel, 0.25f, 4.0f);
    r->drive_amt = dsp_clampf(drive, 0.0f, 1.0f);
    r->balance = dsp_clampf(balance, -1.0f, 1.0f);
    r->spread = dsp_clampf(spread, 0.0f, 1.0f);
    /* the amplifier: a tube stage, up to 30 dB into it, its top rolled off like a guitar amplifier's */
    dist_set(&r->drive, DIST_TUBE, 30.0f * r->drive_amt, 9000.0f, 1.0f);
}

/* one section of the crossover (TPT state variable, Q 0.707): low-pass and high-pass of x */
static inline void xover(float *s, float g, float a1, float x, float *lo, float *hi)
{
    const float h = (x - (g + 1.41421356f) * s[0] - s[1]) * a1;
    const float b = g * h + s[0];
    s[0] = g * h + b;
    const float l = g * b + s[1];
    s[1] = g * b + l;
    *lo = l, *hi = h;
}

/* the same section as an all-pass (low + high - band / Q: the sum of the crossover, LP4 + HP4): the dry signal gets
 * the cabinet's phase, so a partial mix does not cancel around the crossover */
static inline float allpass(float *s, float g, float a1, float x)
{
    const float h = (x - (g + 1.41421356f) * s[0] - s[1]) * a1;
    const float b = g * h + s[0];
    s[0] = g * h + b;
    const float l = g * b + s[1];
    s[1] = g * b + l;
    return l + h - 1.41421356f * b;
}

static inline float tap(const float *line, int w, float d)
{
    const float pos = (float)w - d;
    const int i = (int)(pos + (float)ROTARY_LINE); /* pos > -ROTARY_LINE: never negative */
    const float fr = pos + (float)ROTARY_LINE - (float)i;
    const float a = line[i & (ROTARY_LINE - 1)], b = line[(i + 1) & (ROTARY_LINE - 1)];
    return a + fr * (b - a);
}

DSP_FAST_CODE void rotary_process(rotary_t *r, float *L, float *R, int n)
{
    const float m0 = r->mix_prev, m1 = r->mix;
    r->mix_prev = m1;
    if (m0 <= 0.0f && m1 <= 0.0f)
        return; /* off (its default): untouched */
    if (m0 <= 0.0f) /* starting from idle: no stale sound, the rotors already at speed */
        rotary_reset(r);

    /* the rotors: speed towards the target (the inertia), then the angle */
    const float dt = (float)n * r->inv_sr;
    for (int k = 0; k < 2; k++) {
        const float want = r->speed == ROTARY_FAST ? FAST_HZ[k] : r->speed == ROTARY_SLOW ? SLOW_HZ[k] : 0.0f;
        const float tau = (want > r->f[k] ? TAU_UP[k] : TAU_DOWN[k]) / r->accel;
        r->f[k] += (want - r->f[k]) * (1.0f - fm_exp2(-FM_LOG2E * dt / tau));
        r->ph[k] = fm_frac(r->ph[k] + r->f[k] * dt);
    }
    /* each path's delay and gain at the end of this block; the horn's brightness per microphone */
    float d1[2][2][2], g1[2][2][2], k1[2];
    const float hg = r->balance < 0.0f ? 1.0f + r->balance : 1.0f, dg = r->balance > 0.0f ? 1.0f - r->balance : 1.0f;
    const float norm = 1.0f / (1.0f + REFL_G);
    for (int m = 0; m < 2; m++) {
        const float mic = (m == 0 ? -0.25f : 0.25f) * r->spread; /* cycles: up to a quarter turn each side */
        for (int k = 0; k < 2; k++) {
            const float c = fm_cos(r->ph[k] - mic), a = DIRECT[k], rs = RADIUS[k] * (1.0f / SOUND_MPS);
            const float lvl = (k == 0 ? dg : hg) * norm;
            d1[k][m][0] = dsp_minf((BASE_S + rs * (1.0f - c)) * r->sr, ROTARY_LINE - 2.0f);
            d1[k][m][1] = dsp_minf((BASE_S + REFL_S[k] + rs * (1.0f + c)) * r->sr, ROTARY_LINE - 2.0f);
            g1[k][m][0] = (1.0f + a * c) * lvl;
            g1[k][m][1] = REFL_G * (1.0f - a * c) * lvl;
            if (k == 1)
                k1[m] = 1.0f - fm_exp2(-FM_LOG2E * 6.2831853f * HORN_LP_LO *
                                       fm_exp2(HORN_LP_OCT * (0.5f + 0.5f * c)) * r->inv_sr);
        }
    }
    if (!r->primed) {
        for (int k = 0; k < 2; k++)
            for (int m = 0; m < 2; m++)
                for (int t = 0; t < 2; t++)
                    r->d_prev[k][m][t] = d1[k][m][t], r->g_prev[k][m][t] = g1[k][m][t];
        r->k_prev[0] = k1[0], r->k_prev[1] = k1[1];
        r->primed = 1;
    }

    /* the amplifier, on the mono sum */
    float x[SYNTH_BLOCK];
    for (int i = 0; i < n; i++)
        x[i] = 0.5f * (L[i] + R[i]);
    const float dr0 = r->drive_prev, dr1 = r->drive_amt;
    r->drive_prev = dr1;
    if (dr0 > 0.0f || dr1 > 0.0f)
        dist_process(&r->drive, x, x, n);

    const float inv = 1.0f / (float)n;
    float ds[2][2][2], gs[2][2][2];
    for (int k = 0; k < 2; k++)
        for (int m = 0; m < 2; m++)
            for (int t = 0; t < 2; t++) {
                ds[k][m][t] = (d1[k][m][t] - r->d_prev[k][m][t]) * inv;
                gs[k][m][t] = (g1[k][m][t] - r->g_prev[k][m][t]) * inv;
            }
    const float ks0 = (k1[0] - r->k_prev[0]) * inv, ks1 = (k1[1] - r->k_prev[1]) * inv;
    /* the mix at constant power (the cabinet's sound and the dry one are little correlated: a linear blend would dip in
     * the middle), the gains at the block's ends ramped across it; mix 1 is exactly the cabinet */
    const float wet0 = fm_sin(0.25f * m0), wet1 = fm_sin(0.25f * m1);
    const float dry0 = m0 >= 1.0f ? 0.0f : fm_cos(0.25f * m0), dry1 = m1 >= 1.0f ? 0.0f : fm_cos(0.25f * m1);
    const float wets = (wet1 - wet0) * inv, drys = (dry1 - dry0) * inv;
    float *const lo_line = r->line[0], *const hi_line = r->line[1];
    float lp0 = r->lp[0], lp1 = r->lp[1];
    int w = r->w;
    for (int i = 0; i < n; i++) {
        const float t = (float)(i + 1);
        float a, b, lo, hi;
        xover(r->xs[0], r->xg, r->xa1, x[i], &a, &b);
        float dummy;
        xover(r->xs[1], r->xg, r->xa1, a, &lo, &dummy);
        xover(r->xs[2], r->xg, r->xa1, b, &dummy, &hi);
        w = (w + 1) & (ROTARY_LINE - 1);
        lo_line[w] = lo, hi_line[w] = hi;
        float out[2];
        for (int m = 0; m < 2; m++) {
            float drum = 0.0f, horn = 0.0f;
            for (int tp = 0; tp < 2; tp++) {
                drum += (r->g_prev[0][m][tp] + gs[0][m][tp] * t) * tap(lo_line, w, r->d_prev[0][m][tp] + ds[0][m][tp] * t);
                horn += (r->g_prev[1][m][tp] + gs[1][m][tp] * t) * tap(hi_line, w, r->d_prev[1][m][tp] + ds[1][m][tp] * t);
            }
            if (m == 0)
                lp0 += (r->k_prev[0] + ks0 * t) * (horn - lp0), horn = lp0;
            else
                lp1 += (r->k_prev[1] + ks1 * t) * (horn - lp1), horn = lp1;
            out[m] = drum + horn;
        }
        const float wet = wet0 + wets * t, dry = dry0 + drys * t;
        const float dl = allpass(r->ap[0], r->xg, r->xa1, L[i]), drr = allpass(r->ap[1], r->xg, r->xa1, R[i]);
        L[i] = out[0] * wet + dl * dry;
        R[i] = out[1] * wet + drr * dry;
    }
    r->w = w;
    r->lp[0] = lp0, r->lp[1] = lp1;
    for (int k = 0; k < 2; k++)
        for (int m = 0; m < 2; m++)
            for (int t = 0; t < 2; t++)
                r->d_prev[k][m][t] = d1[k][m][t], r->g_prev[k][m][t] = g1[k][m][t];
    r->k_prev[0] = k1[0], r->k_prev[1] = k1[1];
}
