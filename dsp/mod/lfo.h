/* lfo.h — low-frequency oscillator evaluated at control rate (one value per block).
 * Shapes: sine, triangle, saw, square, sample-and-hold. Bipolar output in [-1, 1].
 * No anti-aliasing needed: consumers interpolate the value over the block. */
#ifndef LFO_H
#define LFO_H

#include "../core/dsp.h"

typedef enum { LFO_SINE = 0, LFO_TRI, LFO_SAW, LFO_SQUARE, LFO_SH, LFO_WAVE_COUNT } lfo_wave_t;

/* The shapes over one cycle, ph in 0..1, -1..1 (the sine is fm_sin). */
static inline float lfo_tri(float ph) { return 1.0f - 4.0f * dsp_absf(ph - 0.5f); }
static inline float lfo_saw(float ph) { return 2.0f * ph - 1.0f; }
static inline float lfo_square(float ph) { return ph < 0.5f ? 1.0f : -1.0f; }

typedef struct {
    float phase, inc, inv_sr, sh;
    uint32_t rng;
    int wave;
} lfo_t;

void lfo_init(lfo_t *l, float sample_rate, uint32_t seed);
void lfo_reset(lfo_t *l, float phase);
void lfo_set(lfo_t *l, float rate_hz, lfo_wave_t wave);
/* Advances by n samples and returns the value at the end of the step. */
float lfo_advance(lfo_t *l, int n);

#endif /* LFO_H */
