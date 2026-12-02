/* noise.h — uniform white noise in [-1, 1) (times its rate gain) via xorshift32 (Marsaglia 2003).
 * Deterministic: same seed -> bit-identical sequence. */
#ifndef NOISE_H
#define NOISE_H

#include "../core/fastmath.h"

typedef struct {
    uint32_t state;
    float gain; /* 1 unless noise_set_rate was called */
} noise_t;

static inline void noise_init(noise_t *z, uint32_t seed)
{
    z->state = dsp_seed(seed);
    z->gain = 1.0f;
}

/* The same level per Hz at every sample rate (fm_rate_gain): without it the same level per sample. */
static inline void noise_set_rate(noise_t *z, float sample_rate) { z->gain = fm_rate_gain(sample_rate); }

static inline void noise_process(noise_t *z, float *restrict out, int n)
{
    uint32_t s = z->state;
    const float g = z->gain;
    for (int i = 0; i < n; i++)
        out[i] = g * dsp_rand_bipolar(&s);
    z->state = s;
}

#endif /* NOISE_H */
