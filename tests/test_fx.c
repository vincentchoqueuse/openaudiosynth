/* test_fx.c — (and the rack's gain: its level, untouched at 0 dB) Dattorro plate reverb: bounded and finite, tail decays and gets longer with decay,
 * decorrelated stereo, deterministic, works at 44.1/48/96 kHz. Delay, chorus, freeze; the voice distortion:
 * bounded, deterministic, level held across drives, no comb filtering at a partial mix, aliasing below a threshold.
 * Phaser and flanger: untouched at mix 0, notches where the theory puts them (a static sweep), feedback moves the
 * resonances (positive: multiples of the delay's frequency, negative: odd multiples of half of it), bounded at full
 * feedback with a fast sweep, deterministic. The rack: the default order named in full is the default, another
 * order sounds different, the same order twice is identical, places naming an effect twice still run every effect
 * once, orders of the six stay bounded. Tape: untouched while off, level kept when clean, wow of the depth it says,
 * highs lost, hiss at its level, saturation that holds the peak, deterministic. Shimmer: the tail of a pure tone gains
 * its octave, bounded at full amount with an endless decay. Equalizer: untouched while off, the gain it says at the
 * centre of a bell and inside a shelf (within 0.3 dB), flat far from its bands, a narrow cut narrow, bounded and
 * deterministic while its settings sweep fast. Auto-pan and width: untouched at rest, constant power, on the grid,
 * mono and doubled side. */
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "fx/chorus.h"
#include "fx/delay.h"
#include "fx/dist.h"
#include "fx/eq.h"
#include "fx/spatial.h"
#include "fx/rotary.h"
#include "fx/comp.h"
#include "fx/duck.h"
#include "engines/micro.h"
#include "global_params.h"
#include "fx/busfx.h"
#include "fx/flanger.h"
#include "fx/rack.h"
#include "fx/phaser.h"
#include "fx/reverb.h"
#include "fx/tape.h"
#include "synth.h"
#include "test.h"

/* Index of the largest |x| in [a, b). */
static int argmax_abs(const float *x, int a, int b)
{
    int k = a;
    for (int i = a; i < b; i++)
        if (fabsf(x[i]) > fabsf(x[k]))
            k = i;
    return k;
}

static void test_delay(void)
{
    const float sr = 48000.0f;
    const int n = 48000 * 4;
    float *mem = malloc(sizeof(float) * delay_mem_floats(sr, 2.0f));
    float *x = calloc((size_t)n, sizeof(float)), *L = malloc(sizeof(float) * (size_t)n),
          *R = malloc(sizeof(float) * (size_t)n), *L2 = malloc(sizeof(float) * (size_t)n);
    delay_t d;

    /* echo time exact (no wow), right channel at ratio 1.5, repeats decay */
    delay_init(&d, sr, 2.0f, mem);
    delay_set(&d, 0.25f, 1.5f, 0.5f, 20000.0f, 0.0f, 0.0f, 0);
    d.d_cur[0] = d.d_target[0];
    d.d_cur[1] = d.d_target[1];
    x[0] = 0.5f;
    for (int i = 0; i < n; i += 32)
        delay_process(&d, x + i, x + i, L + i, R + i, 32);
    const int e1 = argmax_abs(L, 0, 18000), e2 = argmax_abs(L, 18000, 30000);
    CHECK(abs(e1 - 12000) <= 1, "delay: first echo at %d instead of 12000", e1);
    CHECK(abs(e2 - 24000) <= 2, "delay: second echo at %d instead of 24000", e2);
    CHECK(fabsf(L[e2]) < fabsf(L[e1]), "delay: repeats do not decay");
    const int r1 = argmax_abs(R, 0, 30000);
    CHECK(abs(r1 - 18000) <= 1, "delay: right echo at %d instead of 18000", r1);

    /* ping-pong: first repeat left, second right */
    delay_init(&d, sr, 2.0f, mem);
    delay_set(&d, 0.25f, 1.0f, 0.6f, 20000.0f, 0.0f, 0.0f, 1);
    for (int i = 0; i < n; i += 32)
        delay_process(&d, x + i, x + i, L + i, R + i, 32);
    CHECK(fabsf(L[argmax_abs(L, 6000, 18000)]) > 10.0f * fabsf(R[argmax_abs(R, 6000, 18000)]),
          "ping-pong: first repeat not on the left");
    CHECK(fabsf(R[argmax_abs(R, 18000, 30000)]) > 10.0f * fabsf(L[argmax_abs(L, 18000, 30000)]),
          "ping-pong: second repeat not on the right");

    /* worst case: max feedback, max drive and wow, noise in, time sweeps: bounded and deterministic */
    for (int run = 0; run < 2; run++) {
        uint32_t r = 77u;
        delay_init(&d, sr, 2.0f, mem);
        for (int i = 0; i < n; i += 32) {
            float in[32];
            for (int j = 0; j < 32; j++)
                in[j] = i < n / 4 ? dsp_rand_bipolar(&r) : 0.0f;
            delay_set(&d, 0.05f + 0.5f * (float)(i % 48000) / 48000.0f, 1.3f, 0.98f, 3000.0f, 1.0f, 1.0f, i > n / 2);
            delay_process(&d, in, in, (run ? L2 : L) + i, R + i, 32);
        }
    }
    CHECK(all_finite_bounded(L, n, 4.0f), "delay worst case: NaN or |y| = %.2f", (double)max_abs(L, n));
    CHECK(memcmp(L, L2, sizeof(float) * (size_t)n) == 0, "delay not deterministic");
    free(mem);
    free(x);
    free(L);
    free(R);
    free(L2);
}

static void test_chorus(void)
{
    const float sr = 48000.0f;
    const int n = 48000 * 2;
    float *x = malloc(sizeof(float) * (size_t)n), *L = malloc(sizeof(float) * (size_t)n),
          *R = malloc(sizeof(float) * (size_t)n);
    uint32_t r = 3u;
    for (int i = 0; i < n; i++)
        x[i] = 0.5f * dsp_rand_bipolar(&r);
    chorus_t *c = malloc(sizeof(chorus_t));

    /* off: exact passthrough */
    chorus_init(c, sr);
    for (int i = 0; i < n; i += 32)
        chorus_process(c, x + i, x + i, L + i, R + i, 32);
    CHECK(memcmp(L, x, sizeof(float) * (size_t)n) == 0, "chorus off is not a passthrough");

    /* on, off a while, then on again over silence: nothing of what played before comes back */
    chorus_init(c, sr);
    chorus_set(c, CHORUS_I, 1.0f);
    for (int i = 0; i < 9600; i += 32)
        chorus_process(c, x + i, x + i, L + i, R + i, 32);
    chorus_set(c, CHORUS_OFF, 0.0f);
    for (int i = 0; i < 9600; i += 32)
        chorus_process(c, x + i, x + i, L + i, R + i, 32);
    static const float zero[4800];
    chorus_set(c, CHORUS_I, 1.0f);
    for (int i = 0; i < 4800; i += 32)
        chorus_process(c, zero + i, zero + i, L + i, R + i, 32);
    CHECK(max_abs(L, 4800) < 1e-6f, "chorus re-enabled replays old audio (%g)", (double)max_abs(L, 4800));

    for (int m = CHORUS_I; m < CHORUS_MODE_COUNT; m++) {
        chorus_init(c, sr);
        chorus_set(c, (chorus_mode_t)m, 1.0f);
        for (int i = 0; i < n; i += 32)
            chorus_process(c, x + i, x + i, L + i, R + i, 32);
        CHECK(all_finite_bounded(L, n, 2.0f) && all_finite_bounded(R, n, 2.0f), "chorus mode %d: NaN or overshoot", m);
        double lr = 0, ll = 0, rr = 0;
        for (int i = 4800; i < n; i++) {
            lr += (double)L[i] * (double)R[i];
            ll += (double)L[i] * (double)L[i];
            rr += (double)R[i] * (double)R[i];
        }
        const double corr = lr / sqrt(ll * rr);
        CHECK(corr < 0.98, "chorus mode %d: no stereo width (corr %.3f)", m, corr);
    }
    free(c);
    free(x);
    free(L);
    free(R);
}

/* freeze holds the tail for every type, the spring too (its own loop gain), keeps the input out, lets go after */
static void test_freeze(void)
{
    const float sr = 48000.0f;
    reverb_t r;
    float *mem = malloc(sizeof(float) * reverb_mem_floats(sr, 1.0f));
    static const int types[2] = {REVERB_PLATE, REVERB_SPRING};
    for (int k = 0; k < 2; k++) {
        reverb_init(&r, sr, 1.0f, mem);
        reverb_set_type(&r, types[k], 1.0f);
        reverb_set(&r, 0.5f, 6000.0f, 0.0f);
        float in[32], oL[32], oR[32];
        uint32_t s = 9u;
        float e_before = 0.0f, e_frozen = 0.0f, e_after = 0.0f;
        for (int b = 0; b < 1500 * 16; b++) { /* 16 s */
            for (int j = 0; j < 32; j++)
                in[j] = b < 1500 * 13 ? 0.3f * dsp_rand_bipolar(&s) : 0.0f;
            if (b == 1500)
                reverb_set_freeze(&r, 1); /* input keeps playing but must not enter */
            if (b == 1500 * 13)
                reverb_set_freeze(&r, 0);
            reverb_process(&r, in, oL, oR, 32);
            const float e = rms(oL, 32);
            if (b == 1499)
                e_before = e;
            if (b > 1500 * 12 && b < 1500 * 13)
                e_frozen = fmaxf(e_frozen, e);
            if (b == 1500 * 16 - 1)
                e_after = e;
        }
        printf("  freeze (%s): level before %.4f, after 11 s frozen %.4f, 3 s after release %.6f\n",
               k ? "spring" : "plate", (double)e_before, (double)e_frozen, (double)e_after);
        CHECK(e_frozen > 0.2f * e_before, "freeze (%s) does not hold the tail", k ? "spring" : "plate");
        CHECK(e_frozen < 3.0f * e_before, "freeze (%s) lets the input in or grows", k ? "spring" : "plate");
        CHECK(e_after < 0.01f * e_before, "tail (%s) does not decay after unfreeze", k ? "spring" : "plate");
    }
    free(mem);
}

/* Impulse response; returns the time (s) for the smoothed energy to fall 60 dB below its maximum. */
static float impulse(float sr, float decay, float *L, float *R, int n)
{
    reverb_t r;
    float *mem = malloc(sizeof(float) * reverb_mem_floats(sr, 1.0f));
    reverb_init(&r, sr, 1.0f, mem);
    reverb_set(&r, decay, 8000.0f, 0.0f);
    float *in = calloc((size_t)n, sizeof(float));
    in[0] = 1.0f;
    for (int i = 0; i < n; i += 32)
        reverb_process(&r, in + i, L + i, R + i, 32);
    free(in);
    free(mem);
    /* energy in 10 ms windows */
    const int w = (int)(0.01f * sr);
    float emax = 0.0f, t60 = -1.0f;
    for (int i = 0; i + w <= n; i += w)
        emax = fmaxf(emax, rms(L + i, w));
    for (int i = 0; i + w <= n; i += w)
        if (rms(L + i, w) > emax * 0.001f)
            t60 = (float)(i + w) / sr;
    return t60;
}


/* Worst line (dB re the fundamental at bin k0) outside +/-4 bins of the harmonics, below bin kmax. */
static float dist_alias_db(const float *db, int k0, int kmax)
{
    float worst = -300.0f;
    for (int k = 5; k < kmax; k++) {
        const int r = k % k0;
        if (r <= 4 || r >= k0 - 4)
            continue;
        if (db[k] > worst)
            worst = db[k];
    }
    return worst - db[k0];
}

static void test_dist(void)
{
    const float sr = 48000.0f;
    const int n = 16384, k0 = 509; /* 1491 Hz on a bin (not a divisor of the rate: aliases fall between harmonics) */
    float *x = malloc(sizeof(float) * (size_t)n), *y = malloc(sizeof(float) * (size_t)n), *y2 = malloc(sizeof(float) * (size_t)n);
    float *db = malloc(sizeof(float) * (size_t)(n / 2 + 1));
    static const char *const names[] = {"off", "soft", "tube", "hard", "fold"};
    dist_t d;
    for (int i = 0; i < n; i++)
        x[i] = 0.7f * sinf(6.28318530717959f * (float)k0 * (float)i / (float)n);
    for (int mode = DIST_SOFT; mode < DIST_MODE_COUNT; mode++) {
        float lo = 1e9f, hi = 0.0f;
        for (int k = 0; k <= 4; k++) {
            const float drive = 9.0f * (float)k; /* 0, 9, 18, 27, 36 dB */
            dist_init(&d, sr);
            dist_set(&d, (dist_mode_t)mode, drive, 20000.0f, 1.0f);
            for (int i = 0; i < n; i += 32)
                dist_process(&d, x + i, y + i, 32);
            CHECK(all_finite_bounded(y, n, 2.0f), "dist %s %.0f dB: NaN or |y| > 2", names[mode], (double)drive);
            const float r = rms(y + 1024, n - 1024);
            lo = fminf(lo, r), hi = fmaxf(hi, r);
            /* determinism */
            dist_init(&d, sr);
            dist_set(&d, (dist_mode_t)mode, drive, 20000.0f, 1.0f);
            for (int i = 0; i < n; i += 32)
                dist_process(&d, x + i, y2 + i, 32);
            CHECK(memcmp(y, y2, sizeof(float) * (size_t)n) == 0, "dist %s: not deterministic", names[mode]);
            if (k == 2) { /* 18 dB: aliases below 10 kHz */
                spectrum_db(y, n, db);
                const float al = dist_alias_db(db, k0, (int)(10000.0f * (float)n / sr));
                printf("  dist %-4s 18 dB on 1491 Hz: worst alias below 10 kHz %.1f dB\n", names[mode], (double)al);
                CHECK(al < -50.0f, "dist %s: alias at %.1f dB", names[mode], (double)al);
            }
        }
        const float spread = 20.0f * log10f(hi / lo);
        printf("  dist %-4s level over 0..36 dB of drive: %.1f dB spread\n", names[mode], (double)spread);
        CHECK(spread < 8.0f, "dist %s: level moves %.1f dB with the drive", names[mode], (double)spread);
    }
    /* a partial mix at a low drive is the dry signal (no comb notch: dry and wet aligned): sines across the band
     * keep their level, 2 kHz included (where an 11.5-sample misalignment notched by about 23 dB) */
    static const float freqs[] = {500.0f, 2087.0f, 4000.0f, 9000.0f};
    for (int f = 0; f < 4; f++) {
        for (int i = 0; i < n; i++)
            x[i] = 0.05f * sinf(6.28318530717959f * freqs[f] * (float)i / sr);
        dist_init(&d, sr);
        dist_set(&d, DIST_SOFT, 0.0f, 20000.0f, 0.5f);
        for (int i = 0; i < n; i += 32)
            dist_process(&d, x + i, y + i, 32);
        const float ratio = 20.0f * log10f(rms(y + 1024, n - 1024) / rms(x + 1024, n - 1024));
        printf("  dist mix 0.5 at %.0f Hz: %.2f dB\n", (double)freqs[f], (double)ratio);
        CHECK(fabsf(ratio) < 1.5f, "dist: a partial mix notches %.0f Hz (%.2f dB)", (double)freqs[f], (double)ratio);
    }
    free(x), free(y), free(y2), free(db);
}

/* gain in dB of a sine at f through a phaser or a flanger (static settings), after 0.2 s */
static float modfx_gain(int flanger, float f, float a, float b, float c, float d, float e, int stages)
{
    static phaser_t ph;
    static flanger_t fl;
    const float sr = 48000.0f;
    float x[32], y[32];
    double in = 0, out = 0;
    if (flanger) {
        flanger_init(&fl, sr);
        flanger_set(&fl, a, b, c, d, e);
    } else {
        phaser_init(&ph, sr);
        phaser_set(&ph, a, b, c, d, e, stages);
    }
    for (int i = 0; i < 48000; i += 32) {
        for (int j = 0; j < 32; j++)
            x[j] = y[j] = 0.1f * sinf(6.28318530717959f * f * (float)(i + j) / sr);
        if (flanger)
            flanger_process(&fl, y, x, 32);
        else
            phaser_process(&ph, y, x, 32);
        for (int j = 0; j < 32 && i >= 9600; j++) {
            const float s = 0.1f * sinf(6.28318530717959f * f * (float)(i + j) / sr);
            in += (double)s * (double)s, out += (double)y[j] * (double)y[j];
        }
    }
    return (float)(10.0 * log10(out / in));
}

static void test_modfx(void)
{
    const float sr = 48000.0f;
    /* phaser, 4 stages at 1 kHz, no sweep, no feedback: notches at fc tan(22.5) and fc tan(67.5), full level at fc */
    const float n1 = modfx_gain(0, 414.2f, 1.0f, 0.0f, 1000.0f, 0.0f, 0.0f, 4);
    const float n2 = modfx_gain(0, 2414.2f, 1.0f, 0.0f, 1000.0f, 0.0f, 0.0f, 4);
    const float pk = modfx_gain(0, 1000.0f, 1.0f, 0.0f, 1000.0f, 0.0f, 0.0f, 4);
    printf("  phaser 4 stages at 1 kHz: %.1f dB at 414 Hz, %.1f dB at 2414 Hz, %.1f dB at 1 kHz\n", (double)n1, (double)n2, (double)pk);
    CHECK(n1 < -30.0f && n2 < -30.0f && fabsf(pk) < 0.5f, "phaser notches: %.1f, %.1f dB; %.1f dB at fc", (double)n1, (double)n2, (double)pk);
    /* flanger, 1 ms, no sweep, no feedback: a notch at 500 Hz, full level at 1 kHz */
    const float fn = modfx_gain(1, 500.0f, 1.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0);
    const float fp = modfx_gain(1, 1000.0f, 1.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0);
    printf("  flanger 1 ms: %.1f dB at 500 Hz, %.1f dB at 1 kHz\n", (double)fn, (double)fp);
    CHECK(fn < -30.0f && fabsf(fp) < 0.5f, "flanger notch %.1f dB, peak %.1f dB", (double)fn, (double)fp);
    /* feedback: positive rings at 1 kHz, negative (hollow) at 500 Hz */
    const float pos = modfx_gain(1, 1000.0f, 1.0f, 0.0f, 1.0f, 0.0f, 0.9f, 0) - modfx_gain(1, 500.0f, 1.0f, 0.0f, 1.0f, 0.0f, 0.9f, 0);
    const float neg = modfx_gain(1, 500.0f, 1.0f, 0.0f, 1.0f, 0.0f, -0.9f, 0) - modfx_gain(1, 1000.0f, 1.0f, 0.0f, 1.0f, 0.0f, -0.9f, 0);
    printf("  flanger feedback +0.9: 1 kHz over 500 Hz by %.1f dB; -0.9: 500 Hz over 1 kHz by %.1f dB\n", (double)pos, (double)neg);
    CHECK(pos > 6.0f && neg > 6.0f, "flanger feedback: +0.9 favours 1 kHz by %.1f dB, -0.9 favours 500 Hz by %.1f dB", (double)pos, (double)neg);

    /* off: untouched; full feedback and a fast sweep on loud noise: bounded, deterministic */
    static phaser_t ph;
    static flanger_t fl;
    const int n = 48000 * 2;
    float *L = malloc(sizeof(float) * (size_t)n), *R = malloc(sizeof(float) * (size_t)n), *L2 = malloc(sizeof(float) * (size_t)n);
    for (int run = 0; run < 3; run++) {
        uint32_t s = dsp_seed(11u);
        for (int i = 0; i < n; i++)
            L[i] = R[i] = dsp_rand_bipolar(&s);
        if (run == 0)
            memcpy(L2, L, sizeof(float) * (size_t)n);
        phaser_init(&ph, sr);
        flanger_init(&fl, sr);
        if (run) {
            phaser_set(&ph, 1.0f, 8.0f, 2000.0f, 1.0f, 0.9f, 12);
            flanger_set(&fl, 1.0f, 8.0f, 10.0f, 1.0f, -0.9f);
        }
        for (int i = 0; i < n; i += 32) {
            phaser_process(&ph, L + i, R + i, 32);
            flanger_process(&fl, L + i, R + i, 32);
        }
        if (run == 0)
            CHECK(memcmp(L, L2, sizeof(float) * (size_t)n) == 0, "phaser and flanger at mix 0 change the signal");
        else if (run == 1) {
            CHECK(all_finite_bounded(L, n, 8.0f) && all_finite_bounded(R, n, 8.0f), "phaser + flanger at full feedback: max %g",
                  (double)fmaxf(max_abs(L, n), max_abs(R, n)));
            memcpy(L2, L, sizeof(float) * (size_t)n);
        } else
            CHECK(memcmp(L, L2, sizeof(float) * (size_t)n) == 0, "phaser + flanger not deterministic");
    }
    free(L), free(R), free(L2);
}

/* One note of the default instrument through a phaser, a delay and a reverb, the rack's places as given. */
static void rack_render(const int *slots, float *L, float *R, int n)
{
    synth_t *s = synth_default();
    synth_init(s, 48000.0f);
    synth_set_engine(s, SYNTH_ENGINE_VA);
    synth_set_param(s, SYNTH_PARAM_PHASER_MIX, 1.0f);
    synth_set_param(s, SYNTH_PARAM_DELAY_MIX, 0.5f);
    synth_set_param(s, SYNTH_PARAM_REVERB_MIX, 0.4f);
    synth_set_param(s, SYNTH_PARAM_FLANGER_MIX, 0.6f);
    synth_set_param(s, SYNTH_PARAM_CHORUS_MODE, 0.5f);
    synth_set_param(s, SYNTH_PARAM_TAPE, 1.0f);
    if (slots)
        for (int k = 0; k < 6; k++)
            synth_set_param(s, SYNTH_PARAM_FX_SLOT_1 + k, ((float)slots[k] + 0.25f) / (float)RACK_UNITS); /* the effects and none: 0 .. RACK_UNITS */
    const uint8_t on[3] = {0x90, 57, 100}, off[3] = {0x80, 57, 0};
    synth_midi(s, on, 3, 0);
    for (int i = 0; i < n; i += 64) {
        if (i == 24000 - 24000 % 64)
            synth_midi(s, off, 3, 0);
        synth_render(s, L + i, R + i, n - i < 64 ? n - i : 64);
    }
}

static void test_rack(void)
{
    const int n = 48000 * 2;
    float *L = malloc(sizeof(float) * (size_t)n), *R = malloc(sizeof(float) * (size_t)n);
    float *L2 = malloc(sizeof(float) * (size_t)n), *R2 = malloc(sizeof(float) * (size_t)n);
    const size_t bytes = sizeof(float) * (size_t)n;
    static const int usual[6] = {0, 1, 2, 3, 4, 5};    /* phaser, flanger, chorus, delay, reverb, tape */
    static const int reversed[6] = {5, 4, 3, 2, 1, 0}; /* the reverb before everything but the tape */
    static const int twice[6] = {4, 4, 4, 3, 3, 3};    /* reverb, delay; those not named go before their usual follower */
    static const int same[6] = {4, 0, 1, 2, 3, 5};
    static const int front[6] = {5, 1, 2, 3, 4, 5};    /* only the first place renamed: the tape first, the rest as usual */
    static const int moved[6] = {5, 0, 1, 2, 3, 4};

    rack_render(NULL, L, R, n);
    rack_render(usual, L2, R2, n);
    CHECK(memcmp(L, L2, bytes) == 0 && memcmp(R, R2, bytes) == 0, "rack: the usual order named in full is not the default");
    CHECK(max_abs(L, n) > 0.05f, "rack: silent (max %g)", (double)max_abs(L, n));

    rack_render(reversed, L2, R2, n);
    double diff = 0.0, ref = 0.0;
    for (int i = 0; i < n; i++)
        diff += (double)(L[i] - L2[i]) * (double)(L[i] - L2[i]), ref += (double)L[i] * (double)L[i];
    printf("  rack reversed against the usual order: difference %.1f dB of the signal\n", 10.0 * log10(diff / ref));
    CHECK(diff > 0.01 * ref, "rack: the reversed order sounds the same (difference %.1f dB)", 10.0 * log10(diff / ref));
    rack_render(reversed, L, R, n);
    CHECK(memcmp(L, L2, bytes) == 0 && memcmp(R, R2, bytes) == 0, "rack: an order is not deterministic");

    rack_render(twice, L, R, n);
    rack_render(same, L2, R2, n);
    CHECK(memcmp(L, L2, bytes) == 0 && memcmp(R, R2, bytes) == 0, "rack: places naming an effect twice do not run every effect once");
    rack_render(front, L, R, n);
    rack_render(moved, L2, R2, n);
    CHECK(memcmp(L, L2, bytes) == 0 && memcmp(R, R2, bytes) == 0, "rack: naming the first place alone does not keep the others in the usual order");

    /* the saturation is an effect of the rack too: named first, it drives the dry note and leaves the echoes and the
     * tail clean, at its usual place (last) it drives them all: the two differ */
    {
        float *A = L, *B = L2;
        for (int run = 0; run < 2; run++) {
            synth_t *s = synth_default();
            synth_init(s, 48000.0f);
            synth_set_engine(s, SYNTH_ENGINE_VA);
            synth_set_param(s, SYNTH_PARAM_DELAY_MIX, 0.5f);
            synth_set_param(s, SYNTH_PARAM_REVERB_MIX, 0.5f);
            synth_set_param(s, SYNTH_PARAM_SATURATION, 0.34f);      /* soft */
            synth_set_param(s, SYNTH_PARAM_SATURATION_DRIVE, 1.0f); /* 24 dB */
            if (run)
                synth_set_param(s, SYNTH_PARAM_FX_SLOT_1, (7.0f + 0.25f) / (float)RACK_UNITS); /* the distortion (the saturation now) first */
            const uint8_t on[3] = {0x90, 45, 110}, off[3] = {0x80, 45, 0};
            synth_midi(s, on, 3, 0);
            float *X = run ? B : A;
            for (int i = 0; i < n; i += 64) {
                if (i == 12032)
                    synth_midi(s, off, 3, 0);
                synth_render(s, X + i, R + i, n - i < 64 ? n - i : 64);
            }
        }
        double d = 0.0, e = 0.0;
        for (int i = 0; i < n; i++)
            d += (double)(A[i] - B[i]) * (double)(A[i] - B[i]), e += (double)A[i] * (double)A[i];
        printf("  saturation first against last: difference %.1f dB of the signal\n", 10.0 * log10(d / e + 1e-30));
        CHECK(all_finite_bounded(B, n, 1.0f) && d > 0.01 * e, "rack: the saturation moved first sounds the same (%.1f dB)",
              10.0 * log10(d / e + 1e-30));
    }

    /* orders of the six: finite and bounded */
    int order[6], bad = 0;
    float worst = 0.0f;
    for (int code = 0; code < 46656; code++) {
        int seen = 0, c = code;
        for (int k = 0; k < 6; k++)
            order[k] = c % 6, c /= 6, seen |= 1 << order[k];
        if (seen != 63 || code % 97) /* the permutations, one in 97 of them */
            continue;
        rack_render(order, L, R, 24000);
        if (!all_finite_bounded(L, 24000, 2.0f) || !all_finite_bounded(R, 24000, 2.0f))
            bad++;
        worst = fmaxf(worst, fmaxf(max_abs(L, 24000), max_abs(R, 24000)));
    }
    CHECK(bad == 0, "rack: %d orders not finite or over 2 (max %g)", bad, (double)worst);
    synth_init(synth_default(), 48000.0f);
    free(L), free(R), free(L2), free(R2);
}

static void tape_run(tape_t *t, float *L, float *R, int n)
{
    for (int i = 0; i < n; i += 32)
        tape_process(t, L + i, R + i, n - i < 32 ? n - i : 32);
}

static void test_tape(void)
{
    const float sr = 48000.0f;
    const int n = 48000 * 4;
    static tape_t t;
    static float tape_mem[TAPE_MEM_FLOATS];
    float *L = malloc(sizeof(float) * (size_t)n), *R = malloc(sizeof(float) * (size_t)n), *L2 = malloc(sizeof(float) * (size_t)n);
    #define TAPE_SINE(f, a)                                                             \
        for (int i = 0; i < n; i++)                                                     \
            L[i] = R[i] = (a) * sinf(6.2831853f * (f) * (float)i / sr)
    /* off: untouched */
    TAPE_SINE(1000.0f, 0.5f);
    memcpy(L2, L, sizeof(float) * (size_t)n);
    tape_init(&t, sr, tape_mem);
    tape_run(&t, L, R, n);
    CHECK(memcmp(L, L2, sizeof(float) * (size_t)n) == 0, "tape off changes the signal");
    /* on, everything at rest: the level is kept, the pitch too */
    tape_init(&t, sr, tape_mem);
    tape_set(&t, 1, 0.0f, 0.0f, 0.0f, 0.0f, 18000.0f, 0.55f, 0.0f);
    tape_run(&t, L, R, n);
    const float lv = 20.0f * log10f(rms(L + 24000, n - 24000) / rms(L2 + 24000, n - 24000));
    const float f0 = estimate_freq(L + 24000, n - 24000, sr);
    printf("  tape at rest: %.2f dB, %.2f Hz\n", (double)lv, (double)f0);
    CHECK(fabsf(lv) < 1.0f && fabsf(f0 - 1000.0f) < 0.5f, "tape at rest: %.2f dB, %.2f Hz", (double)lv, (double)f0);
    /* the pitch over 50 ms windows: its lowest, its highest, and how often it turns (a wow's speed) */
    #define TAPE_PITCH(lo, hi, turns)                                                   \
        do {                                                                            \
            float prev = 0.0f, slope = 0.0f;                                            \
            lo = 1e9f, hi = 0.0f, turns = 0;                                            \
            for (int i = 24000; i + 2400 <= n; i += 1200) {                             \
                const float f = estimate_freq(L + i, 2400, sr);                         \
                lo = fminf(lo, f), hi = fmaxf(hi, f);                                   \
                if (i > 24000 && (f - prev) * slope < 0.0f) turns++;                    \
                if (i > 24000 && f != prev) slope = f - prev;                           \
                prev = f;                                                               \
            }                                                                           \
        } while (0)
    float lo, hi;
    int turns;
    /* full wow: the pitch wanders by about 2 % (a third of a semitone), more than it used to (0.5 %) */
    TAPE_SINE(1000.0f, 0.5f);
    tape_init(&t, sr, tape_mem);
    tape_set(&t, 1, 1.0f, 0.0f, 0.0f, 0.0f, 18000.0f, 0.55f, 0.0f);
    tape_run(&t, L, R, n);
    TAPE_PITCH(lo, hi, turns);
    printf("  tape wow 1: %.1f .. %.1f Hz around 1000\n", (double)lo, (double)hi);
    CHECK(hi - lo > 20.0f && hi - lo < 60.0f && lo < 1000.0f && hi > 1000.0f, "tape wow: %.1f .. %.1f Hz", (double)lo, (double)hi);
    /* half wow is a quarter of it (the setting is squared: fine at the bottom) */
    const float full = hi - lo;
    TAPE_SINE(1000.0f, 0.5f);
    tape_init(&t, sr, tape_mem);
    tape_set(&t, 1, 0.5f, 0.0f, 0.0f, 0.0f, 18000.0f, 0.55f, 0.0f);
    tape_run(&t, L, R, n);
    TAPE_PITCH(lo, hi, turns);
    CHECK(hi - lo > 0.12f * full && hi - lo < 0.4f * full, "tape wow 0.5: %.1f Hz of %.1f", (double)(hi - lo), (double)full);
    /* the rate: at 3 Hz the pitch turns several times as often as at 0.55 Hz, for the same depth of pitch */
    int slow;
    TAPE_SINE(1000.0f, 0.5f);
    tape_init(&t, sr, tape_mem);
    tape_set(&t, 1, 0.7f, 0.0f, 0.0f, 0.0f, 18000.0f, 0.55f, 0.0f);
    tape_run(&t, L, R, n);
    TAPE_PITCH(lo, hi, slow);
    const float slow_dev = hi - lo;
    TAPE_SINE(1000.0f, 0.5f);
    tape_init(&t, sr, tape_mem);
    tape_set(&t, 1, 0.7f, 0.0f, 0.0f, 0.0f, 18000.0f, 3.0f, 0.0f);
    tape_run(&t, L, R, n);
    TAPE_PITCH(lo, hi, turns);
    printf("  tape rate: %d turns at 0.55 Hz, %d at 3 Hz; %.1f and %.1f Hz of pitch\n", slow, turns, (double)slow_dev, (double)(hi - lo));
    CHECK(turns > 3 * slow && hi - lo > 0.5f * slow_dev && hi - lo < 2.0f * slow_dev,
          "tape rate: %d turns vs %d, %.1f vs %.1f Hz", turns, slow, (double)(hi - lo), (double)slow_dev);
    /* sags with no wow: the pitch dips well below (about 1 to 4 %), and is back at 1000 between them */
    TAPE_SINE(1000.0f, 0.5f);
    tape_init(&t, sr, tape_mem);
    tape_set(&t, 1, 0.0f, 0.0f, 0.0f, 0.0f, 18000.0f, 0.55f, 1.0f);
    tape_run(&t, L, R, n);
    TAPE_PITCH(lo, hi, turns);
    printf("  tape sag 1: %.1f .. %.1f Hz\n", (double)lo, (double)hi);
    CHECK(lo < 990.0f && lo > 950.0f && hi < 1012.0f, "tape sag: %.1f .. %.1f Hz", (double)lo, (double)hi);
    #undef TAPE_PITCH
    /* tone at 1 kHz: an 8 kHz sine loses more than 12 dB */
    TAPE_SINE(8000.0f, 0.5f);
    tape_init(&t, sr, tape_mem);
    tape_set(&t, 1, 0.0f, 0.0f, 0.0f, 0.0f, 1000.0f, 0.55f, 0.0f);
    tape_run(&t, L, R, n);
    const float loss = 20.0f * log10f(rms(L + 24000, n - 24000) / (0.5f * 0.70710678f));
    CHECK(loss < -12.0f, "tape tone 1 kHz: 8 kHz only %.1f dB down", (double)loss);
    /* hiss alone: between -70 and -45 dBFS */
    for (int i = 0; i < n; i++)
        L[i] = R[i] = 0.0f;
    tape_init(&t, sr, tape_mem);
    tape_set(&t, 1, 0.0f, 0.0f, 0.0f, 1.0f, 18000.0f, 0.55f, 0.0f);
    tape_run(&t, L, R, n);
    const float hiss = 20.0f * log10f(rms(L + 24000, n - 24000) + 1e-12f);
    printf("  tape hiss 1: %.1f dBFS\n", (double)hiss);
    CHECK(hiss > -70.0f && hiss < -45.0f, "tape hiss: %.1f dBFS", (double)hiss);
    /* full drive on a peak of 0.25: the peak holds, the wave is squarer (more level for the same peak) */
    TAPE_SINE(200.0f, 0.25f);
    tape_init(&t, sr, tape_mem);
    tape_set(&t, 1, 0.0f, 0.0f, 1.0f, 0.0f, 18000.0f, 0.55f, 0.0f);
    tape_run(&t, L, R, n);
    const float pk = max_abs(L + 24000, n - 24000), crest = pk / rms(L + 24000, n - 24000);
    printf("  tape drive 1 on a sine at 0.25: peak %.3f, crest %.2f\n", (double)pk, (double)crest);
    CHECK(pk > 0.2f && pk < 0.3f && crest < 1.3f, "tape drive: peak %.3f, crest %.2f", (double)pk, (double)crest);
    /* everything at its top on loud noise: bounded, deterministic */
    for (int run = 0; run < 2; run++) {
        uint32_t s = dsp_seed(5u);
        for (int i = 0; i < n; i++)
            L[i] = R[i] = dsp_rand_bipolar(&s);
        tape_init(&t, sr, tape_mem);
        tape_set(&t, 1, 1.0f, 1.0f, 1.0f, 1.0f, 18000.0f, 0.1f, 1.0f);
        tape_run(&t, L, R, n);
        if (run == 0) {
            CHECK(all_finite_bounded(L, n, 1.5f), "tape at its top: max %g", (double)max_abs(L, n));
            memcpy(L2, L, sizeof(float) * (size_t)n);
        } else
            CHECK(memcmp(L, L2, sizeof(float) * (size_t)n) == 0, "tape not deterministic");
    }
    /* at 96 kHz the slowest, deepest wow stays within the line: bounded, no jump */
    {
        const float sr2 = 96000.0f;
        for (int i = 0; i < n; i++)
            L[i] = R[i] = 0.5f * sinf(6.2831853f * 1000.0f * (float)i / sr2);
        tape_init(&t, sr2, tape_mem);
        tape_set(&t, 1, 1.0f, 1.0f, 0.0f, 0.0f, 18000.0f, 0.1f, 1.0f);
        tape_run(&t, L, R, n);
        float jump = 0.0f;
        for (int i = 1; i < n; i++)
            jump = fmaxf(jump, fabsf(L[i] - L[i - 1]));
        CHECK(all_finite_bounded(L, n, 0.6f) && jump < 0.08f, "tape at 96 kHz: jump %.3f", (double)jump);
    }
    #undef TAPE_SINE
    free(L), free(R), free(L2);
}

/* level (dB) of one frequency in x: correlation with a sine and a cosine */
static float tone_db(const float *x, int n, float f, float sr)
{
    double a = 0.0, b = 0.0;
    for (int i = 0; i < n; i++) {
        const double ph = 6.283185307179586 * (double)f * (double)i / (double)sr;
        a += (double)x[i] * sin(ph), b += (double)x[i] * cos(ph);
    }
    return (float)(10.0 * log10((a * a + b * b) / ((double)n * (double)n) * 4.0 + 1e-30));
}

/* the level change (dB) of the equalizer, set by `set`, on a sine at f */
static float eq_db(void (*set)(eq_t *), float f)
{
    enum { N = 48000 };
    static float L[N], R[N];
    static eq_t e;
    eq_init(&e, 48000.0f);
    set(&e);
    for (int i = 0; i < N; i++)
        L[i] = R[i] = 0.25f * sinf(6.2831853f * f * (float)i / 48000.0f);
    for (int i = 0; i < N; i += SYNTH_BLOCK)
        eq_process(&e, L + i, R + i, SYNTH_BLOCK);
    return tone_db(L + N / 2, N / 2, f, 48000.0f) - 20.0f * log10f(0.25f);
}
static void eq_bell(eq_t *e) { eq_set_on(e, 1), eq_set_band(e, 1, 1000.0f, 12.0f, 1.0f); }
static void eq_notch(eq_t *e) { eq_set_on(e, 1), eq_set_band(e, 2, 1000.0f, -12.0f, 8.0f); }
static void eq_low(eq_t *e) { eq_set_on(e, 1), eq_set_band(e, 0, 200.0f, 6.0f, 1.0f); }
static void eq_high(eq_t *e) { eq_set_on(e, 1), eq_set_band(e, 3, 4000.0f, -9.0f, 1.0f); }
static void eq_flat(eq_t *e) { eq_set_on(e, 1); }

static void test_eq(void)
{
    /* off, and on with every band at 0 dB: the signal untouched */
    enum { N = 4800 };
    static float L[N], R[N], L2[N];
    static eq_t e;
    for (int i = 0; i < N; i++)
        L[i] = R[i] = L2[i] = sinf(0.05f * (float)i) * 0.3f;
    eq_init(&e, 48000.0f);
    for (int i = 0; i < N; i += SYNTH_BLOCK)
        eq_process(&e, L + i, R + i, SYNTH_BLOCK);
    CHECK(memcmp(L, L2, sizeof L) == 0, "eq: off, the signal changed");
    const float flat = eq_db(eq_flat, 1000.0f);
    CHECK(fabsf(flat) < 0.01f, "eq: on and flat, 1 kHz moved %.3f dB", (double)flat);

    const float b0 = eq_db(eq_bell, 1000.0f), b1 = eq_db(eq_bell, 100.0f), b2 = eq_db(eq_bell, 10000.0f);
    printf("  eq bell +12 dB at 1 kHz: %.2f dB at 1 kHz, %.2f at 100 Hz, %.2f at 10 kHz\n", (double)b0, (double)b1, (double)b2);
    CHECK(fabsf(b0 - 12.0f) < 0.3f && fabsf(b1) < 1.0f && fabsf(b2) < 1.0f, "eq bell: %.2f, %.2f, %.2f dB", (double)b0, (double)b1, (double)b2);
    const float n0 = eq_db(eq_notch, 1000.0f), n1 = eq_db(eq_notch, 1300.0f);
    CHECK(fabsf(n0 + 12.0f) < 0.3f && n1 > -4.0f, "eq narrow cut (Q 8): %.2f dB at 1 kHz, %.2f at 1.3 kHz", (double)n0, (double)n1);
    const float l0 = eq_db(eq_low, 30.0f), l1 = eq_db(eq_low, 5000.0f);
    CHECK(fabsf(l0 - 6.0f) < 0.3f && fabsf(l1) < 0.2f, "eq low shelf +6 dB at 200 Hz: %.2f at 30 Hz, %.2f at 5 kHz", (double)l0, (double)l1);
    const float h0 = eq_db(eq_high, 16000.0f), h1 = eq_db(eq_high, 300.0f);
    CHECK(fabsf(h0 + 9.0f) < 0.3f && fabsf(h1) < 0.2f, "eq high shelf -9 dB at 4 kHz: %.2f at 16 kHz, %.2f at 300 Hz", (double)h0, (double)h1);

    /* every band swept fast and hard on noise: finite, bounded, the same twice */
    static float A[2][N];
    for (int run = 0; run < 2; run++) {
        uint32_t rng = 7u;
        eq_init(&e, 48000.0f);
        eq_set_on(&e, 1);
        for (int i = 0; i < N; i += SYNTH_BLOCK) {
            const float t = (float)i / (float)N;
            for (int b = 0; b < EQ_BANDS; b++)
                eq_set_band(&e, b, 40.0f * powf(400.0f, fmodf(t * (float)(3 + b), 1.0f)), (b & 1 ? 18.0f : -18.0f) * sinf(40.0f * t), 0.3f + 11.0f * t);
            for (int j = 0; j < SYNTH_BLOCK; j++) {
                rng = rng * 1664525u + 1013904223u;
                L[i + j] = R[i + j] = ((float)(rng >> 9) / 8388608.0f - 1.0f) * 0.5f;
            }
            eq_process(&e, L + i, R + i, SYNTH_BLOCK);
        }
        memcpy(A[run], L, sizeof L);
    }
    float pk = 0.0f;
    int finite = 1;
    for (int i = 0; i < N; i++)
        finite &= isfinite(A[0][i]) != 0, pk = fmaxf(pk, fabsf(A[0][i]));
    CHECK(finite && pk < 8.0f, "eq swept: finite %d, peak %g", finite, (double)pk);
    CHECK(memcmp(A[0], A[1], sizeof A[0]) == 0, "eq: not deterministic");
}

/* the auto-pan: untouched at depth 0; at depth 1 on a mono sine, the power L^2 + R^2 the same everywhere (constant
 * power) while the sound goes from one side to the other at its rate; on the tempo's grid, the right side at its
 * fullest a quarter of the way through each cycle. The width: 1 untouched, 0 mono, 2 the side doubled. */
static void test_spatial(void)
{
    enum { N = 48000 };
    static float L[N], R[N], L2[N];
    static autopan_t a;
    for (int i = 0; i < N; i++)
        L[i] = R[i] = L2[i] = 0.3f * sinf(0.07f * (float)i);
    autopan_init(&a, 48000.0f);
    for (int i = 0; i < N; i += SYNTH_BLOCK)
        autopan_process(&a, L + i, R + i, SYNTH_BLOCK, 0.0f, 2.0f, 0, -1.0f);
    CHECK(memcmp(L, L2, sizeof L) == 0, "auto-pan at depth 0 changed the sound");

    autopan_init(&a, 48000.0f);
    for (int i = 0; i < N; i++)
        L[i] = R[i] = 0.5f;
    for (int i = 0; i < N; i += SYNTH_BLOCK)
        autopan_process(&a, L + i, R + i, SYNTH_BLOCK, 1.0f, 2.0f, 0, -1.0f);
    float pmin = 1e9f, pmax = 0.0f, lmin = 1e9f, lmax = 0.0f;
    for (int i = 0; i < N; i++) {
        const float pw = L[i] * L[i] + R[i] * R[i];
        pmin = fminf(pmin, pw), pmax = fmaxf(pmax, pw), lmin = fminf(lmin, L[i]), lmax = fmaxf(lmax, L[i]);
    }
    printf("  auto-pan depth 1: power %.4f .. %.4f, left %.3f .. %.3f\n", (double)pmin, (double)pmax, (double)lmin, (double)lmax);
    CHECK(10.0f * log10f(pmax / pmin) < 0.1f && lmin < 0.02f && lmax > 0.69f,
          "auto-pan: power %.4f .. %.4f (constant expected), left %.3f .. %.3f (0 .. 0.707 expected)", (double)pmin,
          (double)pmax, (double)lmin, (double)lmax);
    /* 2 Hz: the left at its quietest every 0.5 s */
    int at = 0;
    for (int i = 0; i < 24000; i++)
        if (L[i] < L[at])
            at = i;
    CHECK(abs(at - 6000) < 64 || abs(at - 30000) < 64, "auto-pan at 2 Hz: the left quietest at %d (6000 expected)", at);
    /* on the grid: the phase is the grid's (a quarter cycle: all right) */
    autopan_init(&a, 48000.0f);
    L[0] = R[0] = 1.0f;
    float gl[1] = {1.0f}, gr[1] = {1.0f};
    for (int k = 0; k < 3; k++)
        gl[0] = gr[0] = 1.0f, autopan_process(&a, gl, gr, 1, 1.0f, 0.0f, 0, 0.25f);
    CHECK(gl[0] < 0.01f && gr[0] > 1.40f, "auto-pan on the grid at a quarter cycle: L %.3f R %.3f (0, 1.414 expected)",
          (double)gl[0], (double)gr[0]);

    /* width */
    float l[4] = {1.0f, 0.2f, -0.5f, 0.3f}, r[4] = {0.0f, 0.4f, 0.5f, 0.3f}, l0[4], r0[4];
    memcpy(l0, l, sizeof l), memcpy(r0, r, sizeof r);
    width_process(l, r, 4, 1.0f, 1.0f);
    CHECK(memcmp(l, l0, sizeof l) == 0 && memcmp(r, r0, sizeof r) == 0, "width 1 changed the sound");
    width_process(l, r, 4, 0.0f, 0.0f);
    CHECK(fabsf(l[0] - r[0]) < 1e-7f && fabsf(l[2] - r[2]) < 1e-7f && fabsf(l[0] - 0.5f) < 1e-7f, "width 0: not mono (%g %g)",
          (double)l[0], (double)r[0]);
    memcpy(l, l0, sizeof l), memcpy(r, r0, sizeof r);
    width_process(l, r, 4, 2.0f, 2.0f);
    CHECK(fabsf((l[0] - r[0]) - 2.0f * (l0[0] - r0[0])) < 1e-6f && fabsf((l[0] + r[0]) - (l0[0] + r0[0])) < 1e-6f,
          "width 2: the side not doubled or the mid moved");
}

/* the gain the ducker applies, sample by sample, to a constant 1 over `secs`, with a key of single-sample hits every
 * `every` samples (amplitude `hit`; 0: no key, the tempo grid if grid_step > 0) */
static void duck_curve_of(duck_t *d, float *g, int len, int every, float hit, float grid_step)
{
    for (int i = 0; i < len; i += SYNTH_BLOCK) {
        float L[SYNTH_BLOCK], R[SYNTH_BLOCK], K[SYNTH_BLOCK];
        for (int k = 0; k < SYNTH_BLOCK; k++) {
            L[k] = R[k] = 1.0f;
            K[k] = (every > 0 && (i + k) % every == 0) ? hit : 0.0f;
        }
        duck_process(d, L, R, hit > 0.0f ? K : NULL, hit > 0.0f ? K : NULL, SYNTH_BLOCK,
                     grid_step > 0.0f ? (float)i * grid_step : -1.0f, grid_step);
        for (int k = 0; k < SYNTH_BLOCK && i + k < len; k++)
            g[i + k] = 20.0f * log10f(fmaxf(L[k], 1e-9f));
        CHECK(memcmp(L, R, sizeof L) == 0, "ducker: the two sides got different gains");
    }
}

/* the ducker: untouched at depth 0; on a key hit it goes down by the depth within the attack, stays for the hold,
 * comes back over the release (the curve's halfway point earlier for -1, later for 1); a key under the sensitivity
 * does nothing; a hit retriggers once the key has fallen; the tempo grid triggers on each division; deterministic. */
static void test_duck(void)
{
    static duck_t d;
    static float g[48000], g2[48000];
    duck_init(&d, 48000.0f);
    { /* off */
        float L[SYNTH_BLOCK], R[SYNTH_BLOCK], L2[SYNTH_BLOCK], K[SYNTH_BLOCK] = {1.0f};
        for (int k = 0; k < SYNTH_BLOCK; k++)
            L[k] = R[k] = L2[k] = 0.7f * sinf(0.3f * (float)k);
        duck_process(&d, L, R, K, K, SYNTH_BLOCK, -1.0f, 0.0f);
        CHECK(memcmp(L, L2, sizeof L) == 0, "ducker at depth 0 changed the sound");
    }
    /* 18 dB, attack 2 ms, hold 10 ms, release 200 ms, straight: hits every 24000 samples (0.5 s) */
    duck_set(&d, 18.0f, 0.002f, 0.010f, 0.200f, 0.0f, -30.0f);
    duck_reset(&d);
    duck_curve_of(&d, g, 48000, 24000, 0.5f, 0.0f);
    CHECK(fabsf(g[96] + 18.0f) < 0.2f, "ducker: %.2f dB at the end of the attack (-18 wanted)", (double)g[96]);
    CHECK(fabsf(g[96 + 480] + 18.0f) < 0.2f, "ducker: %.2f dB at the end of the hold (-18 wanted)", (double)g[576]);
    CHECK(fabsf(g[576 + 4800] + 9.0f) < 0.3f, "ducker: %.2f dB halfway through the release (-9 wanted)", (double)g[5376]);
    CHECK(g[576 + 9600 + 10] > -0.01f, "ducker: still %.2f dB after the release", (double)g[10186]);
    CHECK(fabsf(g[24096] + 18.0f) < 0.2f, "ducker: the second hit gives %.2f dB", (double)g[24096]);
    for (int i = 577; i < 576 + 9600; i++)
        CHECK(g[i] >= g[i - 1] - 1e-4f, "ducker: the release is not monotonic at %d", i);
    /* curve -1 is higher than straight halfway through, curve 1 lower */
    duck_set(&d, 18.0f, 0.002f, 0.010f, 0.200f, -1.0f, -30.0f);
    duck_reset(&d);
    duck_curve_of(&d, g2, 48000, 24000, 0.5f, 0.0f);
    CHECK(g2[5376] > -3.0f, "ducker curve -1: %.2f dB halfway (quick way back wanted)", (double)g2[5376]);
    duck_set(&d, 18.0f, 0.002f, 0.010f, 0.200f, 1.0f, -30.0f);
    duck_reset(&d);
    duck_curve_of(&d, g2, 48000, 24000, 0.5f, 0.0f);
    CHECK(g2[5376] < -15.0f, "ducker curve 1: %.2f dB halfway (late way back wanted)", (double)g2[5376]);
    /* a key under the sensitivity: nothing */
    duck_set(&d, 18.0f, 0.002f, 0.010f, 0.200f, 0.0f, -30.0f);
    duck_reset(&d);
    duck_curve_of(&d, g2, 24000, 6000, 0.01f, 0.0f);
    for (int i = 0; i < 24000; i++)
        CHECK(g2[i] == 0.0f, "ducker: a key at -40 dBFS triggered it (%.2f dB at %d)", (double)g2[i], i);
    /* the tempo grid: a quarter at 120 bpm is 24000 samples; triggers at each wrap after the first */
    duck_reset(&d);
    duck_curve_of(&d, g2, 48000, 0, 0.0f, 1.0f / 24000.0f);
    CHECK(fabsf(g2[24096] + 18.0f) < 0.3f, "ducker on the tempo: %.2f dB after the beat", (double)g2[24096]);
    CHECK(g2[23990] > -0.01f, "ducker on the tempo: down before the beat (%.2f dB)", (double)g2[23990]);
    /* deterministic */
    duck_reset(&d);
    duck_curve_of(&d, g, 48000, 24000, 0.5f, 0.0f);
    duck_reset(&d);
    duck_curve_of(&d, g2, 48000, 24000, 0.5f, 0.0f);
    CHECK(memcmp(g, g2, sizeof g) == 0, "ducker not deterministic");
}

/* a tone of `amp` at `hz` through the compressor for `secs`: the output peak over the last 100 ms (the reduction, in
 * dB, in *gr); key_amp >= 0 gives a key signal, a 1 kHz tone of that level, instead of the sound itself */
static float comp_tone(comp_t *c, float hz, float amp, float secs, float key_amp, float *gr)
{
    const int n = (int)(secs * 48000.0f) / SYNTH_BLOCK * SYNTH_BLOCK;
    const float w = 6.2831853f * hz / 48000.0f, wk = 6.2831853f * 1000.0f / 48000.0f;
    float pk = 0.0f;
    for (int i = 0; i < n; i += SYNTH_BLOCK) {
        float L[SYNTH_BLOCK], R[SYNTH_BLOCK], K[SYNTH_BLOCK];
        for (int k = 0; k < SYNTH_BLOCK; k++) {
            L[k] = R[k] = amp * sinf(w * (float)(i + k));
            K[k] = key_amp * sinf(wk * (float)(i + k));
        }
        comp_process(c, L, R, key_amp >= 0.0f ? K : NULL, key_amp >= 0.0f ? K : NULL, SYNTH_BLOCK);
        if (i >= n - 4800)
            for (int k = 0; k < SYNTH_BLOCK; k++)
                pk = fmaxf(pk, fabsf(L[k]));
    }
    if (gr)
        *gr = comp_reduction_db(c);
    return pk;
}

/* the compressor: untouched at mix 0; the static curve where the threshold, the ratio and the knee put it; the
 * attack and the release take the times set; the automatic release lets a peak go sooner than a long passage; the
 * key's high-pass leaves the lows out of the measure; a key signal ducks the sound; both sides get the same gain;
 * the mix blends the dry sound in; finite and deterministic. */
static void test_comp(void)
{
    static comp_t c;
    comp_init(&c, 48000.0f);
    { /* off */
        float L[SYNTH_BLOCK], R[SYNTH_BLOCK], L2[SYNTH_BLOCK];
        for (int k = 0; k < SYNTH_BLOCK; k++)
            L[k] = R[k] = L2[k] = 0.9f * sinf(0.3f * (float)k);
        comp_process(&c, L, R, NULL, NULL, SYNTH_BLOCK);
        CHECK(memcmp(L, L2, sizeof L) == 0, "compressor at mix 0 changed the sound");
    }
    /* static curve: threshold -20 dB, ratio 4, hard knee, no make-up */
    comp_set(&c, 1.0f, -20.0f, 4.0f, 0.0f, 0.005f, 0.1f, 0, 0.0f, 0, COMP_PEAK, 20.0f);
    for (int in = -40; in <= 0; in += 10) {
        const float out = 20.0f * log10f(comp_tone(&c, 1000.0f, powf(10.0f, (float)in / 20.0f), 1.5f, -1.0f, NULL));
        const float want = in < -20 ? (float)in : -20.0f + (float)(in + 20) / 4.0f;
        CHECK(fabsf(out - want) < 0.2f, "compressor 4:1 at -20 dB: %d dB in gives %.2f dB (%.2f expected)", in,
              (double)out, (double)want);
    }
    /* RMS detector: a sine's RMS is 3 dB under its peak, so the same tone is held 3 dB / (1 - 1/4) less */
    comp_set(&c, 1.0f, -20.0f, 4.0f, 0.0f, 0.005f, 0.1f, 0, 0.0f, 0, COMP_RMS, 20.0f);
    comp_reset(&c);
    {
        const float out = 20.0f * log10f(comp_tone(&c, 1000.0f, 1.0f, 1.5f, -1.0f, NULL));
        CHECK(fabsf(out - (-20.0f + 16.99f / 4.0f + 3.01f)) < 0.3f, "compressor on RMS: 0 dB in gives %.2f dB", (double)out);
    }
    /* soft knee of 12 dB: at the threshold the reduction is slope * knee / 8 = 1.125 dB; smooth below and above */
    comp_set(&c, 1.0f, -20.0f, 4.0f, 12.0f, 0.005f, 0.1f, 0, 0.0f, 0, COMP_PEAK, 20.0f);
    comp_reset(&c);
    {
        float gr;
        comp_tone(&c, 1000.0f, 0.1f, 1.5f, -1.0f, &gr);
        CHECK(fabsf(gr + 1.125f) < 0.15f, "compressor's knee: %.2f dB of reduction at the threshold (-1.125 expected)", (double)gr);
        comp_tone(&c, 1000.0f, 0.04f, 1.5f, -1.0f, &gr); /* -28 dB: below the knee */
        CHECK(gr > -0.02f, "compressor's knee: %.2f dB of reduction below it", (double)gr);
    }
    /* attack and release: a step from -40 dB to 0 dB and back; the reduction (final -15 dB) covers 63 % of the way
     * in the time set */
    comp_set(&c, 1.0f, -20.0f, 4.0f, 0.0f, 0.010f, 0.200f, 0, 0.0f, 0, COMP_PEAK, 20.0f);
    comp_reset(&c);
    comp_tone(&c, 1000.0f, 0.01f, 0.5f, -1.0f, NULL);
    {
        float att = -1.0f, rel = -1.0f, gr = 0.0f;
        for (int i = 1; i <= 100 && att < 0.0f; i++) {
            comp_tone(&c, 1000.0f, 1.0f, 0.001f, -1.0f, &gr); /* (1 ms: one block and a half, rounded down to one) */
            if (gr < -0.632f * 15.0f)
                att = (float)i * (float)SYNTH_BLOCK / 48.0f;
        }
        comp_tone(&c, 1000.0f, 1.0f, 1.0f, -1.0f, &gr);
        CHECK(fabsf(gr + 15.0f) < 0.2f, "compressor: %.2f dB of reduction on a full-scale tone (-15 expected)", (double)gr);
        for (int i = 1; i <= 1000 && rel < 0.0f; i++) {
            comp_tone(&c, 1000.0f, 0.01f, 0.001f, -1.0f, &gr);
            if (gr > -0.368f * 15.0f)
                rel = (float)i * (float)SYNTH_BLOCK / 48.0f;
        }
        printf("  compressor: attack %.1f ms (10 set), release %.0f ms (200 set, after the peak's 20 ms hold)\n",
               (double)att, (double)rel);
        CHECK(att > 8.0f && att < 13.0f, "compressor's attack: %.1f ms (10 set)", (double)att);
        CHECK(rel > 190.0f && rel < 260.0f, "compressor's release: %.0f ms (200 set)", (double)rel);
    }
    /* automatic release: 100 ms after the sound stops, a 20 ms burst has been let go further than a 3 s passage */
    {
        float after[2];
        for (int k = 0; k < 2; k++) {
            comp_set(&c, 1.0f, -20.0f, 4.0f, 0.0f, 0.002f, 0.050f, 1, 0.0f, 0, COMP_PEAK, 20.0f);
            comp_reset(&c);
            comp_tone(&c, 1000.0f, 1.0f, k ? 3.0f : 0.02f, -1.0f, NULL);
            comp_tone(&c, 1000.0f, 0.001f, 0.1f, -1.0f, &after[k]);
        }
        printf("  compressor, automatic release: 100 ms later %.1f dB after a burst, %.1f dB after a passage\n",
               (double)after[0], (double)after[1]);
        CHECK(after[0] > -4.0f && after[1] < -8.0f, "compressor's automatic release: %.1f dB after a burst, %.1f after a passage",
              (double)after[0], (double)after[1]);
    }
    /* the key's high-pass: a full-scale 40 Hz tone is held with the high-pass at 20 Hz, much less at 400 Hz */
    {
        float lo, hi;
        comp_set(&c, 1.0f, -20.0f, 4.0f, 0.0f, 0.005f, 0.1f, 0, 0.0f, 0, COMP_PEAK, 20.0f);
        comp_reset(&c);
        comp_tone(&c, 40.0f, 1.0f, 1.5f, -1.0f, &lo);
        comp_set(&c, 1.0f, -20.0f, 4.0f, 0.0f, 0.005f, 0.1f, 0, 0.0f, 0, COMP_PEAK, 400.0f);
        comp_reset(&c);
        comp_tone(&c, 40.0f, 1.0f, 1.5f, -1.0f, &hi);
        CHECK(lo < -11.0f && hi > -3.0f, "compressor's sidechain filter: %.1f dB at 20 Hz, %.1f dB at 400 Hz on a 40 Hz tone",
              (double)lo, (double)hi);
    }
    /* a key signal: a quiet sound (-30 dB, under the threshold) is turned down by a loud key, left alone by a quiet one */
    {
        comp_set(&c, 1.0f, -20.0f, 4.0f, 0.0f, 0.005f, 0.1f, 0, 0.0f, 0, COMP_PEAK, 20.0f);
        comp_reset(&c);
        const float ducked = 20.0f * log10f(comp_tone(&c, 300.0f, 0.0316f, 1.0f, 1.0f, NULL));
        comp_reset(&c);
        const float alone = 20.0f * log10f(comp_tone(&c, 300.0f, 0.0316f, 1.0f, 0.0f, NULL));
        CHECK(fabsf(ducked + 45.0f) < 0.3f && fabsf(alone + 30.0f) < 0.1f, "compressor's key: %.1f dB ducked, %.1f dB alone",
              (double)ducked, (double)alone);
    }
    /* stereo: a loud left and a quiet right get the same gain; automatic make-up: half of the 15 dB a full-scale
     * sound loses; mix 0.5: half dry, half compressed; finite, deterministic */
    {
        enum { N = 48000 };
        static float L[N], R[N], L2[N], R2[N];
        for (int pass = 0; pass < 2; pass++) {
            float *l = pass ? L2 : L, *r = pass ? R2 : R;
            for (int i = 0; i < N; i++)
                l[i] = sinf(0.1309f * (float)i), r[i] = 0.01f * sinf(0.2618f * (float)i);
            comp_set(&c, 1.0f, -20.0f, 4.0f, 0.0f, 0.005f, 0.1f, 0, 0.0f, 0, COMP_PEAK, 20.0f);
            comp_reset(&c);
            for (int i = 0; i < N; i += SYNTH_BLOCK)
                comp_process(&c, l + i, r + i, NULL, NULL, SYNTH_BLOCK);
        }
        CHECK(memcmp(L, L2, sizeof L) == 0 && memcmp(R, R2, sizeof R) == 0, "compressor: not deterministic");
        float pl = 0.0f, pr = 0.0f;
        int finite = 1;
        for (int i = 0; i < N; i++)
            finite &= isfinite(L[i]) && isfinite(R[i]);
        for (int i = N - 4800; i < N; i++)
            pl = fmaxf(pl, fabsf(L[i])), pr = fmaxf(pr, fabsf(R[i]));
        CHECK(finite, "compressor: not finite");
        CHECK(fabsf(20.0f * log10f(pl) + 15.0f) < 0.2f && fabsf(20.0f * log10f(pr) + 55.0f) < 0.3f,
              "compressor's stereo link: left %.1f dB, right %.1f dB (-15 and -55 expected)", (double)(20.0f * log10f(pl)),
              (double)(20.0f * log10f(pr)));
        comp_set(&c, 1.0f, -20.0f, 4.0f, 0.0f, 0.005f, 0.1f, 0, 0.0f, 1, COMP_PEAK, 20.0f);
        comp_reset(&c);
        const float made = 20.0f * log10f(comp_tone(&c, 1000.0f, 1.0f, 1.5f, -1.0f, NULL));
        CHECK(fabsf(made + 7.5f) < 0.2f, "compressor's automatic make-up: %.2f dB out (-7.5 expected)", (double)made);
        comp_set(&c, 0.5f, -20.0f, 4.0f, 0.0f, 0.005f, 0.1f, 0, 0.0f, 0, COMP_PEAK, 20.0f);
        comp_reset(&c);
        const float half = comp_tone(&c, 1000.0f, 1.0f, 1.5f, -1.0f, NULL);
        CHECK(fabsf(half - 0.5f * (1.0f + 0.1778f)) < 0.01f, "compressor at mix 0.5: peak %.3f (0.589 expected)", (double)half);
    }
}

/* the rotary speaker: untouched at mix 0; on a 3 kHz tone (the horn's) at fast speed, a tremolo near 6.7 Hz of
 * several dB and a Doppler vibrato; the horn reaches its fast speed within a second, the drum takes longer;
 * spread 0 is mono, 1 wide; finite and deterministic. */
static void test_rotary(void)
{
    enum { N = 48000 * 3 };
    static float L[N], R[N], L2[N], R2[N];
    static rotary_t r;
    for (int i = 0; i < N; i++)
        L[i] = R[i] = L2[i] = 0.25f * sinf(0.39269908f * (float)i); /* 3 kHz */
    rotary_init(&r, 48000.0f);
    for (int i = 0; i < N; i += SYNTH_BLOCK)
        rotary_process(&r, L + i, R + i, SYNTH_BLOCK);
    CHECK(memcmp(L, L2, sizeof L) == 0, "rotary at mix 0 changed the sound");

    /* fast from the start: the tremolo's rate and depth on the left microphone, over the last two seconds */
    for (int k = 0; k < 2; k++) {
        float *l = k ? L2 : L, *rr = k ? R2 : R;
        for (int i = 0; i < N; i++)
            l[i] = rr[i] = 0.25f * sinf(0.39269908f * (float)i);
        rotary_init(&r, 48000.0f);
        rotary_set(&r, 1.0f, ROTARY_FAST, 1.0f, 0.0f, 0.0f, 1.0f, 0.8f, 6.7f);
        for (int i = 0; i < N; i += SYNTH_BLOCK)
            rotary_process(&r, l + i, rr + i, SYNTH_BLOCK);
    }
    CHECK(memcmp(L, L2, sizeof L) == 0 && memcmp(R, R2, sizeof R) == 0, "rotary: not deterministic");
    int finite = 1;
    float pk = 0.0f;
    for (int i = 0; i < N; i++)
        finite &= isfinite(L[i]) && isfinite(R[i]), pk = fmaxf(pk, fmaxf(fabsf(L[i]), fabsf(R[i])));
    CHECK(finite && pk < 1.0f, "rotary: finite %d, peak %g", finite, (double)pk);
    /* the envelope: the RMS of each 10 ms window, and how many times it crosses its mean upwards */
    enum { W = 480 };
    float env[N / W], emin = 1e9f, emax = 0.0f, emean = 0.0f;
    const int w0 = 48000 / W, nw = N / W;
    for (int j = 0; j < nw; j++) {
        float m = 0.0f;
        for (int i = 0; i < W; i++)
            m += L[j * W + i] * L[j * W + i];
        m = sqrtf(m / (float)W);
        env[j] = m;
        if (j >= w0)
            emin = fminf(emin, m), emax = fmaxf(emax, m), emean += m / (float)(nw - w0);
    }
    int ups = 0;
    for (int j = w0 + 1; j < nw; j++)
        ups += env[j - 1] < emean && env[j] >= emean;
    const float am_db = 20.0f * log10f(emax / emin), am_hz = (float)ups / 2.0f;
    /* the vibrato: the spread of the mean period over 30 upward zero crossings (10 ms: the direct sound and the
     * reflection beat faster than that, the rotation is slower) */
    float tmin = 1e9f, tmax = 0.0f, zc[N / 16];
    int nz = 0;
    for (int i = 48000 + 1; i < N; i++)
        if (L[i - 1] < 0.0f && L[i] >= 0.0f)
            zc[nz++] = (float)(i - 1) + L[i - 1] / (L[i - 1] - L[i]);
    for (int j = 30; j < nz; j++)
        tmin = fminf(tmin, zc[j] - zc[j - 30]), tmax = fmaxf(tmax, zc[j] - zc[j - 30]);
    const float vib = 100.0f * (tmax - tmin) / (tmax + tmin);
    double lr = 0.0, ll = 0.0, rr2 = 0.0;
    for (int i = 48000; i < N; i++)
        lr += (double)L[i] * (double)R[i], ll += (double)L[i] * (double)L[i], rr2 += (double)R[i] * (double)R[i];
    const double corr = lr / sqrt(ll * rr2);
    printf("  rotary fast at 3 kHz: tremolo %.1f dB at %.1f Hz, vibrato +-%.2f %%, L/R correlation %.2f\n",
           (double)am_db, (double)am_hz, (double)vib, corr);
    CHECK(am_db > 4.0f && am_db < 20.0f, "rotary: the horn's tremolo %.1f dB (4..20 expected)", (double)am_db);
    CHECK(fabsf(am_hz - 6.7f) < 1.0f, "rotary: the tremolo at %.1f Hz (6.7 expected)", (double)am_hz);
    CHECK(vib > 0.5f && vib < 4.0f, "rotary: the Doppler vibrato +-%.2f %% (0.5..4 expected)", (double)vib);
    CHECK(corr < 0.9, "rotary at spread 1: no stereo (correlation %.2f)", corr);

    /* spread 0: one microphone place, mono */
    rotary_init(&r, 48000.0f);
    rotary_set(&r, 1.0f, ROTARY_FAST, 1.0f, 0.3f, 0.0f, 0.0f, 0.8f, 6.7f);
    for (int i = 0; i < N; i++)
        L[i] = 0.25f * sinf(0.39269908f * (float)i), R[i] = 0.1f * sinf(0.01f * (float)i);
    for (int i = 0; i < N; i += SYNTH_BLOCK)
        rotary_process(&r, L + i, R + i, SYNTH_BLOCK);
    /* (after the first block, where the mix rises from the dry stereo) */
    CHECK(memcmp(L + SYNTH_BLOCK, R + SYNTH_BLOCK, sizeof L - SYNTH_BLOCK * sizeof(float)) == 0, "rotary at spread 0: not mono");

    /* the drum turns the lows too (a piano's energy is below the crossover): on 300 Hz at fast speed, a tremolo of
     * several dB, a Doppler vibrato and the two microphones apart (it was a fixed gain: the lows came out nearly mono
     * and still) */
    {
        rotary_init(&r, 48000.0f);
        rotary_set(&r, 1.0f, ROTARY_FAST, 1.0f, 0.0f, 0.0f, 0.8f, 0.8f, 6.7f);
        for (int i = 0; i < N; i++)
            L[i] = R[i] = 0.25f * sinf(0.03926991f * (float)i); /* 300 Hz */
        for (int i = 0; i < N; i += SYNTH_BLOCK)
            rotary_process(&r, L + i, R + i, SYNTH_BLOCK);
        float emin = 1e9f, emax = 0.0f;
        for (int j = 48000 / 480; j < N / 480; j++) {
            float m = 0.0f;
            for (int i = 0; i < 480; i++)
                m += L[j * 480 + i] * L[j * 480 + i];
            emin = fminf(emin, m), emax = fmaxf(emax, m);
        }
        float zmin = 1e9f, zmax = 0.0f, last = -1.0f;
        for (int i = 48001; i < N; i++)
            if (L[i - 1] < 0.0f && L[i] >= 0.0f) {
                const float z = (float)(i - 1) + L[i - 1] / (L[i - 1] - L[i]);
                if (last >= 0.0f)
                    zmin = fminf(zmin, z - last), zmax = fmaxf(zmax, z - last);
                last = z;
            }
        double lr = 0.0, ll = 0.0, rr2 = 0.0;
        for (int i = 48000; i < N; i++)
            lr += (double)L[i] * (double)R[i], ll += (double)L[i] * (double)L[i], rr2 += (double)R[i] * (double)R[i];
        const float trem = 10.0f * log10f(emax / emin), vib = 100.0f * (zmax - zmin) / (zmax + zmin);
        const double corr = lr / sqrt(ll * rr2);
        printf("  rotary fast at 300 Hz (the drum): tremolo %.1f dB, vibrato +-%.2f %%, L/R correlation %.2f\n",
               (double)trem, (double)vib, corr);
        CHECK(trem > 4.0f && vib > 0.5f && corr < 0.8, "rotary: the drum leaves the lows still (tremolo %.1f dB, vibrato "
              "%.2f %%, correlation %.2f)", (double)trem, (double)vib, corr);
    }

    /* a partial mix does not dip: on 800 Hz (the crossover, where the cabinet's phase turns most), the level at mix
     * 0.5 within 1.5 dB of mix 0's and mix 1's */
    float lev[3];
    for (int k = 0; k < 3; k++) {
        rotary_init(&r, 48000.0f);
        rotary_set(&r, 0.5f * (float)k, ROTARY_SLOW, 1.0f, 0.0f, 0.0f, 0.8f, 0.8f, 6.7f);
        double e = 0.0;
        for (int i = 0; i < N; i++)
            L[i] = R[i] = 0.25f * sinf(0.10471976f * (float)i);
        for (int i = 0; i < N; i += SYNTH_BLOCK)
            rotary_process(&r, L + i, R + i, SYNTH_BLOCK);
        for (int i = 48000; i < N; i++)
            e += (double)L[i] * (double)L[i] + (double)R[i] * (double)R[i];
        lev[k] = 10.0f * log10f((float)(e / (double)(N - 48000)));
    }
    printf("  rotary at 800 Hz: level %.1f / %.1f / %.1f dB at mix 0 / 0.5 / 1\n", (double)lev[0], (double)lev[1], (double)lev[2]);
    CHECK(lev[1] > fminf(lev[0], lev[2]) - 1.5f, "rotary: mix 0.5 dips (%.1f dB against %.1f and %.1f)", (double)lev[1],
          (double)lev[0], (double)lev[2]);

    /* the amplifier switched on mid-note: no click (it fades in from the signal itself, while what goes through it
     * comes 23 samples late): the largest second difference around the switch stays near the steady driven one's */
    {
        rotary_init(&r, 48000.0f);
        rotary_set(&r, 1.0f, ROTARY_STOP, 1.0f, 0.0f, 0.0f, 0.8f, 0.8f, 6.7f);
        float at = 0.0f, after = 0.0f, p1 = 0.0f, p2 = 0.0f;
        for (int b = 0; b < 1000; b++) {
            float l[SYNTH_BLOCK], rr[SYNTH_BLOCK];
            for (int i = 0; i < SYNTH_BLOCK; i++)
                l[i] = rr[i] = 0.3f * sinf(0.02617994f * (float)(b * SYNTH_BLOCK + i)); /* 200 Hz */
            if (b == 600)
                rotary_set(&r, 1.0f, ROTARY_STOP, 1.0f, 0.5f, 0.0f, 0.8f, 0.8f, 6.7f);
            rotary_process(&r, l, rr, SYNTH_BLOCK);
            for (int i = 0; i < SYNTH_BLOCK; i++) {
                const float d2 = fabsf(l[i] - 2.0f * p1 + p2);
                p2 = p1, p1 = l[i];
                if (b >= 600 && b < 620)
                    at = fmaxf(at, d2);
                else if (b >= 700 && b < 800)
                    after = fmaxf(after, d2);
            }
        }
        printf("  rotary drive switched on: largest second difference %.4f (driven, steady: %.4f)\n", (double)at,
               (double)after);
        CHECK(at < 1.5f * after, "rotary: switching the drive on clicks (%.4f against %.4f)", (double)at, (double)after);
    }

    /* the inertia: slow, then fast for a second */
    rotary_init(&r, 48000.0f);
    rotary_set(&r, 1.0f, ROTARY_SLOW, 1.0f, 0.0f, 0.0f, 0.8f, 0.8f, 6.7f);
    for (int i = 0; i < 48000; i += SYNTH_BLOCK)
        rotary_process(&r, L + i, R + i, SYNTH_BLOCK);
    rotary_set(&r, 1.0f, ROTARY_FAST, 1.0f, 0.0f, 0.0f, 0.8f, 0.8f, 6.7f);
    for (int i = 0; i < 48000; i += SYNTH_BLOCK)
        rotary_process(&r, L + i, R + i, SYNTH_BLOCK);
    printf("  rotary slow -> fast after 1 s: horn %.2f Hz, drum %.2f Hz\n", (double)r.f[1], (double)r.f[0]);
    /* the speeds are settings: a fast speed of 4 Hz is reached (the drum at the cabinet's ratio, 4 x 5.7 / 6.7) */
    {
        static rotary_t q;
        rotary_init(&q, 48000.0f);
        rotary_set(&q, 1.0f, ROTARY_FAST, 1.0f, 0.0f, 0.0f, 0.8f, 0.8f, 4.0f);
        float l[SYNTH_BLOCK] = {0}, rr[SYNTH_BLOCK] = {0};
        for (int b = 0; b < 48000 * 10 / SYNTH_BLOCK; b++)
            rotary_process(&q, l, rr, SYNTH_BLOCK);
        CHECK(fabsf(q.f[1] - 4.0f) < 0.01f && fabsf(q.f[0] - 4.0f * 5.7f / 6.7f) < 0.01f,
              "rotary fast speed set to 4 Hz: horn %.3f Hz, drum %.3f Hz", (double)q.f[1], (double)q.f[0]);
    }
    CHECK(r.f[1] > 6.3f && r.f[0] > 2.0f && r.f[0] < 4.5f,
          "rotary: after 1 s the horn at %.2f Hz (> 6.3), the drum at %.2f Hz (2..4.5)", (double)r.f[1], (double)r.f[0]);
}

/* the output filter: set before anything is rendered it is on at once; switched on, to another mode or off while a
 * sine plays, it fades (no click: the largest second difference stays within a few times the sine's own, where a
 * hard switch gave 400 times it) */
static void test_outfilter(void)
{
    static busfx_filter_t f;
    busfx_filter_init(&f, 48000.0f);
    busfx_filter_set(&f, 1, 300.0f, 0.707f);
    float l[SYNTH_BLOCK], r[SYNTH_BLOCK];
    for (int b = 0; b < 200; b++) { /* DC through a low-pass: 1 */
        for (int i = 0; i < SYNTH_BLOCK; i++)
            l[i] = r[i] = 1.0f;
        busfx_filter_process(&f, l, r, SYNTH_BLOCK);
    }
    CHECK(f.mix == 1.0f && fabsf(l[SYNTH_BLOCK - 1] - 1.0f) < 1e-3f, "output filter set at init: not on at once");

    busfx_filter_init(&f, 48000.0f);
    float worst = 0.0f, steady = 0.0f, p1 = 0.0f, p2 = 0.0f;
    static const int modes[4] = {1, 2, 3, 0};
    for (int b = 0; b < 1500; b++) {
        for (int i = 0; i < SYNTH_BLOCK; i++)
            l[i] = r[i] = 0.3f * sinf(0.05235988f * (float)(b * SYNTH_BLOCK + i)); /* 400 Hz */
        if (b % 300 == 299 && b / 300 < 4)
            busfx_filter_set(&f, modes[b / 300], 400.0f, 0.707f);
        busfx_filter_process(&f, l, r, SYNTH_BLOCK);
        for (int i = 0; i < SYNTH_BLOCK; i++) {
            const float d2 = fabsf(l[i] - 2.0f * p1 + p2);
            p2 = p1, p1 = l[i];
            if (b > 2 && b < 299)
                steady = fmaxf(steady, d2);
            else if (b > 2)
                worst = fmaxf(worst, d2);
        }
    }
    printf("  output filter switched lp, hp, bp, off on a sine: largest second difference %.4f (the sine: %.4f)\n",
           (double)worst, (double)steady);
    CHECK(worst < 5.0f * steady, "output filter: switching clicks (%.4f against %.4f)", (double)worst, (double)steady);
}

static void test_shimmer(void)
{
    const float sr = 48000.0f;
    const int n = 48000 * 6;
    static rack_t f;
    static float mem[320000];
    float *L = malloc(sizeof(float) * (size_t)n), *R = malloc(sizeof(float) * (size_t)n);
    float oct[2];
    for (int k = 0; k < 2; k++) {
        rack_init(&f, sr, mem, 320000, 2.0f, 1.5f);
        rack_set_param(&f, RACK_P_REVERB_MIX, 1.0f);
        rack_set_param(&f, RACK_P_REVERB_DECAY, 0.93f);
        rack_set_param(&f, RACK_P_REVERB_DAMPING, 1.0f);
        rack_set_param(&f, RACK_P_REVERB_SHIMMER, k ? 0.8f : 0.0f);
        for (int i = 0; i < n; i++) /* a second of a pure 330 Hz, then its tail */
            L[i] = R[i] = i < 48000 ? 0.3f * sinf(6.2831853f * 330.0f * (float)i / sr) : 0.0f;
        for (int i = 0; i < n; i += 32) {
            rack_process(&f, L + i, R + i, 32);
        }
        oct[k] = tone_db(L + 96000, 96000, 660.0f, sr) - tone_db(L + 96000, 96000, 330.0f, sr);
        printf("  shimmer %d: max %.2f\n", k, (double)max_abs(L, n));
        CHECK(all_finite_bounded(L, n, 4.0f), "shimmer %d: max %g", k, (double)max_abs(L, n));
    }
    printf("  shimmer: octave against the tone in the tail %.1f dB without, %.1f dB with\n", (double)oct[0], (double)oct[1]);
    CHECK(oct[1] > oct[0] + 20.0f && oct[1] > -25.0f, "shimmer adds no octave: %.1f dB -> %.1f dB", (double)oct[0], (double)oct[1]);
    /* the worst case: full amount, endless decay, loud noise for 20 s. The loop is bounded by its tanh, so the
     * shimmer can add at most what a full-scale input would: the level stays within 3x the reverb's own */
    float worst[2] = {0.0f, 0.0f};
    int finite = 1;
    for (int k = 0; k < 2; k++) {
        rack_init(&f, sr, mem, 320000, 2.0f, 1.5f);
        rack_set_param(&f, RACK_P_REVERB_MIX, 1.0f);
        rack_set_param(&f, RACK_P_REVERB_DECAY, 1.0f);
        rack_set_param(&f, RACK_P_REVERB_SHIMMER, k ? 1.0f : 0.0f);
        uint32_t s = dsp_seed(3u);
        for (int b = 0; b < 30000; b++) {
            float l[32], r[32];
            for (int i = 0; i < 32; i++)
                l[i] = r[i] = 0.5f * dsp_rand_bipolar(&s);
            rack_process(&f, l, r, 32);
            finite &= all_finite_bounded(l, 32, 1e6f);
            worst[k] = fmaxf(worst[k], max_abs(l, 32));
        }
    }
    printf("  endless decay, noise for 20 s: max %.1f without shimmer, %.1f with\n", (double)worst[0], (double)worst[1]);
    CHECK(finite && worst[1] < 3.0f * worst[0], "shimmer runs away: max %g against %g", (double)worst[1], (double)worst[0]);
    free(L), free(R);
}

/* The rack's gain: +6 dB doubles the level, -12 dB quarters it; at 0 dB the output is the same to the bit. */
static float gain_rms(float db, float *L, float *R, int n)
{
    synth_t *s = synth_default();
    synth_init(s, 48000.0f);
    synth_set_engine(s, SYNTH_ENGINE_VA);
    synth_set_param(s, SYNTH_PARAM_GAIN_DB, (db + 24.0f) / 48.0f);
    const uint8_t on[3] = {0x90, 57, 100};
    synth_midi(s, on, 3, 0);
    for (int i = 0; i < n; i += 64)
        synth_render(s, L + i, R + i, n - i < 64 ? n - i : 64);
    return rms(L + n / 2, n / 2);
}

/* at 96 kHz the delay keeps its full time: an echo set to 1.5 s comes 1.5 s after the note (the effect memory was
 * sized for 48 kHz: at 96 kHz the delay stopped at 0.57 s) */
static void test_delay_96k(void)
{
    enum { N96 = 96000 * 2 };
    static float l[N96], r[N96];
    synth_t *s = synth_default();
    synth_init(s, 96000.0f);
    synth_set_engine(s, SYNTH_ENGINE_MICRO);
    synth_set_param(s, MICRO_P_DECAY, param_to_norm(&micro_params[MICRO_P_DECAY], 0.02f));
    const param_desc_t *t = synth_global_param(SYNTH_PARAM_DELAY_TIME - SYNTH_PARAM_GLOBAL);
    synth_set_param(s, SYNTH_PARAM_DELAY_TIME, param_to_norm(t, 1.5f));
    synth_set_param(s, SYNTH_PARAM_DELAY_FEEDBACK, 0.0f);
    synth_set_param(s, SYNTH_PARAM_DELAY_MIX, 1.0f);
    const uint8_t on[3] = {0x90, 69, 127}, off[3] = {0x80, 69, 0};
    synth_midi(s, on, 3, 0);
    for (int i = 0; i < N96; i += 64) {
        if (i == 9600)
            synth_midi(s, off, 3, 0);
        synth_render(s, l + i, r + i, 64);
    }
    const float note = max_abs(l, 9600), echo = max_abs(l + 96000 * 3 / 2 - 2000, 20000), between = max_abs(l + 48000, 48000);
    printf("  delay 1.5 s at 96 kHz: note %.4f, between %.5f, echo %.4f\n", (double)note, (double)between, (double)echo);
    CHECK(echo > 0.2f * note && between < 0.05f * note, "delay at 96 kHz: no echo at 1.5 s (%.4f, note %.4f, between %.5f)",
          (double)echo, (double)note, (double)between);
}

static void test_gain(void)
{
    const int n = 24000;
    static float L[24000], R[24000], L0[24000], R0[24000];
    const float r0 = gain_rms(0.0f, L0, R0, n);
    synth_t *s = synth_default();
    synth_init(s, 48000.0f);
    synth_set_engine(s, SYNTH_ENGINE_VA);
    const uint8_t on[3] = {0x90, 57, 100};
    synth_midi(s, on, 3, 0);
    for (int i = 0; i < n; i += 64)
        synth_render(s, L + i, R + i, n - i < 64 ? n - i : 64);
    CHECK(!memcmp(L, L0, sizeof L), "gain at 0 dB changes the sound");
    const float up = gain_rms(6.0f, L, R, n) / r0, down = gain_rms(-12.0f, L, R, n) / r0;
    CHECK(fabsf(up - 1.995f) < 0.05f, "gain +6 dB: x%.3f (x1.995 expected)", (double)up);
    CHECK(fabsf(down - 0.251f) < 0.01f, "gain -12 dB: x%.3f (x0.251 expected)", (double)down);
    CHECK(all_finite_bounded(L, n, 1.0f), "gain: NaN or > 0 dBFS");

    /* moved to +6 dB and back to 0 dB, it lands on unity exactly and leaves the sound alone again */
    static rack_t f;
    rack_init(&f, 48000.0f, NULL, 0, 0.0f, 0.0f);
    float l[SYNTH_BLOCK] = {0}, r[SYNTH_BLOCK] = {0};
    rack_set_param(&f, RACK_P_GAIN, 30.0f / 48.0f);
    for (int b = 0; b < 300; b++)
        rack_process(&f, l, r, SYNTH_BLOCK);
    rack_set_param(&f, RACK_P_GAIN, 24.0f / 48.0f);
    for (int b = 0; b < 300; b++)
        rack_process(&f, l, r, SYNTH_BLOCK);
    CHECK(f.gain_prev == 1.0f, "gain back at 0 dB: still %.9f, not unity", (double)f.gain_prev);
}


/* The reverb's types: each bounded and deterministic; the same decay rings shorter in a room than on the plate, and
 * longer in a hall; the spring echoes on its loop and chirps (its highs arrive before its lows: dispersion); the low
 * cut keeps a 50 Hz tone out; width 0 makes the tail mono; a larger size rings longer. */
static float type_t60(int type, float size, float decay, float *L, float *R, int n, float lowcut, float width)
{
    const float sr = 48000.0f;
    static reverb_t r;
    float *mem = malloc(sizeof(float) * reverb_mem_floats(sr, 2.0f));
    reverb_init_max(&r, sr, 1.5f, 2.0f, mem);
    reverb_set(&r, decay, 8000.0f, 0.0f);
    reverb_set_type(&r, type, size);
    reverb_set_tone(&r, lowcut, width);
    float *in = calloc((size_t)n, sizeof(float));
    in[0] = 1.0f;
    for (int i = 0; i < n; i += 32)
        reverb_process(&r, in + i, L + i, R + i, 32);
    free(in);
    free(mem);
    const int w = (int)(0.01f * sr);
    float emax = 0.0f, t60 = -1.0f;
    for (int i = 0; i + w <= n; i += w)
        emax = fmaxf(emax, rms(L + i, w));
    for (int i = 0; i + w <= n; i += w)
        if (rms(L + i, w) > emax * 0.001f)
            t60 = (float)(i + w) / sr;
    return t60;
}

/* the concert hall: its first reflection 10-40 ms after the sound (none sooner: the seats absorb the grazing one),
 * its reverberation time at 1 kHz as set (+-15 %), longer in the bass and shorter in the treble, clarity C80 within
 * +-4 dB of 0 (a concert hall's), its two channels uncorrelated; leaving it for the plate and back starts clean */
static float band_t30(const float *x, int n, float fc)
{
    /* a band around fc (two one-pole low-passes' difference), its decay from -5 to -25 dB, times 3 */
    const float sr = 48000.0f, a = 1.0f - expf(-6.2831853f * fc * 1.41f / sr), b = 1.0f - expf(-6.2831853f * fc / 1.41f / sr);
    float l1 = 0.0f, l2 = 0.0f;
    double *e = malloc(sizeof(double) * (size_t)n);
    for (int i = 0; i < n; i++) {
        l1 += (x[i] - l1) * a, l2 += (x[i] - l2) * b;
        const double y = (double)(l1 - l2);
        e[i] = y * y;
    }
    for (int i = n - 2; i >= 0; i--)
        e[i] += e[i + 1];
    int i5 = 0, i25 = 0;
    while (i5 < n && e[i5] > e[0] * 0.316) /* -5 dB */
        i5++;
    while (i25 < n && e[i25] > e[0] * 0.00316) /* -25 dB */
        i25++;
    free(e);
    return 3.0f * (float)(i25 - i5) / sr;
}

static void test_reverb_concert(void)
{
    const float sr = 48000.0f, decay = 0.65f;
    const int n = 48000 * 8;
    float *L = malloc(sizeof(float) * (size_t)n), *R = malloc(sizeof(float) * (size_t)n), *M = malloc(sizeof(float) * (size_t)n);
    static reverb_t r;
    float *mem = malloc(sizeof(float) * reverb_mem_floats(sr, 2.0f));
    reverb_init_max(&r, sr, 1.5f, 2.0f, mem);
    reverb_set(&r, decay, 4000.0f, 0.0f);
    reverb_set_type(&r, REVERB_CONCERT, 0.5f);
    float *in = calloc((size_t)n, sizeof(float));
    in[0] = 1.0f;
    for (int i = 0; i < n; i += 32)
        reverb_process(&r, in + i, L + i, R + i, 32);
    CHECK(all_finite_bounded(L, n, 1.0f) && all_finite_bounded(R, n, 1.0f), "concert: NaN or |y| > 1");
    int first = 0;
    while (first < n && fabsf(L[first]) + fabsf(R[first]) < 1e-6f)
        first++;
    double early = 0.0, late = 0.0, lr = 0.0, ll = 0.0, rr = 0.0;
    for (int i = 0; i < n; i++) {
        M[i] = 0.5f * (L[i] + R[i]);
        const double e = (double)M[i] * (double)M[i];
        if (i < (int)(0.08f * sr))
            early += e;
        else
            late += e;
        lr += (double)L[i] * (double)R[i], ll += (double)L[i] * (double)L[i], rr += (double)R[i] * (double)R[i];
    }
    const float c80 = (float)(10.0 * log10(early / late)), corr = (float)(lr / sqrt(ll * rr));
    const float rt_set = 0.9f * powf(1.0f - decay, -0.85f);
    const float t125 = band_t30(M, n, 125.0f), t1k = band_t30(M, n, 1000.0f), t4k = band_t30(M, n, 4000.0f);
    printf("  concert: first reflection %.1f ms, T30 %.2f / %.2f / %.2f s at 125 Hz / 1 kHz / 4 kHz (set %.2f s), C80 %.1f dB, "
           "L/R correlation %.2f\n", (double)(1000.0f * (float)first / sr), (double)t125, (double)t1k, (double)t4k,
           (double)rt_set, (double)c80, (double)corr);
    CHECK(first > (int)(0.010f * sr) && first < (int)(0.040f * sr), "concert: first reflection at %d samples", first);
    CHECK(fabsf(t1k - rt_set) < 0.15f * rt_set, "concert: T30 %.2f s at 1 kHz, set %.2f s", (double)t1k, (double)rt_set);
    CHECK(t125 > t1k && t4k < 0.8f * t1k, "concert: no warmth (%.2f / %.2f / %.2f s)", (double)t125, (double)t1k, (double)t4k);
    CHECK(fabsf(c80) < 4.0f, "concert: C80 %.1f dB", (double)c80);
    CHECK(fabsf(corr) < 0.4f, "concert: L/R correlation %.2f", (double)corr);
    /* to the plate and back, in the middle of the tail: no burst from the other's state in the shared memory */
    for (int i = 0; i < n; i++)
        in[i] = i < 4800 ? 0.3f * sinf(0.05f * (float)i) : 0.0f;
    reverb_reset(&r);
    reverb_set_type(&r, REVERB_CONCERT, 0.5f);
    for (int i = 0; i < 9600; i += 32)
        reverb_process(&r, in + i, L + i, R + i, 32);
    reverb_set_type(&r, REVERB_PLATE, 0.5f);
    for (int i = 9600; i < 19200; i += 32)
        reverb_process(&r, in + i, L + i, R + i, 32);
    reverb_set_type(&r, REVERB_CONCERT, 0.5f);
    for (int i = 19200; i < 28800; i += 32)
        reverb_process(&r, in + i, L + i, R + i, 32);
    float after = 0.0f;
    for (int i = 9600; i < 28800; i++)
        after = fmaxf(after, fabsf(L[i]) + fabsf(R[i]));
    CHECK(after < 1e-6f, "concert: switching types leaves %.3g", (double)after);
    free(in), free(mem), free(L), free(R), free(M);
}

static void test_reverb_types(void)
{
    const float sr = 48000.0f;
    const int n = 48000 * 10;
    float *L = malloc(sizeof(float) * (size_t)n), *R = malloc(sizeof(float) * (size_t)n), *L2 = malloc(sizeof(float) * (size_t)n);
    float t[REVERB_TYPES];
    static const char *names[] = {"plate", "room", "hall", "spring", "concert"};
    for (int k = 0; k < REVERB_TYPES; k++) {
        t[k] = type_t60(k, 0.5f, 0.7f, L, R, n, 20.0f, 1.0f);
        CHECK(all_finite_bounded(L, n, 2.0f) && all_finite_bounded(R, n, 2.0f), "reverb %s: NaN or |y| > 2", names[k]);
        type_t60(k, 0.5f, 0.7f, L2, R, n, 20.0f, 1.0f);
        CHECK(memcmp(L, L2, sizeof(float) * (size_t)n) == 0, "reverb %s not deterministic", names[k]);
        CHECK(t[k] > 0.1f && t[k] < 9.0f, "reverb %s: T60 %.2f s", names[k], (double)t[k]);
    }
    printf("  reverb T60 at decay 0.7: plate %.2f s, room %.2f s, hall %.2f s, spring %.2f s, concert %.2f s\n",
           (double)t[0], (double)t[1], (double)t[2], (double)t[3], (double)t[4]);
    CHECK(t[REVERB_ROOM] < 0.7f * t[REVERB_PLATE] && t[REVERB_HALL] > 1.15f * t[REVERB_PLATE],
          "room < plate < hall expected");
    /* size: twice as big rings longer */
    const float big = type_t60(REVERB_PLATE, 1.0f, 0.7f, L, R, n, 20.0f, 1.0f);
    CHECK(big > 1.2f * t[REVERB_PLATE], "plate size 1: T60 %.2f s (plate %.2f s)", (double)big, (double)t[REVERB_PLATE]);
    /* width 0: mono */
    type_t60(REVERB_HALL, 0.5f, 0.7f, L, R, n, 20.0f, 0.0f);
    int mono = 1;
    for (int i = 0; i < n; i++)
        mono &= L[i] == R[i]; /* == rather than memcmp: +0 and -0 are the same */
    CHECK(mono, "width 0: the tail is not mono");

    /* the spring's first echo (after its 37 ms loop): highs first, then lows */
    type_t60(REVERB_SPRING, 0.5f, 0.3f, L, R, n, 20.0f, 1.0f);
    {
        const int a = (int)(0.030f * sr), b = (int)(0.080f * sr);
        float lp = 0.0f, hp_c = 0.0f, hp_e = 0.0f, lp_c = 0.0f, lp_e = 0.0f, prev = 0.0f;
        for (int i = 0; i < b; i++) {
            lp += (L[i] - lp) * 0.02f; /* ~150 Hz */
            const float hp = L[i] - prev; /* a first difference: the highs */
            prev = L[i];
            if (i < a)
                continue;
            hp_c += hp * hp * (float)i, hp_e += hp * hp;
            lp_c += lp * lp * (float)i, lp_e += lp * lp;
        }
        const float th = hp_c / (hp_e + 1e-30f) / sr * 1000.0f, tl = lp_c / (lp_e + 1e-30f) / sr * 1000.0f;
        printf("  spring: first echo, highs at %.1f ms, lows at %.1f ms\n", (double)th, (double)tl);
        CHECK(th > 37.0f && tl > th + 1.0f, "spring: no dispersion (highs %.1f ms, lows %.1f ms)", (double)th, (double)tl);
    }
    /* low cut: a 50 Hz tone into the reverb, with the cut at 20 Hz (off) and 600 Hz */
    float lvl[2];
    for (int c = 0; c < 2; c++) {
        static reverb_t r;
        float *mem = malloc(sizeof(float) * reverb_mem_floats(sr, 2.0f));
        reverb_init_max(&r, sr, 1.5f, 2.0f, mem);
        reverb_set(&r, 0.6f, 8000.0f, 0.0f);
        reverb_set_tone(&r, c ? 600.0f : 20.0f, 1.0f);
        for (int i = 0; i < 48000 * 2; i += 32) {
            float in[32];
            for (int j = 0; j < 32; j++)
                in[j] = 0.5f * sinf(6.2831853f * 50.0f * (float)(i + j) / sr);
            reverb_process(&r, in, L + i, R + i, 32);
        }
        lvl[c] = rms(L + 48000, 48000);
        free(mem);
    }
    printf("  reverb low cut 600 Hz on 50 Hz: %.1f dB\n", (double)(20.0f * log10f(lvl[1] / lvl[0])));
    CHECK(lvl[1] < 0.2f * lvl[0], "low cut lets 50 Hz through");
    free(L);
    free(R);
    free(L2);
}

/* the tape's dry / wet: at 0 the sound is the dry one (once the first block's ramp has left the master's DC blocker),
 * halfway it is between */
static void tape_mix_render(float tape_on, float mix, float *L, float *R, int n)
{
    synth_t *s = synth_default();
    synth_init(s, 48000.0f);
    synth_set_engine(s, SYNTH_ENGINE_VA);
    synth_set_param(s, SYNTH_PARAM_TAPE, tape_on);
    synth_set_param(s, SYNTH_PARAM_TAPE_DRIVE, 1.0f);
    synth_set_param(s, SYNTH_PARAM_TAPE_MIX, mix);
    const uint8_t on[3] = {0x90, 57, 100};
    synth_midi(s, on, 3, 0);
    for (int i = 0; i < n; i += 64)
        synth_render(s, L + i, R + i, n - i < 64 ? n - i : 64);
}

static void test_tape_mix(void)
{
    const int n = 24000;
    static float dry[24000], wet[24000], half[24000], zero[24000], R[24000];
    tape_mix_render(0.0f, 1.0f, dry, R, n);
    tape_mix_render(1.0f, 1.0f, wet, R, n);
    tape_mix_render(1.0f, 0.5f, half, R, n);
    tape_mix_render(1.0f, 0.0f, zero, R, n);
    float e0 = 0.0f, e_wet = 0.0f, e_half = 0.0f;
    for (int i = 4800; i < n; i++) {
        e0 = fmaxf(e0, fabsf(zero[i] - dry[i]));
        e_wet += (wet[i] - dry[i]) * (wet[i] - dry[i]);
        e_half += (half[i] - dry[i]) * (half[i] - dry[i]);
    }
    CHECK(e0 < 1e-5f, "tape mix 0: %.2g away from the dry sound", (double)e0);
    CHECK(e_wet > 0.0f && fabsf(e_half / e_wet - 0.25f) < 0.02f, "tape mix 0.5: %.3f of the wet difference's energy (0.25 expected)",
          (double)(e_half / e_wet));
}

/* the distortion of the rack: off at its default (dry / wet 0), on it adds harmonics to a sine (the 3rd), each shape
 * its own, bounded */
static float harm_db(const float *x, int n, float f, float sr)
{
    double re = 0, im = 0;
    for (int i = 0; i < n; i++) {
        const double w = 6.283185307 * (double)f * (double)i / (double)sr;
        re += (double)x[i] * cos(w);
        im += (double)x[i] * sin(w);
    }
    return (float)(10.0 * log10((re * re + im * im) / ((double)n * n) + 1e-30));
}

static void test_drive(void)
{
    const float sr = 48000.0f, f0 = 375.0f; /* 375 Hz: whole cycles in 128 samples */
    const int n = 48000;
    float *L = malloc(sizeof(float) * (size_t)n), *R = malloc(sizeof(float) * (size_t)n);
    static rack_t f;
    float h3[5];
    for (int mode = -1; mode < 4; mode++) {
        rack_init(&f, sr, NULL, 0, 0.0f, 0.0f);
        if (mode >= 0) {
            rack_set_param(&f, RACK_P_DRIVE_MODE, param_to_norm(&rack_params[RACK_P_DRIVE_MODE], (float)mode));
            rack_set_param(&f, RACK_P_DRIVE_AMOUNT, param_to_norm(&rack_params[RACK_P_DRIVE_AMOUNT], 18.0f));
            rack_set_param(&f, RACK_P_DRIVE_TONE, param_to_norm(&rack_params[RACK_P_DRIVE_TONE], 20000.0f));
            rack_set_param(&f, RACK_P_DRIVE_MIX, 1.0f);
        }
        for (int i = 0; i < n; i++)
            L[i] = R[i] = 0.5f * sinf(6.2831853f * f0 * (float)i / sr);
        for (int i = 0; i < n; i += 32)
            rack_process(&f, L + i, R + i, 32);
        CHECK(all_finite_bounded(L, n, 2.0f), "drive mode %d: NaN or |y| > 2", mode);
        const int a = 4800, m = 38400;
        h3[mode + 1] = harm_db(L + a, m, 3.0f * f0, sr) - harm_db(L + a, m, f0, sr);
    }
    printf("  drive 3rd harmonic re the fundamental: off %.0f dB, soft %.0f, tube %.0f, hard %.0f, fold %.0f\n", (double)h3[0],
           (double)h3[1], (double)h3[2], (double)h3[3], (double)h3[4]);
    CHECK(h3[0] < -100.0f, "drive off: a 3rd harmonic at %.0f dB", (double)h3[0]);
    for (int k = 1; k < 5; k++)
        CHECK(h3[k] > -40.0f, "drive mode %d: 3rd harmonic only %.0f dB", k - 1, (double)h3[k]);
    free(L);
    free(R);
}

void suite_fx(void)
{
    test_reverb_types();
    test_reverb_concert();
    test_drive();
    test_tape_mix();
    test_rack();
    test_gain();
    test_delay_96k();
    test_tape();
    test_shimmer();
    test_eq();
    test_spatial();
    test_rotary();
    test_comp();
    test_duck();
    test_outfilter();
    test_modfx();
    test_dist();
    test_delay();
    test_chorus();
    test_freeze();

    const float sr = 48000.0f;
    const int n = 48000 * 12;
    float *L = malloc(sizeof(float) * (size_t)n), *R = malloc(sizeof(float) * (size_t)n);
    float *L2 = malloc(sizeof(float) * (size_t)n), *R2 = malloc(sizeof(float) * (size_t)n);

    const float t_short = impulse(sr, 0.5f, L, R, n);
    CHECK(all_finite_bounded(L, n, 1.0f) && all_finite_bounded(R, n, 1.0f), "reverb: NaN or |y| > 1");
    const float t_long = impulse(sr, 0.9f, L, R, n);
    printf("  reverb decay 0.5 -> T60 %.2f s, decay 0.9 -> T60 %.2f s\n", (double)t_short, (double)t_long);
    CHECK(t_short > 0.3f && t_short < 4.0f, "decay 0.5: T60 %.2f s", (double)t_short);
    CHECK(t_long > 2.0f * t_short, "decay 0.9 not much longer (%.2f s)", (double)t_long);
    CHECK(t_long < 11.5f, "decay 0.9 never dies out");

    /* stereo: decorrelated outputs */
    {
        double sl = 0, sr2 = 0, slr = 0;
        for (int i = 4800; i < 4800 * 10; i++) {
            sl += (double)L[i] * (double)L[i];
            sr2 += (double)R[i] * (double)R[i];
            slr += (double)L[i] * (double)R[i];
        }
        const double c = slr / sqrt(sl * sr2 + 1e-30);
        CHECK(fabs(c) < 0.5, "reverb L/R correlation %.2f", c);
    }

    /* deterministic */
    impulse(sr, 0.9f, L2, R2, n);
    CHECK(memcmp(L, L2, sizeof(float) * (size_t)n) == 0, "reverb not deterministic");

    /* other rates, full-scale noise input with max decay: still bounded */
    static const float rates[] = {44100.0f, 96000.0f};
    for (int k = 0; k < 2; k++) {
        reverb_t r;
        float *mem = malloc(sizeof(float) * reverb_mem_floats(rates[k], 2.0f));
        reverb_init(&r, rates[k], 2.0f, mem);
        reverb_set(&r, 0.99f, 20000.0f, 0.25f);
        uint32_t s = 5u;
        int ok = 1;
        float in[32], oL[32], oR[32];
        for (int i = 0; i < (int)rates[k] * 10; i += 32) {
            for (int j = 0; j < 32; j++)
                in[j] = dsp_rand_bipolar(&s);
            reverb_process(&r, in, oL, oR, 32);
            ok &= all_finite_bounded(oL, 32, 20.0f) && all_finite_bounded(oR, 32, 20.0f);
        }
        CHECK(ok, "reverb at %.0f Hz, decay 0.99: NaN or runaway", (double)rates[k]);
        free(mem);
    }
    free(L);
    free(R);
    free(L2);
    free(R2);
}
