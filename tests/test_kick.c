/* test_kick.c — kick designer: every hit the same waveform wherever it falls in a block, a body that starts
 * pitch_range above its final frequency and ends on it (fixed, or on the key), a hit that ends with its level
 * envelope and lasts twice as long at length 2, a pure sine once click and drive are off, a second hit that takes
 * over without a step, a noise layer the same on every hit that lasts through the body under its own envelope or
 * ends with the body's, a body delayed behind the attack, an attack read from the part's kit, a second body on its
 * own pitch that holds the tail past the first, and random settings
 * and notes bounded and deterministic. */
#include <math.h>
#include <string.h>

#include "core/kit.h"
#include "engines/kick.h"
#include "synth.h"
#include "test.h"

#define SR 48000.0f
#define N (4 * 48000)

static float L[N], R[N], L2[N], db[8193];

static void setp(int id, float v) { synth_set_param(synth_default(), id, param_to_norm(&kick_params[id], v)); }
static void fresh(void)
{
    synth_init(synth_default(), SR);
    synth_set_engine(synth_default(), SYNTH_ENGINE_KICK);
}
/* the last sample above 1e-4 */
static int end_of(const float *x, int n)
{
    int last = 0;
    for (int i = 0; i < n; i++)
        if (fabsf(x[i]) > 1e-4f)
            last = i;
    return last;
}

void suite_kick(void)
{
    /* every hit the same: three hits, each at another place in a block (and in a callback) */
    fresh();
    static const int at[3] = {0, 24000 + 7, 48000 + 173};
    memset(L, 0, sizeof L);
    int pos = 0;
    for (int h = 0; h < 3; h++) {
        const int base = at[h] / 24000 * 24000; /* rendered up to a block's start, the hit some samples into what follows */
        t_render(L + pos, R + pos, base - pos);
        pos = base;
        const uint8_t on[3] = {0x90, 36, 100};
        synth_midi(synth_default(), on, 3, at[h] - base);
    }
    t_render(L + pos, R + pos, 96000 - pos);
    float worst = 0.0f;
    for (int h = 1; h < 3; h++)
        for (int i = 0; i < 20000; i++)
            worst = fmaxf(worst, fabsf(L[at[h] + i] - L[at[0] + i]));
    const float pk = max_abs(L, 20000);
    CHECK(pk > 0.3f && pk < 0.6f, "kick peak %.3f (about -6 dBFS)", (double)pk);
    CHECK(worst < 2e-5f, "kick hits at three places in a block differ by %.2g (the same waveform expected, but for\n"
          "the tail of the master's DC blocker)", (double)worst);

    /* the body alone: from pitch_range above to the final frequency, fixed then on the key */
    for (int key = 0; key < 2; key++) {
        fresh();
        setp(KICK_P_CLICK_TYPE, (float)KICK_CLICK_OFF);
        setp(KICK_P_PITCH_MODE, (float)key);
        setp(KICK_P_FREQ, 60.0f);
        setp(KICK_P_PITCH_RANGE, 24.0f);
        setp(KICK_ENV(KICK_P_PITCH_ENV, 1, KICK_PT_TIME), 0.2f); /* 1 for 0.2 s, then down in 0.1 s, then flat */
        setp(KICK_ENV(KICK_P_PITCH_ENV, 1, KICK_PT_LEVEL), 1.0f);
        setp(KICK_ENV(KICK_P_PITCH_ENV, 2, KICK_PT_TIME), 0.1f);
        setp(KICK_ENV(KICK_P_AMP_ENV, 1, KICK_PT_TIME), 1.5f);
        setp(KICK_ENV(KICK_P_AMP_ENV, 1, KICK_PT_LEVEL), 1.0f);
        t_midi3(0x90, 45, 100); /* A2: 110 Hz */
        t_render(L, R, 2 * 48000);
        const float want = key ? 110.0f : 60.0f;
        const float hi = estimate_freq(L + 960, 7680, SR), lo = estimate_freq(L + 19200, 48000, SR);
        CHECK(fabsf(hi / (4.0f * want) - 1.0f) < 0.01f, "kick start pitch (%s): %.1f Hz, expected %.1f", key ? "key" : "fixed",
              (double)hi, (double)(4.0f * want));
        CHECK(fabsf(lo / want - 1.0f) < 0.005f, "kick final pitch (%s): %.2f Hz, expected %.1f", key ? "key" : "fixed",
              (double)lo, (double)want);
        if (!key) { /* the sine is pure: what is not the fundamental stays far below it */
            spectrum_db(L + 19200, 16384, db);
            const int k0 = (int)(60.0f * 16384.0f / SR + 0.5f);
            float fund = -200.0f, rest = -200.0f;
            for (int k = 1; k < 8192; k++) {
                if (k >= k0 - 8 && k <= k0 + 8)
                    fund = fmaxf(fund, db[k]);
                else
                    rest = fmaxf(rest, db[k]);
            }
            CHECK(rest < fund - 80.0f, "kick body, drive off: %.1f dB away from the fundamental (below -80)", (double)(rest - fund));
        }
    }

    /* a hit ends with its level envelope (0.45 s by default), and lasts twice as long at length 2 */
    float ends[2];
    for (int k = 0; k < 2; k++) {
        fresh();
        setp(KICK_P_CLICK_TYPE, (float)KICK_CLICK_OFF);
        setp(KICK_P_LENGTH, k ? 2.0f : 1.0f);
        t_midi3(0x90, 36, 127);
        t_render(L, R, 2 * 48000);
        ends[k] = (float)end_of(L, 2 * 48000) / SR;
        CHECK(max_abs(L + 60000, 36000) < 2e-5f, "kick: %.2g left after its end (length %d)", (double)max_abs(L + 60000, 36000), k + 1);
    }
    CHECK(ends[0] > 0.35f && ends[0] < 0.46f, "kick ends at %.3f s (0.45 s envelope)", (double)ends[0]);
    CHECK(fabsf(ends[1] / ends[0] - 2.0f) < 0.1f, "kick at length 2 ends at %.3f s, %.3f s at length 1", (double)ends[1],
          (double)ends[0]);

    /* the click: louder attack with it than without, and the drive adds harmonics to the body */
    fresh();
    setp(KICK_P_CLICK_LEVEL, 1.0f);
    setp(KICK_P_CLICK_TONE, 6000.0f);
    t_midi3(0x90, 36, 127);
    t_render(L, R, 48000);
    fresh();
    setp(KICK_P_CLICK_TYPE, (float)KICK_CLICK_OFF);
    t_midi3(0x90, 36, 127);
    t_render(L2, R, 48000);
    double click = 0.0;
    for (int i = 0; i < 480; i++)
        click += (double)(L[i] - L2[i]) * (double)(L[i] - L2[i]);
    double later = 0.0;
    for (int i = 9600; i < 19200; i++)
        later = fmax(later, fabs((double)(L[i] - L2[i])));
    CHECK(sqrt(click / 480.0) > 0.02 && later < 1e-4, "kick click: rms %.4f over the first 10 ms, %.2g left after 200 ms",
          sqrt(click / 480.0), later);

    /* a second hit while the first rings takes over without a step */
    fresh();
    setp(KICK_P_CLICK_TYPE, (float)KICK_CLICK_OFF);
    setp(KICK_P_PITCH_RANGE, 0.0f);
    setp(KICK_P_FREQ, 50.0f);
    t_midi3(0x90, 36, 127);
    t_render(L, R, 4800 + 13);
    t_midi3(0x90, 36, 127);
    t_render(L + 4800 + 13, R, 9600);
    float jump = 0.0f;
    for (int i = 1; i < 14400; i++)
        jump = fmaxf(jump, fabsf(L[i] - L[i - 1]));
    CHECK(jump < 0.02f, "kick retriggered: largest step %.4f (a 50 Hz sine at 0.5 steps by 0.0033)", (double)jump);

    /* the noise layer: the same on every hit, wherever it falls in a block */
    fresh();
    setp(KICK_P_NOISE_LEVEL, -20.0f);
    memset(L, 0, sizeof L);
    t_midi3(0x90, 36, 100);
    t_render(L, R, 24000);
    {
        const uint8_t on[3] = {0x90, 36, 100};
        synth_midi(synth_default(), on, 3, 11); /* 11 samples into the next block */
    }
    t_render(L + 24000, R, 24000);
    float nworst = 0.0f;
    for (int i = 0; i < 20000; i++)
        nworst = fmaxf(nworst, fabsf(L[24000 + 11 + i] - L[i]));
    CHECK(nworst < 2e-5f, "kick with noise: two hits differ by %.2g (the same noise on every hit expected)", (double)nworst);

    /* it lasts through the body: its own envelope (louder in the first 30 ms, gone at its end), or the body's */
    for (int follow = 0; follow < 2; follow++) {
        fresh();
        setp(KICK_P_CLICK_TYPE, (float)KICK_CLICK_OFF);
        t_midi3(0x90, 36, 127);
        t_render(L2, R, 48000);
        fresh();
        setp(KICK_P_CLICK_TYPE, (float)KICK_CLICK_OFF);
        setp(KICK_P_NOISE_LEVEL, -10.0f);
        setp(KICK_P_NOISE_FOLLOW, (float)follow);
        t_midi3(0x90, 36, 127);
        t_render(L, R, 48000);
        for (int i = 0; i < 48000; i++)
            L[i] -= L2[i]; /* the noise alone (the master is linear at this level) */
        const float early = rms(L, 1440), mid = rms(L + 1920, 5280), after = max_abs(L + 26400, 21600);
        if (!follow)
            CHECK(early > 1.5f * mid && mid > 1e-3f && after < 1e-4f,
                  "kick noise (own envelope): rms %.4f in 0-30 ms, %.4f in 40-150 ms, %.2g after 550 ms", (double)early,
                  (double)mid, (double)after);
        else
            CHECK(mid > 1e-3f && max_abs(L + 22000, 26000) < 1e-4f,
                  "kick noise (the body's envelope): rms %.4f in 40-150 ms, %.2g after the body's end", (double)mid,
                  (double)max_abs(L + 22000, 26000));
    }

    /* the body delayed behind the attack: silent for body_delay, then the same body */
    fresh();
    setp(KICK_P_CLICK_TYPE, (float)KICK_CLICK_OFF);
    setp(KICK_P_BODY_DELAY, 0.02f);
    t_midi3(0x90, 36, 127);
    t_render(L, R, 24000);
    int first = 0;
    while (first < 24000 && fabsf(L[first]) < 1e-3f)
        first++;
    CHECK(first >= 955 && first < 1000, "kick body_delay 20 ms: the body starts at sample %d (960 expected)", first);

    /* an attack read from the part's kit: a 3 kHz tone heard before the delayed body */
    {
        enum { FR = 4800 };
        static int16_t kitmem[(KIT_HEADER + KIT_ENTRY) / 2 + FR];
        kit_entry_t en = {{0}, 60, 0, KIT_HEADER + KIT_ENTRY, FR};
        memcpy(en.name, "tick", 5);
        kit_write_directory((uint8_t *)kitmem, &en, 1);
        int16_t *pcm = kitmem + (KIT_HEADER + KIT_ENTRY) / 2;
        for (int i = 0; i < FR; i++)
            pcm[i] = (int16_t)(16000.0f * sinf(6.2831853f * 3000.0f * (float)i / 48000.0f));
        fresh();
        synth_part_kit(synth_default(), 0, kitmem, sizeof kitmem);
        setp(KICK_P_CLICK_TYPE, (float)KICK_CLICK_OFF);
        setp(KICK_P_BODY_DELAY, 0.03f);
        setp(KICK_P_ATTACK_SAMPLE, 1.0f);
        setp(KICK_P_ATTACK_LENGTH, 0.02f);
        t_midi3(0x90, 36, 127);
        t_render(L, R, 24000);
        const float f = estimate_freq(L + 96, 768, SR);
        CHECK(rms(L + 96, 768) > 0.05f && fabsf(f / 3000.0f - 1.0f) < 0.02f,
              "kick attack sample: rms %.3f, %.0f Hz before the body (3000 Hz expected)", (double)rms(L + 96, 768),
              (double)f);
        CHECK(max_abs(L + 1100, 300) < 0.01f, "kick attack sample: %.3f left after its 20 ms", (double)max_abs(L + 1100, 300));
        synth_part_kit(synth_default(), 0, NULL, 0);
    }

    /* a second body an octave up, its tail longer than the first's: its pitch, then it alone, then silence */
    fresh();
    setp(KICK_P_CLICK_TYPE, (float)KICK_CLICK_OFF);
    setp(KICK_P_PITCH_RANGE, 0.0f);
    setp(KICK_P_FREQ, 50.0f);
    setp(KICK_P_BODY2_LEVEL, 0.0f);
    setp(KICK_P_BODY2_TUNE, 12.0f);
    setp(KICK_ENV(KICK_P_BODY2_ENV, 2, KICK_PT_TIME), 0.6f); /* up in 80 ms, down to silence 0.6 s later */
    t_midi3(0x90, 36, 127);
    t_render(L, R, 48000);
    const float f2 = estimate_freq(L + 26400, 4800, SR); /* 0.55-0.65 s: the first body is over (0.45 s) */
    CHECK(fabsf(f2 / 100.0f - 1.0f) < 0.01f && rms(L + 26400, 4800) > 0.01f,
          "kick second body: %.1f Hz, rms %.4f after the first's end (100 Hz expected)", (double)f2,
          (double)rms(L + 26400, 4800));
    CHECK(max_abs(L + 34000, 14000) < 1e-4f, "kick second body: %.2g left after its envelope's end",
          (double)max_abs(L + 34000, 14000));

    /* random settings and notes: bounded, and the same twice */
    for (int pass = 0; pass < 2; pass++) {
        uint32_t rng = 12345u;
        fresh();
        float *out = pass ? L2 : L;
        for (int k = 0; k < 60; k++) {
            for (int j = 0; j < 6; j++) {
                const int id = (int)(dsp_rand_unipolar(&rng) * (float)KICK_P_COUNT) % KICK_P_COUNT;
                if (id != KICK_P_VOLUME)
                    synth_set_param(synth_default(), id, dsp_rand_unipolar(&rng));
            }
            t_midi3(0x90, (uint8_t)(24 + (int)(dsp_rand_unipolar(&rng) * 48.0f)), (uint8_t)(1 + (int)(dsp_rand_unipolar(&rng) * 126.0f)));
            t_render(out + k * 3200, R, 3200);
        }
    }
    CHECK(all_finite_bounded(L, 60 * 3200, 1.0f), "kick under random settings: not finite or beyond 1 (peak %.3f)",
          (double)max_abs(L, 60 * 3200));
    CHECK(memcmp(L, L2, 60 * 3200 * sizeof(float)) == 0, "kick under random settings: two runs differ");
}
