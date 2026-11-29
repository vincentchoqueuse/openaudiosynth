/* spatial.c — the auto-pan and the width (see spatial.h). The auto-pan's gains are computed at the block's ends and
 * ramped across it (an LFO of at most 10 Hz moves little in 32 samples). */
#include "spatial.h"
#include "../core/fastmath.h"

void autopan_init(autopan_t *a, float sr)
{
    a->sr = sr;
    autopan_reset(a);
}

void autopan_reset(autopan_t *a)
{
    a->phase = 0.0f;
    a->gl = a->gr = 1.0f;
}

/* the LFO, -1..1 at phase 0..1: a sine, or a triangle (both 0 at phase 0, rising) */
static inline float lfo(int shape, float ph)
{
    if (shape == 1)
        return ph < 0.25f ? 4.0f * ph : ph < 0.75f ? 2.0f - 4.0f * ph : 4.0f * ph - 4.0f;
    return fm_sin(ph);
}

DSP_FAST_CODE void autopan_process(autopan_t *a, float *L, float *R, int n, float depth, float rate_hz, int shape,
                                   float grid_phase)
{
    const float d = dsp_clampf(depth, 0.0f, 1.0f);
    if (grid_phase >= 0.0f)
        a->phase = fm_frac(grid_phase);
    else
        a->phase = fm_frac(a->phase + rate_hz * (float)n / a->sr);
    /* the position -1..1, then the constant-power law, normalized so the centre is untouched: cos and sin of
     * (1 + p) pi / 4, times sqrt 2 */
    const float p = d * lfo(shape, a->phase), q = 0.125f * (1.0f + p); /* fm_sin takes cycles: (1 + p) / 8 */
    const float gl = d > 0.0f ? 1.41421356f * fm_sin(q + 0.25f) : 1.0f, gr = d > 0.0f ? 1.41421356f * fm_sin(q) : 1.0f;
    const float l0 = a->gl, r0 = a->gr;
    a->gl = gl, a->gr = gr;
    if (l0 == 1.0f && r0 == 1.0f && gl == 1.0f && gr == 1.0f)
        return; /* at rest: untouched */
    const float dl = (gl - l0) / (float)n, dr = (gr - r0) / (float)n;
    for (int i = 0; i < n; i++) {
        L[i] *= l0 + dl * (float)(i + 1);
        R[i] *= r0 + dr * (float)(i + 1);
    }
}

DSP_FAST_CODE void width_process(float *L, float *R, int n, float w0, float w1)
{
    if (w0 == 1.0f && w1 == 1.0f)
        return;
    const float dw = (w1 - w0) / (float)n;
    for (int i = 0; i < n; i++) {
        const float w = w0 + dw * (float)(i + 1), m = 0.5f * (L[i] + R[i]), sd = 0.5f * (L[i] - R[i]) * w;
        L[i] = m + sd;
        R[i] = m - sd;
    }
}
