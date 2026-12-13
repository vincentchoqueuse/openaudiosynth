/* test_hat.c — hi-hat designer: bounded and deterministic, every hit the same wherever it falls in a block, mono at
 * width 0 and side about as loud as mid at width 1, the open hat longer than the closed one by open_length, the
 * closed hat choking the open one, the high-pass keeping the lows out, and a variation per hit that differs from hit
 * to hit but is the same at every playback. */
#include <math.h>
#include <string.h>

#include "engines/hat.h"
#include "synth.h"
#include "test.h"

#define SR 48000.0f
#define N (2 * 48000)

static float L[N], R[N], L2[N], R2[N], db[8193];

static void setp(int id, float v) { synth_set_param(synth_default(), id, param_to_norm(&hat_params[id], v)); }
static void fresh(void)
{
    synth_init(synth_default(), SR);
    synth_set_engine(synth_default(), SYNTH_ENGINE_HAT);
}
static int end_of(const float *x, int n)
{
    int last = 0;
    for (int i = 0; i < n; i++)
        if (fabsf(x[i]) > 1e-4f)
            last = i;
    return last;
}
static float side_to_mid_db(const float *l, const float *r, int n)
{
    double m = 0.0, s = 0.0;
    for (int i = 0; i < n; i++) {
        m += (double)((l[i] + r[i]) * (l[i] + r[i]));
        s += (double)((l[i] - r[i]) * (l[i] - r[i]));
    }
    return (float)(10.0 * log10(s / (m + 1e-30) + 1e-30));
}
/* one hit of note at offset `off` in the first block, n frames */
static void one_hit(int note, int off, float *l, float *r, int n)
{
    const uint8_t on[3] = {0x99, (uint8_t)note, 100};
    synth_midi(synth_default(), on, 3, off);
    t_render(l, r, n);
}

void suite_hat(void)
{
    fresh();
    one_hit(42, 0, L, R, N);
    CHECK(all_finite_bounded(L, N, 1.0f) && all_finite_bounded(R, N, 1.0f), "hat output finite and bounded");
    const float pk = max_abs(L, N);
    CHECK(pk > 0.05f && pk < 0.7f, "hat peak %.3f", (double)pk);
    CHECK(side_to_mid_db(L, R, N) < -100.0f, "hat at width 0: the channels are the same");

    /* the same hit 13 samples into a block */
    fresh();
    one_hit(42, 13, L2, R2, N);
    float worst = 0.0f;
    for (int i = 0; i < 4000; i++)
        worst = fmaxf(worst, fabsf(L2[i + 13] - L[i]));
    CHECK(worst < 2e-5f, "hat hits at two places in a block differ by %.2g", (double)worst);

    /* with the filters opening at the hit and the metal on, too */
    for (int run = 0; run < 2; run++) {
        fresh();
        setp(HAT_P_FENV, 2.0f);
        setp(HAT_P_METAL_LEVEL, 0.0f);
        one_hit(42, run ? 13 : 0, run ? L2 : L, run ? R2 : R, N);
    }
    worst = 0.0f;
    for (int i = 0; i < 4000; i++)
        worst = fmaxf(worst, fabsf(L2[i + 13] - L[i]));
    CHECK(worst < 2e-5f, "hat hits with fenv and metal at two places in a block differ by %.2g", (double)worst);

    /* wide: side about as loud as mid */
    fresh();
    setp(HAT_P_WIDTH, 1.0f);
    one_hit(42, 0, L, R, N);
    const float sm = side_to_mid_db(L, R, 4800);
    CHECK(sm > -3.0f && sm < 1.0f, "hat at width 1: side %.1f dB against mid (about 0 expected)", (double)sm);

    /* the open hat rings open_length times longer */
    fresh();
    one_hit(42, 0, L, R, N);
    const int closed = end_of(L, N);
    fresh();
    setp(HAT_P_OPEN_LENGTH, 4.0f);
    one_hit(46, 0, L, R, N);
    const int open = end_of(L, N);
    CHECK(open > 3 * closed && open < 5 * closed, "hat: closed ends at %d, open (x4) at %d", closed, open);

    /* the closed hat chokes the open one */
    fresh();
    setp(HAT_P_OPEN_LENGTH, 10.0f);
    setp(HAT_P_METAL_LEVEL, -60.0f);
    setp(HAT_P_NOISE_LEVEL, -60.0f);
    one_hit(46, 0, L, R, 4800);
    setp(HAT_P_NOISE_LEVEL, 0.0f); /* the open hit stays silent, a closed one would be heard */
    const uint8_t on[3] = {0x99, 46, 100};
    fresh();
    setp(HAT_P_OPEN_LENGTH, 10.0f);
    synth_midi(synth_default(), on, 3, 0);
    t_render(L, R, 4800);
    const float open_level = rms(L + 4000, 800);
    const uint8_t closed_on[3] = {0x99, 42, 1};
    synth_midi(synth_default(), closed_on, 3, 0);
    t_render(L, R, 9600); /* the closed hit is short and soft: what is left at 100 ms is the open one */
    const float after = rms(L + 4800, 800);
    CHECK(open_level > 1e-3f && after < 0.05f * open_level, "hat: the open hat (rms %.2g) choked by a closed one "
          "(rms %.2g after)", (double)open_level, (double)after);

    /* the high-pass keeps the lows out */
    fresh();
    setp(HAT_P_METAL_LEVEL, -60.0f);
    setp(HAT_P_HP, 8000.0f);
    one_hit(42, 0, L, R, N);
    spectrum_db(L, 16384, db);
    double lo = 0.0, all = 0.0;
    for (int k = 1; k <= 8192; k++) {
        const double p = pow(10.0, (double)db[k] / 10.0);
        all += p;
        if ((float)k * SR / 16384.0f < 2000.0f)
            lo += p;
    }
    const float lo_db = (float)(10.0 * log10(lo / all));
    CHECK(lo_db < -25.0f, "hat high-passed at 8 kHz: %.1f dB of its energy below 2 kHz", (double)lo_db);

    /* the variation: hits differ, the same sequence at every playback */
    float a[4], b[4];
    for (int run = 0; run < 2; run++) {
        fresh();
        setp(HAT_P_VARY_LEVEL, 1.0f);
        for (int h = 0; h < 4; h++) {
            one_hit(42, 0, L, R, 9600);
            (run ? b : a)[h] = max_abs(L, 9600);
        }
    }
    CHECK(memcmp(a, b, sizeof a) == 0, "hat variation: the same at every playback");
    CHECK(fabsf(a[0] - a[1]) > 0.02f * a[0] || fabsf(a[1] - a[2]) > 0.02f * a[1], "hat variation: hits differ "
          "(%.3f %.3f %.3f)", (double)a[0], (double)a[1], (double)a[2]);
}
