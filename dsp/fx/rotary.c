/* rotary.c — the rotating-speaker cabinet (see rotary.h). Per block: the rotors' speeds glide towards their targets,
 * their angles advance, and each microphone's two paths per rotor get a delay (distance over the speed of sound) and
 * a gain (the rotor's directivity); per sample these are ramped by steps, the lines read with linear interpolation,
 * the horn's sum through a low-pass that opens when it faces the microphone. */
#include "rotary.h"
#include "../core/fastmath.h"

#define XOVER_HZ 800.0f
#define XOVER_K 1.41421356f /* 1 / Q: Butterworth sections (two in a row: Linkwitz-Riley) */
#define SOUND_MPS 343.0f
#define BASE_S 0.0003f /* the shortest path: the rotor's mouth facing the microphone */
/* per rotor (drum, horn): radius of the mouth's circle (m), the wall reflection's extra path (s), the directivity
 * (gain 1 + a cos, at the angle from the microphone), the speeds slow and fast (Hz: the defaults, and the ratio of
 * the drum's to the horn's) and the time constants of the
 * inertia speeding up and slowing down (s) */
static const float RADIUS[2] = {0.15f, 0.15f};
static const float REFL_S[2] = {0.0016f, 0.0011f};
static const float DIRECT[2] = {0.5f, 0.6f};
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
    r->xc = svf_coef(fm_tan_pi(XOVER_HZ / sr), XOVER_K);
    dist_init(&r->drive, sr);
    r->mix = r->drive_amt = r->balance = 0.0f, r->accel = 1.0f, r->spread = 0.8f;
    for (int k = 0; k < 2; k++)
        r->rate[0][k] = SLOW_HZ[k], r->rate[1][k] = FAST_HZ[k];
    r->speed = ROTARY_SLOW;
    r->mix_prev = 0.0f;
    r->glide_k = fm_onepole((float)SYNTH_BLOCK / (0.005f * sr));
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
    for (int i = 0; i < ROTARY_DRY; i++)
        r->dry[0][i] = r->dry[1][i] = 0.0f;
    r->dry_live = 0;
    r->w = 0;
    for (int k = 0; k < 2; k++) {
        r->ph[k] = 0.0f;
        r->f[k] = r->speed == ROTARY_FAST ? r->rate[1][k] : r->speed == ROTARY_SLOW ? r->rate[0][k] : 0.0f;
        r->lp[k] = 0.0f;
    }
    r->primed = 0;
    dist_reset(&r->drive);
    r->drive_x = r->drive_amt > 0.0f ? 1.0f : 0.0f; /* from idle: at its place at once (the mix fades in) */
}

void rotary_set(rotary_t *r, float mix, int speed, float accel, float drive, float balance, float spread, float slow_hz,
                float fast_hz)
{
    for (int k = 0; k < 2; k++) { /* the drum at the cabinet's ratio to the horn */
        r->rate[0][k] = dsp_clampf(slow_hz, 0.05f, 12.0f) * (SLOW_HZ[k] / SLOW_HZ[1]);
        r->rate[1][k] = dsp_clampf(fast_hz, 0.05f, 12.0f) * (FAST_HZ[k] / FAST_HZ[1]);
    }
    r->mix = dsp_clampf(mix, 0.0f, 1.0f);
    r->speed = dsp_clampi(speed, ROTARY_STOP, ROTARY_FAST);
    r->accel = dsp_clampf(accel, 0.25f, 4.0f);
    r->drive_amt = dsp_clampf(drive, 0.0f, 1.0f);
    r->balance = dsp_clampf(balance, -1.0f, 1.0f);
    r->spread = dsp_clampf(spread, 0.0f, 1.0f);
    /* the amplifier: a tube stage, up to 30 dB into it, its top rolled off like a guitar amplifier's */
    dist_set(&r->drive, DIST_TUBE, 30.0f * r->drive_amt, 9000.0f, 1.0f);
}

/* one section of the crossover: low-pass and high-pass of x */
static inline void xover(float *ic, const svf_coef_t *c, float x, float *lo, float *hi)
{
    float v1, v2;
    svf_tick(ic, c, x, &v1, &v2);
    *lo = v2, *hi = x - XOVER_K * v1 - v2;
}

/* the same section as an all-pass (the sum of the crossover, LP4 + HP4): the dry signal gets the cabinet's phase, so
 * a partial mix does not cancel around the crossover */
static inline float allpass(float *ic, const svf_coef_t *c, float x)
{
    float v1, v2;
    svf_tick(ic, c, x, &v1, &v2);
    return x - 2.0f * XOVER_K * v1;
}

/* the line read d samples back from w, between two samples */
static inline float tap(const float *line, int w, float d)
{
    const float pos = (float)w - d;
    const int i = (int)(pos + (float)ROTARY_LINE); /* pos > -ROTARY_LINE: never negative */
    const float fr = pos + (float)ROTARY_LINE - (float)i;
    return dsp_lerp(line[i & (ROTARY_LINE - 1)], line[(i + 1) & (ROTARY_LINE - 1)], fr);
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
        const float want = r->speed == ROTARY_FAST ? r->rate[1][k] : r->speed == ROTARY_SLOW ? r->rate[0][k] : 0.0f;
        const float tau = (want > r->f[k] ? TAU_UP[k] : TAU_DOWN[k]) / r->accel;
        r->f[k] += (want - r->f[k]) * fm_onepole(dt / tau);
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
                k1[m] = fm_onepole(FM_TWO_PI * HORN_LP_LO *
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
    /* switched on or off, it fades in or out over about 5 ms from the signal itself (no jump: the shaper delays what
     * goes through it) */
    const float want = r->drive_amt > 0.0f ? 1.0f : 0.0f, dx0 = r->drive_x;
    float dx1 = dx0 + (want - dx0) * r->glide_k;
    if (dsp_absf(want - dx1) < 1e-4f)
        dx1 = want;
    r->drive_x = dx1;
    if (dx0 > 0.0f || dx1 > 0.0f) {
        if (dx0 <= 0.0f) /* starting from idle: no stale history */
            dist_reset(&r->drive);
        float y[SYNTH_BLOCK];
        dist_process(&r->drive, x, y, n);
        const float inv_n = 1.0f / (float)n;
        for (int i = 0; i < n; i++) {
            const float m = dx0 + (dx1 - dx0) * (float)(i + 1) * inv_n;
            x[i] = m >= 1.0f ? y[i] : x[i] + (y[i] - x[i]) * m;
        }
    }

    /* per sample: the ramps advance by a step (no multiply per sample); each rotor's line read at its two moving
     * positions per microphone (the Doppler), the horn's sum through its low-pass. Index: (rotor, microphone, path). */
    const float inv = 1.0f / (float)n;
    float dl[8], dls[8], gn[8], gs[8];
    for (int k = 0; k < 2; k++)
        for (int m = 0; m < 2; m++)
            for (int t = 0; t < 2; t++) {
                const int j = (k * 2 + m) * 2 + t;
                dl[j] = r->d_prev[k][m][t], dls[j] = (d1[k][m][t] - dl[j]) * inv;
                gn[j] = r->g_prev[k][m][t], gs[j] = (g1[k][m][t] - gn[j]) * inv;
            }
    /* the dry signal is delayed like the drum's mean path, so the bands and a partial mix stay in time */
    const int drum_d = dsp_clampi((int)((BASE_S + RADIUS[0] * (1.0f / SOUND_MPS)) * r->sr + 0.5f), 1, ROTARY_DRY - 1);
    float k0 = r->k_prev[0], k1v = r->k_prev[1];
    const float ks0 = (k1[0] - k0) * inv, ks1 = (k1[1] - k1v) * inv;
    /* the mix at constant power (the cabinet's sound and the dry one are little correlated: a linear blend would dip in
     * the middle), the gains at the block's ends ramped across it; mix 1 is exactly the cabinet, and the dry
     * signal's all-pass runs only while some of it is heard */
    float wet = fm_sin(0.25f * m0), dry = m0 >= 1.0f ? 0.0f : fm_cos(0.25f * m0);
    const float wet1 = fm_sin(0.25f * m1), dry1 = m1 >= 1.0f ? 0.0f : fm_cos(0.25f * m1);
    const float wets = (wet1 - wet) * inv, drys = (dry1 - dry) * inv;
    const int has_dry = dry > 0.0f || dry1 > 0.0f;
    if (!has_dry && r->dry_live) { /* nothing of it heard any more: emptied once, so it comes back from silence */
        r->ap[0][0] = r->ap[0][1] = r->ap[1][0] = r->ap[1][1] = 0.0f;
        for (int i = 0; i < ROTARY_DRY; i++)
            r->dry[0][i] = r->dry[1][i] = 0.0f;
        r->dry_live = 0;
    }
    r->dry_live |= has_dry;
    float *const lo_line = r->line[0], *const hi_line = r->line[1];
    float lp0 = r->lp[0], lp1 = r->lp[1];
    int w = r->w;
    for (int i = 0; i < n; i++) {
        float a, b, lo, hi, dummy;
        xover(r->xs[0], &r->xc, x[i], &a, &b);
        xover(r->xs[1], &r->xc, a, &lo, &dummy);
        xover(r->xs[2], &r->xc, b, &dummy, &hi);
        w = (w + 1) & (ROTARY_LINE - 1);
        lo_line[w] = lo, hi_line[w] = hi;
        for (int j = 0; j < 8; j++)
            dl[j] += dls[j], gn[j] += gs[j];
        k0 += ks0, k1v += ks1, wet += wets, dry += drys;
        const float drum0 = gn[0] * tap(lo_line, w, dl[0]) + gn[1] * tap(lo_line, w, dl[1]);
        const float drum1 = gn[2] * tap(lo_line, w, dl[2]) + gn[3] * tap(lo_line, w, dl[3]);
        lp0 += k0 * (gn[4] * tap(hi_line, w, dl[4]) + gn[5] * tap(hi_line, w, dl[5]) - lp0);
        lp1 += k1v * (gn[6] * tap(hi_line, w, dl[6]) + gn[7] * tap(hi_line, w, dl[7]) - lp1);
        const float o0 = (drum0 + lp0) * wet, o1 = (drum1 + lp1) * wet;
        if (has_dry) {
            const int wd = w & (ROTARY_DRY - 1), rd = (w - drum_d) & (ROTARY_DRY - 1);
            r->dry[0][wd] = allpass(r->ap[0], &r->xc, L[i]);
            r->dry[1][wd] = allpass(r->ap[1], &r->xc, R[i]);
            L[i] = o0 + dry * r->dry[0][rd];
            R[i] = o1 + dry * r->dry[1][rd];
        } else
            L[i] = o0, R[i] = o1;
    }
    r->w = w;
    r->lp[0] = lp0, r->lp[1] = lp1;
    for (int k = 0; k < 2; k++)
        for (int m = 0; m < 2; m++)
            for (int t = 0; t < 2; t++)
                r->d_prev[k][m][t] = d1[k][m][t], r->g_prev[k][m][t] = g1[k][m][t];
    r->k_prev[0] = k1[0], r->k_prev[1] = k1[1];
}
