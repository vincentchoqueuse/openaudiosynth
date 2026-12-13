/* test_snare.c — snare and clap designer: bounded and deterministic, every hit the same wherever it falls in a
 * block, a body that falls to its pitch, wires that wait for noise_delay, a clap whose strikes fall spacing apart
 * before its tail, mono at width 0 and wide at width 1, and a hit that ends with its envelopes. */
#include <math.h>
#include <string.h>

#include "engines/snare.h"
#include "synth.h"
#include "test.h"

#define SR 48000.0f
#define N (48000)

static float L[N], R[N], L2[N], R2[N];

static void setp(int id, float v) { synth_set_param(synth_default(), id, param_to_norm(&snare_params[id], v)); }
static void fresh(void)
{
    synth_init(synth_default(), SR);
    synth_set_engine(synth_default(), SYNTH_ENGINE_SNARE);
}
static void one_hit(int off, float *l, float *r, int n)
{
    const uint8_t on[3] = {0x99, 38, 100};
    synth_midi(synth_default(), on, 3, off);
    t_render(l, r, n);
}
static int first_above(const float *x, int n, float t)
{
    for (int i = 0; i < n; i++)
        if (fabsf(x[i]) > t)
            return i;
    return n;
}

void suite_snare(void)
{
    fresh();
    one_hit(0, L, R, N);
    CHECK(all_finite_bounded(L, N, 1.0f) && all_finite_bounded(R, N, 1.0f), "snare output finite and bounded");
    const float pk = max_abs(L, N);
    CHECK(pk > 0.1f && pk < 0.7f, "snare peak %.3f", (double)pk);
    float d = 0.0f;
    for (int i = 0; i < N; i++)
        d = fmaxf(d, fabsf(L[i] - R[i]));
    CHECK(d == 0.0f, "snare at width 0: the channels are the same");
    int last = 0;
    for (int i = 0; i < N; i++)
        if (fabsf(L[i]) > 1e-4f)
            last = i;
    CHECK(last > 4800 && last < 16000, "snare ends at %d samples (its envelopes: about 0.2 s)", last);

    fresh();
    one_hit(21, L2, R2, N);
    float worst = 0.0f;
    for (int i = 0; i < 9000; i++)
        worst = fmaxf(worst, fabsf(L2[i + 21] - L[i]));
    CHECK(worst < 2e-5f, "snare hits at two places in a block differ by %.2g", (double)worst);

    /* the body alone, after its drop: its pitch */
    fresh();
    setp(SNARE_P_NOISE_LEVEL, -60.0f);
    setp(SNARE_P_BODY2_LEVEL, -60.0f);
    setp(SNARE_P_BODY_FREQ, 220.0f);
    setp(SNARE_P_BODY_ENV + 1 + 2 * PERC_PT_COUNT + PERC_PT_TIME, 1.0f);
    one_hit(0, L, R, N);
    const float f = estimate_freq(L + 4800, 9600, SR);
    CHECK(fabsf(f - 220.0f) < 3.0f, "snare body at %.1f Hz (220 expected)", (double)f);
    const float f0 = estimate_freq(L + 24, 480, SR);
    CHECK(f0 > 240.0f, "snare body starts above its pitch: %.1f Hz", (double)f0);

    /* the wires wait for noise_delay */
    fresh();
    setp(SNARE_P_BODY_LEVEL, -60.0f);
    setp(SNARE_P_NOISE_DELAY, 0.01f);
    one_hit(0, L, R, N);
    const int start = first_above(L, N, 1e-4f);
    CHECK(start >= 480 && start < 560, "snare wires 10 ms late start at %d samples", start);

    /* a clap: four strikes 10 ms apart, each louder than what precedes it */
    fresh();
    setp(SNARE_P_BODY_LEVEL, -60.0f);
    setp(SNARE_P_CLAP_BURSTS, 4.0f);
    setp(SNARE_P_CLAP_SPACING, 0.01f);
    setp(SNARE_P_CLAP_SPREAD, 0.0f);
    one_hit(0, L, R, N);
    int ok = 1;
    for (int k = 1; k < 4; k++) {
        const float before = rms(L + k * 480 - 96, 96), at = rms(L + k * 480 + 4, 96);
        ok &= at > 3.0f * before;
    }
    CHECK(ok, "clap: a strike every 10 ms");

    /* wide wires */
    fresh();
    setp(SNARE_P_BODY_LEVEL, -60.0f);
    setp(SNARE_P_WIDTH, 1.0f);
    one_hit(0, L, R, N);
    double m = 0.0, s = 0.0;
    for (int i = 0; i < 4800; i++) {
        m += (double)((L[i] + R[i]) * (L[i] + R[i]));
        s += (double)((L[i] - R[i]) * (L[i] - R[i]));
    }
    const float sm = (float)(10.0 * log10(s / m));
    CHECK(sm > -3.0f && sm < 1.0f, "snare wires at width 1: side %.1f dB against mid", (double)sm);
}
