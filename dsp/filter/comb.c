/* comb.c — feedback comb filter (see comb.h). */
#include "comb.h"

void comb_init(comb_t *c, float sample_rate)
{
    c->sr = sample_rate;
    c->d = c->td = 100.0f;
    c->g = c->tg = 0.0f;
    c->a = c->ta = 0.0f;
    /* the line in use: COMB_REF_LEN at the reference rate, the next power of two that holds the same time above */
    c->len = COMB_REF_LEN;
    while ((float)(COMB_REF_LEN - 4) * c->sr / DSP_REF_SR > (float)(c->len - 4) && c->len < COMB_SIZE)
        c->len *= 2;
    comb_reset(c);
}

void comb_reset(comb_t *c)
{
    for (int i = 0; i < COMB_SIZE; i++)
        c->buf[i] = 0.0f;
    c->w = 0;
    c->lp = 0.0f;
    c->snap = 1;
}

void comb_set(comb_t *c, float freq_hz, float feedback, float damping)
{
    float d = c->sr / dsp_clampf(freq_hz, 20.0f, 0.45f * c->sr);
    /* the longest delay: the same time at every rate, and never more than the line holds */
    const float longest = dsp_minf((float)(COMB_REF_LEN - 4) * c->sr / DSP_REF_SR, (float)(c->len - 4));
    while (d > longest)
        d *= 0.5f; /* an octave up: same harmonics */
    c->td = dsp_maxf(d, 2.0f);
    c->tg = dsp_clampf(feedback, -0.98f, 0.98f);
    c->ta = fm_rate_pole(0.95f * dsp_clampf(damping, 0.0f, 1.0f), c->sr); /* the loop's low-pass: the same cutoff */
    if (c->snap) {
        c->d = c->td, c->g = c->tg, c->a = c->ta;
        c->snap = 0;
    }
}

/* the line read d samples back from w, between samples (Hermite) */
static inline float comb_read(const comb_t *c, int w, float d)
{
    const int mask = c->len - 1;
    const float pos = (float)(w + c->len) - d; /* > 0: d < len - 4 */
    const int i0 = (int)pos;
    return dsp_hermite4(c->buf[(i0 - 1) & mask], c->buf[i0 & mask], c->buf[(i0 + 1) & mask], c->buf[(i0 + 2) & mask],
                        pos - (float)i0);
}

DSP_FAST_CODE void comb_process(comb_t *c, const float *in, float *out, int n)
{
    const float inv_n = 1.0f / (float)n;
    /* a long delay folds an octave up (comb_set): crossing that fold, gliding the delay over one block would sweep
     * the read head across half the line (a chirp); the two delays are crossfaded instead */
    const int fold = c->td > 1.5f * c->d || c->d > 1.5f * c->td;
    const float d_from = c->d;
    if (fold)
        c->d = c->td;
    const float dd = (c->td - c->d) * inv_n, dg = (c->tg - c->g) * inv_n, da = (c->ta - c->a) * inv_n;
    float d = c->d, g = c->g, a = c->a, lp = c->lp;
    int w = c->w;
    const int mask = c->len - 1;
    for (int i = 0; i < n; i++) {
        d += dd, g += dg, a += da;
        float delayed = comb_read(c, w, d);
        if (fold)
            delayed = dsp_lerp(comb_read(c, w, d_from), delayed, (float)(i + 1) * inv_n);
        lp += (1.0f - a) * (delayed - lp); /* damping in the loop */
        const float y = in[i] + g * lp;
        c->buf[w] = y;
        w = (w + 1) & mask;
        out[i] = y * (1.0f - dsp_absf(g)); /* peak gain ~1 whatever the feedback */
    }
    c->d = d, c->g = g, c->a = a, c->lp = lp, c->w = w;
}
