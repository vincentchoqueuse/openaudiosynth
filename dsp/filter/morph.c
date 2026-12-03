/* morph.c — the morphing filter table (see morph.h): frames of pole/zero sections, interpolated in the poles'
 * octaves and Q and in the zeros' place, turned once per call into second-order sections whose coefficients are
 * ramped across it. Each section is a trapezoidal state-variable filter with an output mix, which has the cookbook
 * biquad's response when frozen and stays bounded however its coefficients move. (A direct-form biquad does not:
 * stable at every instant, it is still pumped by its coefficients' motion, and a cutoff hopping at each block made
 * it run away.)
 * References: D. Rossum, ICMC 1992 (pole-zero morphing); RBJ cookbook (section gains at the pole); A. Wishnick,
 * "Time-varying filters for musical applications", DAFx-14 (any biquad as a state-variable filter and a mix). */
#include "morph.h"
#include "../core/fastmath.h"
#include "svf_tpt.h"

#define N MORPH_NYQ
#define OFF {0.0f, 0.0f, 0.0f, 0.0f, 0.0f} /* a section not used by the table */

/* {pole ratio, Q, zero ratio, depth, gain at the pole} */
static const morph_section_t TABLES[MORPH_TABLE_COUNT][MORPH_FRAMES][MORPH_SECTIONS] = {
    /* Classic: 24 dB low-pass, band-pass (high-pass 12 x low-pass 12), high-pass, high-pass an octave up. The
     * gains at the pole are the sections' Q: each section is then the cookbook one, unity in its pass band. */
    {
        {{1.0f, 0.54f, N, 1.0f, 0.54f}, {1.0f, 1.31f, N, 1.0f, 1.31f}, OFF, OFF},
        {{1.0f, 0.54f, 0.0f, 1.0f, 0.54f}, {1.0f, 1.31f, N, 1.0f, 1.31f}, OFF, OFF},
        {{1.0f, 0.54f, 0.0f, 1.0f, 0.54f}, {1.0f, 1.31f, 0.0f, 1.0f, 1.31f}, OFF, OFF},
        {{2.0f, 0.54f, 0.0f, 1.0f, 0.54f}, {2.0f, 1.31f, 0.0f, 1.0f, 1.31f}, OFF, OFF},
    },
    /* Growl: a soft low-pass high above, and three dark formant peaks moving like a mouth, oo, oh, ah, ee (a cutoff
     * near 500 Hz puts them where a low voice has them) */
    {
        {{6.0f, 0.7f, N, 1.0f, 0.7f}, {0.6f, 6.0f, 0, -1, 6.0f}, {1.6f, 8.0f, 0, -1, 4.0f}, {4.0f, 10.0f, 0, -1, 3.0f}},
        {{6.0f, 0.7f, N, 1.0f, 0.7f}, {0.9f, 6.0f, 0, -1, 6.0f}, {1.8f, 8.0f, 0, -1, 4.0f}, {4.6f, 10.0f, 0, -1, 3.0f}},
        {{6.0f, 0.7f, N, 1.0f, 0.7f}, {1.4f, 5.0f, 0, -1, 6.0f}, {2.2f, 7.0f, 0, -1, 4.0f}, {5.0f, 9.0f, 0, -1, 3.0f}},
        {{6.0f, 0.7f, N, 1.0f, 0.7f}, {0.5f, 6.0f, 0, -1, 5.0f}, {3.6f, 9.0f, 0, -1, 5.0f}, {5.6f, 10.0f, 0, -1, 3.0f}},
    },
};

/* the zeros' place on 0..1 (0 = DC, 1 = Nyquist ratio), so a zero can travel from one end to the other */
static float zwarp(float r) { return r / (1.0f + r); }

void morph_frame(int table, float position, morph_section_t *out)
{
    table = dsp_clampi(table, 0, MORPH_TABLE_COUNT - 1);
    const float x = dsp_clampf(position, 0.0f, 1.0f) * (float)(MORPH_FRAMES - 1);
    const int f = dsp_clampi((int)x, 0, MORPH_FRAMES - 2);
    const float t = x - (float)f;
    for (int i = 0; i < MORPH_SECTIONS; i++) {
        const morph_section_t *a = &TABLES[table][f][i], *b = &TABLES[table][f + 1][i];
        morph_section_t *o = &out[i];
        if (a->pole <= 0.0f) {
            *o = *a;
            continue;
        }
        o->pole = fm_exp2(dsp_lerp(fm_log2(a->pole), fm_log2(b->pole), t));
        o->q = fm_exp2(dsp_lerp(fm_log2(a->q), fm_log2(b->q), t));
        const float ua = zwarp(a->zero), ub = zwarp(b->zero), u = dsp_lerp(ua, ub, t);
        o->zero = u / dsp_maxf(1.0f - u, 1e-6f);
        /* zeros crossing the spectrum (low-pass to high-pass) would cross the poles: they draw in toward the origin on
         * the way, all the way at mid-path for a full crossing, so a section is never a notch on its own resonance */
        const float du = ub > ua ? ub - ua : ua - ub;
        o->depth = a->depth < 0.0f ? -1.0f : dsp_lerp(a->depth, b->depth, t) * (1.0f - 4.0f * t * (1.0f - t) * du);
        o->gain = dsp_lerp(a->gain, b->gain, t);
    }
}

void morph_reset(morph_t *m)
{
    for (int i = 0; i < MORPH_SECTIONS; i++)
        m->s1[i] = m->s2[i] = 0.0f;
    m->env = m->last = 0.0f;
    m->snap = 1;
}

void morph_init(morph_t *m, float sample_rate)
{
    m->sr = sample_rate;
    m->table = MORPH_CLASSIC;
    m->cutoff = 1000.0f;
    m->position = m->reso = m->drive = m->feedback = m->follow = 0.0f;
    m->env_up = fm_onepole(1.0f / (0.002f * sample_rate));   /* 2 ms up */
    m->env_down = fm_onepole(1.0f / (0.080f * sample_rate)); /* 80 ms down */
    for (int i = 0; i < MORPH_SECTIONS; i++) {
        m->m0[i] = 1.0f; /* a section that passes its input */
        m->m1[i] = m->m2[i] = 0.0f;
        m->a1[i] = 1.0f;
        m->a2[i] = m->a3[i] = 0.0f;
        m->lim[i] = 1.0f;
    }
    m->active = 0;
    m->top = 1.0f;
    morph_reset(m);
}

void morph_set(morph_t *m, int table, float cutoff_hz, float position, float reso, float drive, float feedback,
               float follow)
{
    m->table = dsp_clampi(table, 0, MORPH_TABLE_COUNT - 1);
    m->cutoff = dsp_clampf(cutoff_hz, 10.0f, 0.45f * m->sr);
    m->position = dsp_clampf(position, 0.0f, 1.0f);
    m->reso = dsp_clampf(reso, 0.0f, 1.0f);
    m->drive = dsp_clampf(drive, 0.0f, 1.0f);
    m->feedback = dsp_clampf(feedback, -1.0f, 1.0f);
    m->follow = dsp_clampf(follow, 0.0f, 1.0f);
}

/* |1 + c1 e^-jw + c2 e^-2jw|^2 at w = 2 pi th */
static float mag2(float c1, float c2, float th)
{
    const float re = 1.0f + c1 * fm_cos(th) + c2 * fm_cos(2.0f * th);
    const float im = -(c1 * fm_sin(th) + c2 * fm_sin(2.0f * th));
    return re * re + im * im;
}

/* the target biquads for the position p */
/* a block's targets: the sections' coefficients and mixes at its end */
typedef struct {
    float u1[MORPH_SECTIONS], u2[MORPH_SECTIONS], u3[MORPH_SECTIONS], t0[MORPH_SECTIONS], t1[MORPH_SECTIONS], t2[MORPH_SECTIONS];
} morph_target_t;

static void targets(morph_t *m, float p, morph_target_t *tg)
{
    morph_section_t sec[MORPH_SECTIONS];
    morph_frame(m->table, p, sec);
    const float inv_sr = 1.0f / m->sr;
    const float qk = fm_exp2(3.0f * m->reso), gk = fm_exp2(m->reso); /* Q x8, the peak x2 (a third as much) */
    float th_at[MORPH_SECTIONS];
    float b0[MORPH_SECTIONS], b1[MORPH_SECTIONS], b2[MORPH_SECTIONS], p1[MORPH_SECTIONS], p2[MORPH_SECTIONS]; /* as biquads */
    m->active = 0;
    for (int i = 0; i < MORPH_SECTIONS; i++) {
        const morph_section_t *s = &sec[i];
        if (s->pole <= 0.0f) {
            tg->t0[i] = 1.0f, tg->t1[i] = tg->t2[i] = 0.0f;
            tg->u1[i] = 1.0f, tg->u2[i] = tg->u3[i] = 0.0f;
            continue;
        }
        m->active = i + 1;
        const float th = dsp_clampf(m->cutoff * s->pole, 10.0f, 0.45f * m->sr) * inv_sr; /* cycles per sample */
        const float q = s->q * qk;
        /* the cookbook's poles: alpha = sin(w) / 2Q, stable for every Q > 0 */
        const float al = fm_sin(th) / (2.0f * q), ia = 1.0f / (1.0f + al);
        const float a1 = -2.0f * fm_cos(th) * ia, a2 = (1.0f - al) * ia;
        const float r = fm_sqrt(a2); /* the poles' radius */
        float d, thz, g; /* the zeros' radius and angle (cycles per sample), the gain */
        if (s->depth < 0.0f) { /* peak: zeros on the pole's angle, radius d: away 1, on it (1 - d) / (1 - r) */
            d = dsp_clampf(1.0f - s->gain * gk * (1.0f - r), 0.0f, 0.9999f);
            thz = th;
            g = 1.0f;
        } else {
            d = s->depth;
            thz = dsp_clampf(s->zero * m->cutoff * inv_sr, 0.0f, 0.5f);
        }
        const float c1 = -2.0f * d * fm_cos(thz), c2 = d * d;
        if (s->depth >= 0.0f)
            g = s->gain * gk * fm_sqrt(mag2(a1, a2, th) / dsp_maxf(mag2(c1, c2, th), 1e-9f));
        m->lim[i] = dsp_maxf(1.0f, s->gain * gk);
        th_at[i] = th;
        b0[i] = g, b1[i] = g * c1, b2[i] = g * c2, p1[i] = a1, p2[i] = a2;
        /* The same section as a state-variable filter: the cookbook's poles are those of g = tan(w / 2), k = 1 / Q.
         * Its numerator n2 s^2 + n1 s + n0 (s = (z - 1) / (z + 1)) from the biquad's: n0 = D (b0 + b1 + b2) / 4,
         * n1 = D (b0 - b2) / 2, n2 = D (b0 - b1 + b2) / 4 with D = 1 + g k + g^2; the sums are taken from the zeros'
         * radius and angle, with no difference of near-equal numbers at low cutoffs. Then the mix: m0 = n2,
         * m1 = (n1 - n2 g k) / g, m2 = n0 / g^2 - n2. */
        const float gt = fm_tan_pi(th), k = 1.0f / q;
        const svf_coef_t c = svf_coef(gt, k);
        const float sz = fm_sin(0.5f * thz), cz = fm_cos(0.5f * thz), e = 1.0f - d;
        const float dd = 0.25f * g * (1.0f + gt * (gt + k));
        const float n0 = dd * (e * e + 4.0f * d * sz * sz), n2 = dd * (e * e + 4.0f * d * cz * cz);
        const float n1 = 2.0f * dd * e * (1.0f + d);
        tg->u1[i] = c.a1, tg->u2[i] = c.a2, tg->u3[i] = c.a3;
        tg->t0[i] = n2, tg->t1[i] = (n1 - n2 * gt * k) / gt, tg->t2[i] = n0 / (gt * gt) - n2;
    }
    /* the cascade's gain at each resonance (squared), the highest kept: what the feedback loop is scaled by */
    float top = 1.0f;
    for (int k = 0; k < m->active; k++) {
        if (sec[k].pole <= 0.0f)
            continue;
        float h = 1.0f;
        for (int i = 0; i < m->active; i++)
            if (sec[i].pole > 0.0f)
                h *= mag2(b1[i] / b0[i], b2[i] / b0[i], th_at[k]) * b0[i] * b0[i] /
                     dsp_maxf(mag2(p1[i], p2[i], th_at[k]), 1e-12f);
        top = dsp_maxf(top, h);
    }
    m->top = fm_sqrt(top);
}

void morph_process(morph_t *m, const float *in, float *out, int n)
{
    if (n <= 0)
        return;
    morph_target_t target, *tg = &target;
    targets(m, dsp_minf(1.0f, m->position + m->follow * dsp_minf(1.0f, 4.0f * m->env)), tg);
    const int ns = m->active;
    const float inv_n = m->snap ? 0.0f : 1.0f / (float)n;
    if (m->snap) /* the first block after a reset starts on its filter */
        for (int i = 0; i < MORPH_SECTIONS; i++) {
            m->a1[i] = tg->u1[i], m->a2[i] = tg->u2[i], m->a3[i] = tg->u3[i];
            m->m0[i] = tg->t0[i], m->m1[i] = tg->t1[i], m->m2[i] = tg->t2[i];
        }
    m->snap = 0;
    float d1[MORPH_SECTIONS], d2[MORPH_SECTIONS], d3[MORPH_SECTIONS], e0[MORPH_SECTIONS], e1[MORPH_SECTIONS], e2[MORPH_SECTIONS];
    for (int i = 0; i < ns; i++) {
        d1[i] = (tg->u1[i] - m->a1[i]) * inv_n, d2[i] = (tg->u2[i] - m->a2[i]) * inv_n;
        d3[i] = (tg->u3[i] - m->a3[i]) * inv_n, e0[i] = (tg->t0[i] - m->m0[i]) * inv_n;
        e1[i] = (tg->t1[i] - m->m1[i]) * inv_n, e2[i] = (tg->t2[i] - m->m2[i]) * inv_n;
    }
    const int sat = m->drive > 0.0f;
    /* each section's ceiling, from 1.5 x its gain (a full-scale input barely touched) down to 0.19 x (clipped); unity
     * gain below it */
    float ik[MORPH_SECTIONS], k[MORPH_SECTIONS];
    const float c = 1.5f * fm_exp2(-3.0f * m->drive);
    for (int i = 0; i < ns; i++)
        ik[i] = c * m->lim[i], k[i] = 1.0f / ik[i];
    /* what the clipping takes, about, given back; and what a positive feedback adds (1 / (1 - fb) at its peak, its
     * saturation holding it lower), about, taken */
    const float makeup = (sat ? fm_exp2(2.0f * m->drive) : 1.0f) / (1.0f + dsp_maxf(m->feedback, 0.0f));
    /* the loop's gain scaled by the cascade's highest gain, so that 1 is a little past the point where it rings by
     * itself (where the cascade's phase lets it) whatever the table and the resonance */
    const float fb = 1.3f * m->feedback / m->top;
    float env = m->env, last = m->last;
    for (int j = 0; j < n; j++) {
        const float x = in[j];
        const float ax = x < 0.0f ? -x : x;
        env += (ax > env ? m->env_up : m->env_down) * (ax - env);
        float y = x + fb * last;
        for (int i = 0; i < ns; i++) {
            m->a1[i] += d1[i], m->a2[i] += d2[i], m->a3[i] += d3[i];
            m->m0[i] += e0[i], m->m1[i] += e1[i], m->m2[i] += e2[i];
            const float v3 = y - m->s2[i];
            const float v1 = m->a1[i] * m->s1[i] + m->a2[i] * v3;
            const float v2 = m->s2[i] + m->a2[i] * m->s1[i] + m->a3[i] * v3;
            m->s1[i] = 2.0f * v1 - m->s1[i];
            m->s2[i] = 2.0f * v2 - m->s2[i];
            const float v = m->m0[i] * y + m->m1[i] * v1 + m->m2[i] * v2;
            y = (sat && i + 1 < ns) ? ik[i] * fm_tanh(k[i] * v) : v;
        }
        last = fm_tanh(y);
        out[j] = makeup * y;
    }
    for (int i = 0; i < ns; i++) { /* land exactly on the targets */
        m->a1[i] = tg->u1[i], m->a2[i] = tg->u2[i], m->a3[i] = tg->u3[i];
        m->m0[i] = tg->t0[i], m->m1[i] = tg->t1[i], m->m2[i] = tg->t2[i];
    }
    m->env = env, m->last = last;
}
