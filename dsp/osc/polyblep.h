/* polyblep.h — anti-aliased oscillator: saw and pulse (PWM) via 2-point polyBLEP,
 * triangle via 2-point polyBLAMP, sine via table.
 * Reference: Valimaki, Pekonen, Nam, "Perceptually informed synthesis of bandlimited classical
 * waveforms using integrated polynomial interpolation" (JASA 2012); Esqueda et al. (polyBLAMP). */
#ifndef POLYBLEP_H
#define POLYBLEP_H

#include "../core/dsp.h"

typedef enum { OSC_SINE = 0, OSC_SAW, OSC_PULSE, OSC_TRI, OSC_WAVE_COUNT } osc_wave_t;

typedef struct {
    float phase;     /* [0, 1) */
    float dt;        /* current phase increment (f/SR) */
    float dt_target; /* increment reached at the end of the next block */
    float pw, pw_target;
    float inv_sr, max_dt;
    int16_t wave;
    int16_t snap; /* 1: the next block starts directly at the target (note start) */
    float yd;  /* osc_process_pair: the driven oscillator's output one sample late (its steps corrected on both sides) */
    float pwd; /* osc_process_pair: the pulse width its last sample was drawn with, < 0 after a reset */
} osc_t;

void osc_init(osc_t *o, float sample_rate);
/* Restarts from a given phase; the pitch of the next block does not glide from the old one. */
void osc_reset(osc_t *o, float phase);
void osc_set_wave(osc_t *o, osc_wave_t w);
/* Target frequency (Hz) and pulse width (0..1): interpolated over the next block. */
void osc_set(osc_t *o, float freq_hz, float pw);
void osc_process(osc_t *o, float *restrict out, int n);
/* Two oscillators sample by sample, a driven by b: a restarts at every wrap of b when sync is set (hard sync), its
 * frequency follows b's output at audio rate (2^(fm_oct * b)) and its pulse width too (+ pwm * b). b runs as usual.
 * a's steps (its wrap, its pulse edges, the sync reset of any wave) are corrected by a two-point polyBLEP on both
 * sides of the step, and its slope breaks (the triangle's corners, the reset of a triangle or a sine) by a two-point
 * polyBLAMP, so a comes out one sample late. A pulse edge is where the phase meets the width, both moving over the
 * sample: a width that moves faster than the phase gives rising edges too, and each is placed and corrected.
 * Writes n samples of each into out_a and out_b. */
void osc_process_pair(osc_t *a, osc_t *b, float *restrict out_a, float *restrict out_b, int sync, float fm_oct, float pwm, int n);

/* Residuals, exposed for engines that build their own oscillators (t = phase in [0,1), dt = phase
 * increment, idt ~ 1/dt). A step of height h at the wrap: add h * osc_blep(...); a slope change of
 * s per cycle: add s * dt * osc_blamp(...). */
/* The residual of a rising unit step, four points wide: the step minus itself smoothed by a cubic B-spline (Valimaki,
 * Pekonen & Nam 2012). a = the distance to the step in samples, 0 .. 2: R(a) = 1/2 - 2a/3 + a^3/3 - a^4/8 up to 1,
 * (2 - a)^4 / 24 beyond; -R after the step, +R before. Against the two-point residual (a triangular kernel) the
 * aliases under 10 kHz fall by about 25 dB (a saw at 1760 Hz: -53 to -79 dB), and the harmonics roll off a little
 * more towards Nyquist (-2.5 dB at 10 kHz instead of -1.3). idt ~= 1/dt (interpolated, hence the clamps). */
static inline float osc_blep_r(float a)
{
    if (a < 1.0f)
        return 0.5f + a * (-(2.0f / 3.0f) + a * a * ((1.0f / 3.0f) - 0.125f * a));
    const float b = 2.0f - a, b2 = b * b;
    return b2 * b2 * (1.0f / 24.0f);
}
static inline float osc_blep(float t, float dt, float idt)
{
    if (t < 2.0f * dt)
        return -osc_blep_r(dsp_minf(t * idt, 2.0f));
    if (t > 1.0f - 2.0f * dt)
        return osc_blep_r(dsp_minf((1.0f - t) * idt, 2.0f));
    return 0.0f;
}

/* polyBLAMP residual of a unit slope break (per sample). */
static inline float osc_blamp(float t, float dt, float idt)
{
    if (t < dt) {
        const float y = 1.0f - dsp_minf(t * idt, 1.0f);
        return y * y * y * (1.0f / 6.0f);
    }
    if (t > 1.0f - dt) {
        const float y = dsp_maxf((t - 1.0f) * idt, -1.0f) + 1.0f;
        return y * y * y * (1.0f / 6.0f);
    }
    return 0.0f;
}


#endif /* POLYBLEP_H */
