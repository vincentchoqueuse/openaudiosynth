/* eq.c — the four-band parametric equalizer (see eq.h): per band an SVF in TPT form (Simper's a1/a2/a3 update) and
 * the mix of its outputs that gives a bell or a shelf; settings glide at control rate, coefficients per block. */
#include "eq.h"
#include "../core/fastmath.h"

#define EQ_GLIDE_S 0.005f
#define EQ_FLAT_DB 0.01f /* a band this close to 0 dB is skipped */

void eq_init(eq_t *e, float sr)
{
    e->sr = sr;
    e->inv_sr = 1.0f / sr;
    e->k = 1.0f - fm_exp2(-FM_LOG2E * (float)SYNTH_BLOCK / (EQ_GLIDE_S * sr));
    static const float f0[EQ_BANDS] = {100.0f, 500.0f, 2500.0f, 8000.0f};
    for (int b = 0; b < EQ_BANDS; b++) {
        eq_set_band(e, b, f0[b], 0.0f, 1.0f);
        e->lf[b] = fm_log2(f0[b]), e->g[b] = 0.0f, e->lq[b] = 0.0f;
    }
    e->on = 0;
    e->mix_prev = 0.0f;
    eq_reset(e);
}

void eq_reset(eq_t *e)
{
    for (int c = 0; c < 2; c++)
        for (int b = 0; b < EQ_BANDS; b++)
            e->ic[c][b][0] = e->ic[c][b][1] = 0.0f;
    e->snap = 1;
}

void eq_set_on(eq_t *e, int on)
{
    if (on && !e->on && e->mix_prev == 0.0f)
        eq_reset(e); /* from silence of its own: no old state, the settings where they are asked */
    e->on = on != 0;
}

void eq_set_band(eq_t *e, int b, float freq_hz, float gain_db, float q)
{
    if (b < 0 || b >= EQ_BANDS)
        return;
    e->freq[b] = dsp_clampf(freq_hz, 10.0f, 0.45f * e->sr);
    e->gain[b] = dsp_clampf(gain_db, -30.0f, 30.0f);
    e->q[b] = dsp_clampf(q, 0.1f, 20.0f);
}

/* the coefficients of band b from where its settings are */
static void coefs(eq_t *e, int b)
{
    const float f = fm_exp2(e->lf[b]), gdb = e->g[b], q = b == 0 || b == EQ_BANDS - 1 ? EQ_SHELF_Q : fm_exp2(e->lq[b]);
    const float A = fm_db2lin(0.5f * gdb), sqA = fm_db2lin(0.25f * gdb); /* A = 10^(dB/40) */
    float g = fm_tan_pi(dsp_minf(f * e->inv_sr, 0.45f)), k = 1.0f / q;
    eq_coef_t *c = &e->c[b];
    if (b == 0) { /* low shelf */
        g /= sqA;
        c->m0 = 1.0f, c->m1 = k * (A - 1.0f), c->m2 = A * A - 1.0f;
    } else if (b == EQ_BANDS - 1) { /* high shelf */
        g *= sqA;
        c->m0 = A * A, c->m1 = k * (1.0f - A) * A, c->m2 = 1.0f - A * A;
    } else { /* bell: its bandwidth kept as Q says whatever the gain */
        k = 1.0f / (q * A);
        c->m0 = 1.0f, c->m1 = k * (A * A - 1.0f), c->m2 = 0.0f;
    }
    c->a1 = 1.0f / (1.0f + g * (g + k));
    c->a2 = g * c->a1;
    c->a3 = g * c->a2;
}

static DSP_FAST_CODE void band(const eq_coef_t *c, float *ic, float *x, int n)
{
    float ic1 = ic[0], ic2 = ic[1];
    for (int i = 0; i < n; i++) {
        const float v0 = x[i], v3 = v0 - ic2;
        const float v1 = c->a1 * ic1 + c->a2 * v3;
        const float v2 = ic2 + c->a2 * ic1 + c->a3 * v3;
        ic1 = 2.0f * v1 - ic1;
        ic2 = 2.0f * v2 - ic2;
        x[i] = c->m0 * v0 + c->m1 * v1 + c->m2 * v2;
    }
    ic[0] = ic1, ic[1] = ic2;
}

DSP_FAST_CODE void eq_process(eq_t *e, float *L, float *R, int n)
{
    const float m0 = e->mix_prev, m1 = e->on ? 1.0f : 0.0f;
    if (m0 == 0.0f && m1 == 0.0f)
        return; /* off: untouched */
    e->mix_prev = m1;
    const float k = e->snap ? 1.0f : e->k;
    e->snap = 0;
    int active[EQ_BANDS];
    for (int b = 0; b < EQ_BANDS; b++) {
        e->lf[b] += (fm_log2(e->freq[b]) - e->lf[b]) * k;
        e->g[b] += (e->gain[b] - e->g[b]) * k;
        e->lq[b] += (fm_log2(e->q[b]) - e->lq[b]) * k;
        active[b] = dsp_absf(e->g[b]) > EQ_FLAT_DB;
        if (active[b])
            coefs(e, b);
        else
            e->ic[0][b][0] = e->ic[0][b][1] = e->ic[1][b][0] = e->ic[1][b][1] = 0.0f;
    }
    float dl[SYNTH_BLOCK], dr[SYNTH_BLOCK];
    const int blend = m0 != m1;
    if (blend)
        for (int i = 0; i < n; i++)
            dl[i] = L[i], dr[i] = R[i];
    for (int b = 0; b < EQ_BANDS; b++)
        if (active[b]) {
            band(&e->c[b], e->ic[0][b], L, n);
            band(&e->c[b], e->ic[1][b], R, n);
        }
    if (blend) { /* switched on or off: a cross-fade over the block */
        const float step = (m1 - m0) / (float)n;
        for (int i = 0; i < n; i++) {
            const float m = m0 + step * (float)(i + 1);
            L[i] = dl[i] + m * (L[i] - dl[i]);
            R[i] = dr[i] + m * (R[i] - dr[i]);
        }
    }
}
