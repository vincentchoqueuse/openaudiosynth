/* test.h — minimal test framework (no dependencies) and shared analysis helpers:
 * the default synth driven by MIDI and rendered, FFT, spectrum, frequency estimation, NaN/bounds checks. */
#ifndef TEST_H
#define TEST_H

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "synth.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

extern int t_checks, t_fails;

#define CHECK(cond, ...)                                                     \
    do {                                                                     \
        t_checks++;                                                          \
        if (!(cond)) {                                                       \
            t_fails++;                                                       \
            printf("  FAIL %s:%d: ", __FILE__, __LINE__);                    \
            printf(__VA_ARGS__);                                             \
            printf("\n");                                                    \
        }                                                                    \
    } while (0)

/* Suites */
#define TEST_SUITE(name) void suite_##name(void);
#include "suites.h"
#undef TEST_SUITE
void run_bench(void);

/* ---- the default synth, as every engine suite drives it ---- */
/* A 3-byte MIDI message, now. */
static inline void t_midi3(uint8_t a, uint8_t b, uint8_t c)
{
    const uint8_t m[3] = {a, b, c};
    synth_midi(synth_default(), m, 3, 0);
}
/* n frames, asked 256 at a time as an audio callback would. */
static inline void t_render(float *L, float *R, int n)
{
    for (int i = 0; i < n; i += 256)
        synth_render(synth_default(), L + i, R + i, n - i < 256 ? n - i : 256);
}

/* ---- helpers (fft.c) ---- */
/* Power spectrum in dB (4-term Blackman-Harris window), n a power of 2.
 * db must hold n/2+1 values. */
void spectrum_db(const float *x, int n, float *db);
/* Strongest component away from the harmonics of f0 (+/- 8 bins) below fmax, relative to the strongest peak (dB):
 * what a harmonic sound has there is aliasing (or noise). n a power of 2, db holds n/2+1 values. */
float t_inharmonic_db(const float *x, int n, float f0, float sr, float fmax, float *db);
/* Fundamental frequency from (interpolated) rising zero crossings, after removing the mean. */
float estimate_freq(const float *x, int n, float sr);
/* 1 if all samples are finite and |x| <= bound. */
int all_finite_bounded(const float *x, int n, float bound);
float max_abs(const float *x, int n);
float rms(const float *x, int n);

#endif /* TEST_H */
