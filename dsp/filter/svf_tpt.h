/* svf_tpt.h — 2-pole state variable filter in TPT/ZDF topology (trapezoidal, zero delay).
 * Reference: V. Zavalishin, "The Art of VA Filter Design", ch. 4; A. Simper's "a1/a2/a3" form.
 * Coefficients are linearly interpolated over the block: fast modulation without clicks or instability. */
#ifndef SVF_TPT_H
#define SVF_TPT_H

#include "../core/dsp.h"

typedef enum { SVF_LP = 0, SVF_BP, SVF_HP, SVF_NOTCH, SVF_MODE_COUNT } svf_mode_t;

typedef struct {
    float ic1, ic2;            /* integrator states */
    float a1, a2, a3, k;       /* current coefficients */
    float ta1, ta2, ta3, tk;   /* target coefficients at end of block */
    float inv_sr, fmax;
    int mode;
    int snap;
} svf_t;

/* One sample with fixed coefficients, for filters built by hand (a crossover, an equalizer): g = tan(pi fc / sr),
 * k = 1 / Q. Outputs v1 (band-pass, unnormalized: k v1 has unity gain at the centre) and v2 (low-pass); the others
 * are mixes: high-pass x - k v1 - v2, notch x - k v1, all-pass x - 2 k v1. ic: the two integrator states. */
typedef struct { float a1, a2, a3; } svf_coef_t;
static inline svf_coef_t svf_coef(float g, float k)
{
    svf_coef_t c;
    c.a1 = 1.0f / (1.0f + g * (g + k));
    c.a2 = g * c.a1;
    c.a3 = g * c.a2;
    return c;
}
static inline void svf_tick(float *ic, const svf_coef_t *c, float x, float *v1, float *v2)
{
    const float v3 = x - ic[1];
    *v1 = c->a1 * ic[0] + c->a2 * v3;
    *v2 = ic[1] + c->a2 * ic[0] + c->a3 * v3;
    ic[0] = 2.0f * *v1 - ic[0];
    ic[1] = 2.0f * *v2 - ic[1];
}

void svf_init(svf_t *s, float sample_rate);
void svf_reset(svf_t *s);
void svf_set_mode(svf_t *s, svf_mode_t mode);
/* Cutoff in Hz (clamped to 0.45*SR) and quality factor Q (0.707 = Butterworth). */
void svf_set(svf_t *s, float cutoff_hz, float q);
/* in and out may be the same. Normalized band-pass: unity gain at center. */
void svf_process(svf_t *s, const float *in, float *out, int n);

#endif /* SVF_TPT_H */
