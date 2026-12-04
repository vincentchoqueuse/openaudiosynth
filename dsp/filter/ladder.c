/* ladder.c — ZDF ladder (see ladder.h).
 * One-pole TPT stage: y = G x + (1 - G) s, s <- 2y - s, with G = g/(1+g), g = tan(pi fc / fs).
 * Cascade: y4 = G^4 u + S, S = (1-G)(G^3 s1 + G^2 s2 + G s3 + s4); feedback u = x - k y4 solved
 * without delay: u = (x - k S) d, d = 1/(1 + k G^4). The input then goes through 2 tanh(u/2): unity
 * gain for small signals, bounded for large ones (this also bounds self-oscillation).
 * G, k and d are interpolated linearly per sample over the block (no division in the loop).
 * With a saturation in each stage (ladder_set_stages), stage i obeys y_i = s_i + g (w_i-1 - w_i), w = sat(y) =
 * t y with the gain t = sat(s) / s taken from the stage's state, as a ratio p / q (fm_tanh's own Pade). Then
 * m_i = (1-G) s_i + G w_i-1, y_i = m_i q_i r_i, w_i = m_i p_i r_i, r_i = 1 / ((1-G) q_i + G p_i): linear in w_0,
 * the saturated input node sat(x - k y_4), so y_4 = A + B w_0 closes the loop in one more division. */
#include "ladder.h"
#include "../core/fastmath.h"


void ladder_init(ladder_t *l, float sr)
{
    l->sr = sr;
    l->comp_amount = 0.35f;
    l->mode = LADDER_LP24;
    l->oversample = 1;
    l->stages = 0;
    ladder_reset(l);
    ladder_set(l, 1000.0f, 0.0f, 0.0f);
    l->snap = 1;
}

void ladder_reset(ladder_t *l)
{
    for (int i = 0; i < 4; i++)
        l->s[i] = 0.0f;
    hb4x_reset(&l->hb);
    l->snap = 1;
}

void ladder_set_mode(ladder_t *l, ladder_mode_t mode)
{
    l->mode = (int8_t)((unsigned)mode < (unsigned)LADDER_MODE_COUNT ? mode : LADDER_LP24);
}

void ladder_set_stages(ladder_t *l, int on) { l->stages = on != 0; }

void ladder_set_oversampling(ladder_t *l, int factor)
{
    factor = hb_factor(factor);
    if (factor != l->oversample) {
        l->oversample = (int8_t)factor;
        hb4x_reset(&l->hb);
        l->snap = 1;
    }
}

void ladder_set(ladder_t *l, float cutoff_hz, float resonance, float drive)
{
    const float fs = (float)l->oversample * l->sr;
    const float fc = dsp_clampf(cutoff_hz, 10.0f, 0.45f * l->sr);
    const float g = fm_tan_pi(fc / fs);
    const float G = g / (1.0f + g);
    const float k = 4.2f * dsp_clampf(resonance, 0.0f, 1.0f);
    const float G2 = G * G;
    l->tG = G;
    l->tk = k;
    l->td = 1.0f / (1.0f + k * G2 * G2);
    l->drive = 1.0f + 6.0f * dsp_clampf(drive, 0.0f, 1.0f);
    l->inv_drive = 1.0f / l->drive;
    l->comp = 1.0f + l->comp_amount * k; /* partial passband compensation for the resonance */
    if (l->snap) {
        l->G = l->tG, l->k = l->tk, l->d = l->td;
        l->snap = 0;
    }
}

/* What a tick reads that does not change within a block, held in locals so the compiler keeps it in registers. */
typedef struct {
    float drive, inv_drive, comp;
    int mode, stages;
} blk_t;

static inline blk_t blk_of(const ladder_t *l) { return (blk_t){l->drive, l->inv_drive, l->comp, l->mode, l->stages}; }

/* The gain of sat(v) = 2 tanh(v / 2), sat(v) / v, as p / q: fm_tanh's Pade, and 1 / |v/2| once it is flat. */
static inline void sat_gain(float v, float *p, float *q)
{
    const float z = 0.5f * v, z2 = z * z;
    if (z2 >= 9.0f) {
        *p = 1.0f, *q = dsp_absf(z);
    } else {
        *p = 27.0f + z2, *q = 27.0f + 9.0f * z2;
    }
}

/* One sample with a saturation in each stage (see the top of the file). */
static inline float tick_stages(float *restrict s, const blk_t *c, float x, float G, float k)
{
    const float b = 1.0f - G, xd = x * c->drive;
    float p0, q0, P[4], Q[4];
    sat_gain(xd - k * s[3], &p0, &q0); /* the input node, from the last output's state */
    for (int i = 0; i < 4; i++) {
        float p, q;
        sat_gain(s[i], &p, &q);
        const float r = 1.0f / (b * q + G * p);
        P[i] = p * r, Q[i] = q * r;
    }
    /* y4 = A + B w0 */
    const float A = Q[3] * (b * s[3] + G * P[2] * (b * s[2] + G * P[1] * (b * s[1] + G * P[0] * b * s[0])));
    const float G2 = G * G, B = Q[3] * P[2] * P[1] * P[0] * G2 * G2;
    float w = p0 * (xd - k * A) / (q0 + k * B * p0); /* w0 = sat(x - k y4) */
    float y[4];
    for (int i = 0; i < 4; i++) {
        const float m = b * s[i] + G * w;
        y[i] = m * Q[i];
        w = m * P[i];
        s[i] = 2.0f * y[i] - s[i];
    }
    const float out = c->mode == LADDER_LP24 ? y[3] : c->mode == LADDER_LP18 ? y[2] : y[1];
    return out * c->inv_drive * c->comp;
}

/* One sample of the ladder at the internal rate; s: the four stage states (the caller's locals). */
static inline float tick(float *restrict s, const blk_t *c, float x, float G, float k, float d)
{
    if (c->stages)
        return tick_stages(s, c, x, G, k);
    const float b = 1.0f - G, G2 = G * G;
    const float S = b * (G2 * G * s[0] + G2 * s[1] + G * s[2] + s[3]);
    float u = (x * c->drive - k * S) * d;
    u = 2.0f * fm_tanh(0.5f * u); /* saturating input stage */
    float y[4], v = u;
    for (int i = 0; i < 4; i++) {
        y[i] = G * v + b * s[i];
        s[i] = 2.0f * y[i] - s[i];
        v = y[i];
    }
    const float out = c->mode == LADDER_LP24 ? y[3] : c->mode == LADDER_LP18 ? y[2] : y[1];
    return out * c->inv_drive * c->comp;
}

/* One internal sample with the output fed back, one internal sample late, through the post gain and the high-pass. */
static inline float tick_fb(float *restrict s, const blk_t *c, float x, float G, float k, float d, float fb, float post,
                            float hk, float *last, float *hp)
{
    *hp += (*last - *hp) * hk;
    const float y = tick(s, c, x + fb * (*last - *hp), G, k, d);
    *last = y * post;
    return y;
}

/* Without feedback, the block's state in locals; at 2x three passes over the block (all the upsampling, all the
 * ticks, all the downsampling: the half-band's input and output histories are separate, so this is the same
 * arithmetic in the same order as sample by sample, in tight loops). */
DSP_FAST_CODE void ladder_process(ladder_t *l, const float *in, float *out, int n)
{
    const float inv_n = 1.0f / (float)n;
    const float dG = (l->tG - l->G) * inv_n, dk = (l->tk - l->k) * inv_n, dd = (l->td - l->d) * inv_n;
    float G = l->G, k = l->k, d = l->d;
    float s[4] = {l->s[0], l->s[1], l->s[2], l->s[3]};
    const blk_t c = blk_of(l);
    const int os = l->oversample;
    for (int i0 = 0; i0 < n; i0 += SYNTH_BLOCK) {
        const int m = n - i0 < SYNTH_BLOCK ? n - i0 : SYNTH_BLOCK;
        const float *x = in + i0;
        float *y = out + i0;
        if (os == 1) {
            for (int i = 0; i < m; i++) {
                G += dG, k += dk, d += dd;
                y[i] = tick(s, &c, x[i], G, k, d);
            }
        } else if (os == 2) {
            float ua[SYNTH_BLOCK], ub[SYNTH_BLOCK];
            for (int i = 0; i < m; i++)
                hb2x_up(&l->hb.outer, x[i], &ua[i], &ub[i]);
            for (int i = 0; i < m; i++) {
                G += dG, k += dk, d += dd;
                ua[i] = tick(s, &c, ua[i], G, k, d);
                ub[i] = tick(s, &c, ub[i], G, k, d);
            }
            for (int i = 0; i < m; i++)
                y[i] = hb2x_down(&l->hb.outer, ua[i], ub[i]);
        } else { /* 4x: sample by sample (three passes measured slower here: 75 vs 68 ns per poly voice) */
            for (int i = 0; i < m; i++) {
                G += dG, k += dk, d += dd;
                float u[4];
                hb4x_up(&l->hb, x[i], u);
                for (int j = 0; j < 4; j++)
                    u[j] = tick(s, &c, u[j], G, k, d);
                y[i] = hb4x_down(&l->hb, u);
            }
        }
    }
    for (int i = 0; i < 4; i++)
        l->s[i] = s[i];
    l->G = l->tG, l->k = l->tk, l->d = l->td;
}

void ladder_set_compensation(ladder_t *l, float amount) { l->comp_amount = dsp_clampf(amount, 0.0f, 1.0f); }

DSP_FAST_CODE void ladder_process_fb(ladder_t *l, const float *in, const float *post, float fb, float hp_coef,
                                     float *state, float *out, int n)
{
    const float inv_n = 1.0f / (float)n;
    const float dG = (l->tG - l->G) * inv_n, dk = (l->tk - l->k) * inv_n, dd = (l->td - l->d) * inv_n;
    float G = l->G, k = l->k, d = l->d;
    float last = state[0], hp = state[1];
    float s[4] = {l->s[0], l->s[1], l->s[2], l->s[3]};
    const blk_t c = blk_of(l);
    const int os = l->oversample;
    const float hk = hp_coef / (float)os; /* the high-pass at the internal rate (its corner is low: c/os is close) */
    /* the loop closes at the internal rate, one internal sample late: through the oversampling filters it would
     * come back 23 or more samples late, a comb rather than the ladder driving itself */
    for (int i = 0; i < n; i++) {
        G += dG, k += dk, d += dd;
        const float g = post[i];
        if (os == 1)
            out[i] = tick_fb(s, &c, in[i], G, k, d, fb, g, hk, &last, &hp);
        else if (os == 2) {
            float a, b;
            hb2x_up(&l->hb.outer, in[i], &a, &b);
            a = tick_fb(s, &c, a, G, k, d, fb, g, hk, &last, &hp);
            b = tick_fb(s, &c, b, G, k, d, fb, g, hk, &last, &hp);
            out[i] = hb2x_down(&l->hb.outer, a, b);
        } else {
            float u[4];
            hb4x_up(&l->hb, in[i], u);
            for (int j = 0; j < 4; j++)
                u[j] = tick_fb(s, &c, u[j], G, k, d, fb, g, hk, &last, &hp);
            out[i] = hb4x_down(&l->hb, u);
        }
    }
    for (int i = 0; i < 4; i++)
        l->s[i] = s[i];
    state[0] = last, state[1] = hp;
    l->G = l->tG, l->k = l->tk, l->d = l->td;
}
