/* busfx.c — the output filter, the crush and the limiter of the rack (see busfx.h). Moved here from
 * the end of each part (filter, crush) and from the master (limiter) so that the rack can place them
 * like any other effect; their sound is the same. */
#include "busfx.h"
#include "../core/fastmath.h"

/* ---------------- output filter ---------------- */

void busfx_filter_reset(busfx_filter_t *f)
{
    for (int c = 0; c < 2; c++)
        svf_reset(&f->f[c]);
    f->run_mode = 0;
    f->mix = 0.0f;
    f->fresh = 1;
}

void busfx_filter_init(busfx_filter_t *f, float sr)
{
    f->sr = sr;
    f->glide = fm_onepole((float)SYNTH_BLOCK / (0.005f * sr)); /* 5 ms */
    for (int c = 0; c < 2; c++)
        svf_init(&f->f[c], sr);
    f->mode = 0;
    f->cutoff = 20000.0f;
    f->q = 0.707f;
    f->oct = fm_log2(f->cutoff);
    busfx_filter_reset(f);
}

void busfx_filter_set(busfx_filter_t *f, int mode, float cutoff_hz, float q)
{
    f->mode = dsp_clampi(mode, 0, 3);
    f->cutoff = cutoff_hz;
    f->q = q;
}

/* fading over 8 blocks, the output filter's and the limiter's */
#define FADE_STEP 0.125f

static inline float fade_step(float m0, float target)
{
    return target > m0 ? dsp_minf(m0 + FADE_STEP, target) : dsp_maxf(m0 - FADE_STEP, target);
}

/* the processed signal y (times post) mixed into L and R by a fade ramping from m0 to m1 over the block */
static inline void fade_into(float *L, float *R, const float *yl, const float *yr, float post, float m0, float m1, int n)
{
    const float dm = (m1 - m0) / (float)n;
    for (int i = 0; i < n; i++) {
        const float m = m0 + dm * (float)(i + 1);
        L[i] += (yl[i] * post - L[i]) * m;
        R[i] += (yr[i] * post - R[i]) * m;
    }
}

static void filter_start(busfx_filter_t *f) /* from an empty filter, in its mode, the cutoff where it is set */
{
    static const svf_mode_t mode[4] = {SVF_LP, SVF_LP, SVF_HP, SVF_BP};
    for (int c = 0; c < 2; c++) {
        svf_reset(&f->f[c]);
        svf_set_mode(&f->f[c], mode[f->mode]);
    }
    f->run_mode = f->mode;
    f->oct = fm_log2(f->cutoff);
}

/* switched on, off or to another mode, it fades out (to the dry signal), changes, then fades in: no click */
DSP_FAST_CODE void busfx_filter_process(busfx_filter_t *f, float *L, float *R, int n)
{
    if (f->fresh) { /* the first block since init: as it is set, at once */
        f->fresh = 0;
        if (f->mode > 0)
            filter_start(f), f->mix = 1.0f;
    }
    if (f->run_mode != f->mode && f->mix <= 0.0f) { /* faded out: change */
        if (f->mode > 0)
            filter_start(f);
        else
            f->run_mode = 0;
    }
    const float m0 = f->mix, m1 = fade_step(m0, f->run_mode == f->mode && f->mode > 0 ? 1.0f : 0.0f);
    f->mix = m1;
    if (m0 <= 0.0f && m1 <= 0.0f)
        return; /* off: untouched */
    f->oct += (fm_log2(f->cutoff) - f->oct) * f->glide;
    const float fc = dsp_minf(fm_exp2(f->oct), 0.45f * f->sr);
    for (int c = 0; c < 2; c++)
        svf_set(&f->f[c], fc, f->q);
    if (m0 >= 1.0f && m1 >= 1.0f) { /* on: in place */
        svf_process(&f->f[0], L, L, n);
        svf_process(&f->f[1], R, R, n);
        return;
    }
    float yl[SYNTH_BLOCK], yr[SYNTH_BLOCK];
    svf_process(&f->f[0], L, yl, n);
    svf_process(&f->f[1], R, yr, n);
    fade_into(L, R, yl, yr, 1.0f, m0, m1, n);
}

/* ---------------- crush ---------------- */

void busfx_crush_reset(busfx_crush_t *c)
{
    c->hold[0] = c->hold[1] = 0.0f;
    c->acc = 1.0f;
}

void busfx_crush_init(busfx_crush_t *c, float sr)
{
    c->sr = sr;
    c->bits = 24;
    c->rate = 48000.0f;
    busfx_crush_reset(c);
}

void busfx_crush_set(busfx_crush_t *c, int bits, float rate_hz)
{
    c->bits = bits;
    c->rate = rate_hz;
}

DSP_FAST_CODE void busfx_crush_process(busfx_crush_t *c, float *L, float *R, int n)
{
    const int rate_on = c->rate < 47900.0f; /* the top of its range is off, whatever the sample rate */
    if (c->bits >= 24 && !rate_on)
        return;
    const float step = rate_on ? dsp_minf(c->rate / c->sr, 1.0f) : 1.0f;
    /* the steps span the instruments' nominal level (-12 dBFS), not full scale: a few bits stay audible */
    const float q = (float)(1 << (dsp_clampi(c->bits, 2, 24) - 1)) * 4.0f, iq = 1.0f / q;
    for (int i = 0; i < n; i++) {
        c->acc += step;
        if (c->acc >= 1.0f) {
            c->acc -= 1.0f;
            c->hold[0] = L[i], c->hold[1] = R[i];
            if (c->bits < 24)
                for (int k = 0; k < 2; k++) { /* round to the nearest step */
                    const float v = c->hold[k] * q;
                    c->hold[k] = (float)(int)(v + (v >= 0.0f ? 0.5f : -0.5f)) * iq;
                }
        }
        L[i] = c->hold[0], R[i] = c->hold[1];
    }
}

/* ---------------- limiter: faded in and out over 8 blocks (fade_step, fade_into) ---------------- */

void busfx_lim_reset(busfx_lim_t *l)
{
    limiter_reset(&l->lim);
    l->mix_prev = 0.0f;
}

void busfx_lim_init(busfx_lim_t *l, float sr)
{
    limiter_init(&l->lim, sr);
    l->on = 0;
    l->gain = 0.0f;
    l->ceiling = -1.0f;
    l->release = 0.15f;
    l->mix = 0.0f;
    busfx_lim_reset(l);
}

void busfx_lim_set(busfx_lim_t *l, int on, float gain_db, float ceiling_db, float release_s)
{
    l->on = on;
    l->gain = gain_db;
    l->ceiling = ceiling_db;
    l->release = release_s;
    l->mix = on ? 1.0f : 0.0f;
    limiter_set(&l->lim, gain_db, ceiling_db, release_s);
}

/* the limiter starts empty, and runs only while on or fading */
DSP_FAST_CODE void busfx_lim_process(busfx_lim_t *l, float *L, float *R, int n)
{
    const float m0 = l->mix_prev, m1 = fade_step(m0, l->mix);
    l->mix_prev = m1;
    if (m0 <= 0.0f && m1 <= 0.0f)
        return;
    if (m0 <= 0.0f)
        limiter_reset(&l->lim);
    if (m0 >= 1.0f && m1 >= 1.0f) {
        limiter_process(&l->lim, L, R, n);
        return;
    }
    float yl[SYNTH_BLOCK], yr[SYNTH_BLOCK];
    for (int i = 0; i < n; i++)
        yl[i] = L[i], yr[i] = R[i];
    limiter_process(&l->lim, yl, yr, n);
    fade_into(L, R, yl, yr, 1.0f, m0, m1, n);
}
