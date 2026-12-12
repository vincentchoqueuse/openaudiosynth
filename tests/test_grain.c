/* test_grain.c — granular engine: silent without a kit, the sample's pitch on C3 and transposed by the key or the
 * pitch setting (not by the key once keytrack is off), the position and the scan choosing where the grains are cut
 * (a source that gets louder along its length), a level that holds when the density changes, the stereo spread, a
 * release that ends in silence, a kit removed under a held note, random settings bounded and deterministic. */
#include <math.h>
#include <string.h>

#include "core/kit.h"
#include "engines/grain.h"
#include "synth.h"
#include "test.h"

#define SR 48000.0f
#define N 48000 /* frames of each test sample */
#define OUT (3 * 48000)

static float L[OUT], R[OUT], L2[OUT], R2[OUT];
static uint8_t kit_mem[KIT_HEADER + 3 * KIT_ENTRY + 3 * 2 * N] __attribute__((aligned(4)));
static size_t kit_size;

/* three samples of one second: a 480 Hz sine, the same rising from silence to full level, white noise */
static void build_kit(void)
{
    static int16_t pcm[N];
    kit_entry_t e[3] = {{"sine", 36, 0, 0, N}, {"rising", 37, 0, 0, N}, {"noise", 38, 0, 0, N}};
    size_t off = KIT_HEADER + 3 * KIT_ENTRY;
    for (int k = 0; k < 3; k++) {
        e[k].offset = (uint32_t)off;
        off += 2 * N;
    }
    kit_write_directory(kit_mem, e, 3);
    uint32_t rng = 7u;
    for (int k = 0; k < 3; k++) {
        for (int i = 0; i < N; i++) {
            const float s = sinf(6.2831853f * 480.0f * (float)i / SR);
            const float v = k == 0 ? 0.8f * s : k == 1 ? 0.8f * s * (float)i / (float)N : 0.5f * dsp_rand_bipolar(&rng);
            pcm[i] = (int16_t)(v * 32767.0f);
        }
        memcpy(kit_mem + e[k].offset, pcm, 2 * N);
    }
    kit_size = off;
}

static void setp(int id, float v) { synth_set_param(synth_default(), id, param_to_norm(&grain_params[id], v)); }
static void fresh(int with_kit)
{
    synth_init(synth_default(), SR);
    synth_set_engine(synth_default(), SYNTH_ENGINE_GRAIN);
    if (with_kit)
        synth_part_kit(synth_default(), 0, kit_mem, kit_size);
    setp(GRAIN_P_ATTACK, 0.005f);
    setp(GRAIN_P_RELEASE, 0.05f);
}
void suite_grain(void)
{
    build_kit();
    CHECK(kit_count(kit_mem, kit_size) == 3, "grain test kit invalid");

    /* no kit: silence; with it: a cloud */
    fresh(0);
    t_midi3(0x90, 60, 100);
    t_render(L, R, 24000);
    CHECK(max_abs(L, 24000) == 0.0f, "grain without a kit: not silent");
    fresh(1);
    t_midi3(0x90, 60, 100);
    t_render(L, R, 24000);
    CHECK(rms(L + 4800, 19200) > 0.02f && max_abs(L, 24000) < 1.0f, "grain on a sine: rms %.4f, peak %.3f",
          (double)rms(L + 4800, 19200), (double)max_abs(L, 24000));

    /* pitch: the sample's on C3, an octave up on C4 or with pitch 12, unchanged on C4 once keytrack is off */
    static const struct {
        int note, keytrack;
        float pitch, want;
    } cases[4] = {{60, 1, 0.0f, 480.0f}, {72, 1, 0.0f, 960.0f}, {60, 1, 12.0f, 960.0f}, {72, 0, 0.0f, 480.0f}};
    for (int c = 0; c < 4; c++) {
        fresh(1);
        setp(GRAIN_P_SPRAY, 0.0f);
        setp(GRAIN_P_SIZE, 0.3f);
        setp(GRAIN_P_DENSITY, 4.0f); /* more than one grain at a time would beat: one after the other */
        setp(GRAIN_P_JITTER, 0.0f);
        setp(GRAIN_P_SPREAD, 0.0f);
        setp(GRAIN_P_KEYTRACK, (float)cases[c].keytrack);
        setp(GRAIN_P_PITCH, cases[c].pitch);
        t_midi3(0x90, (uint8_t)cases[c].note, 100);
        t_render(L, R, 24000);
        const float f = estimate_freq(L + 2400, 9600, SR); /* inside the first grain */
        CHECK(fabsf(f / cases[c].want - 1.0f) < 0.01f, "grain pitch (note %d, keytrack %d, pitch %.0f): %.1f Hz, expected %.0f",
              cases[c].note, cases[c].keytrack, (double)cases[c].pitch, (double)f, (double)cases[c].want);
    }

    /* where the grains are cut: the rising sample is quiet at its start and loud near its end; scanning at speed 1
     * from the start, the cloud gets louder as the note is held */
    float level[2];
    for (int k = 0; k < 2; k++) {
        fresh(1);
        setp(GRAIN_P_SAMPLE, 2.0f);
        setp(GRAIN_P_SPRAY, 0.0f);
        setp(GRAIN_P_SIZE, 0.05f);
        setp(GRAIN_P_POSITION, k ? 0.85f : 0.05f);
        t_midi3(0x90, 60, 100);
        t_render(L, R, 24000);
        level[k] = rms(L + 4800, 19200);
    }
    CHECK(level[1] > 5.0f * level[0], "grain position: rms %.4f at 0.05, %.4f at 0.85 of a rising sample", (double)level[0],
          (double)level[1]);
    fresh(1);
    setp(GRAIN_P_SAMPLE, 2.0f);
    setp(GRAIN_P_SPRAY, 0.0f);
    setp(GRAIN_P_SIZE, 0.05f);
    setp(GRAIN_P_POSITION, 0.0f);
    setp(GRAIN_P_SCAN, 1.0f);
    t_midi3(0x90, 60, 100);
    t_render(L, R, 40800);
    const float early = rms(L + 4800, 4800), late = rms(L + 36000, 4800); /* 0.1-0.2 s and 0.75-0.85 s */
    CHECK(late > 3.0f * early, "grain scan 1: rms %.4f after 0.15 s, %.4f after 0.8 s of a rising sample", (double)early,
          (double)late);

    /* the cloud keeps its level when the density changes (noise: grains that do not add in phase) */
    for (int k = 0; k < 2; k++) {
        fresh(1);
        setp(GRAIN_P_SAMPLE, 3.0f);
        setp(GRAIN_P_SPRAY, 1.0f);
        setp(GRAIN_P_SIZE, 0.08f);
        setp(GRAIN_P_DENSITY, k ? 120.0f : 15.0f);
        t_midi3(0x90, 60, 100);
        t_render(L, R, 96000);
        level[k] = rms(L + 9600, 86400);
    }
    CHECK(level[1] / level[0] > 0.6f && level[1] / level[0] < 1.7f, "grain level: rms %.4f at 15 grains/s, %.4f at 120",
          (double)level[0], (double)level[1]);

    /* spread 0: both sides the same; spread 1: they differ */
    for (int k = 0; k < 2; k++) {
        fresh(1);
        setp(GRAIN_P_SAMPLE, 3.0f);
        setp(GRAIN_P_SPRAY, 1.0f);
        setp(GRAIN_P_SPREAD, (float)k);
        t_midi3(0x90, 60, 100);
        t_render(L, R, 24000);
        float d = 0.0f;
        for (int i = 0; i < 24000; i++)
            d = fmaxf(d, fabsf(L[i] - R[i]));
        level[k] = d;
    }
    CHECK(level[0] < 1e-6f && level[1] > 0.01f, "grain spread: left-right difference %.2g at 0, %.3f at 1", (double)level[0],
          (double)level[1]);

    /* released: silent after the release, and a new note still plays */
    fresh(1);
    t_midi3(0x90, 60, 100);
    t_render(L, R, 9600);
    t_midi3(0x80, 60, 0);
    t_render(L, R, 48000);
    CHECK(max_abs(L + 28800, 19200) < 2e-5f, "grain released: %.2g left after 0.6 s (release 0.05 s)",
          (double)max_abs(L + 28800, 19200));
    t_midi3(0x90, 64, 100);
    t_render(L, R, 9600);
    CHECK(rms(L + 2400, 7200) > 0.02f, "grain: silent on a second note");
    /* the kit removed under a held note: silence at once, nothing read */
    synth_part_kit(synth_default(), 0, NULL, 0);
    t_render(L, R, 48000);
    CHECK(max_abs(L + 480, 2400) < 0.01f && max_abs(L + 24000, 24000) < 2e-5f,
          "grain: still sounding once its kit is removed (%.3g after 10 ms, %.2g after 0.5 s)", (double)max_abs(L + 480, 2400),
          (double)max_abs(L + 24000, 24000));

    /* random settings and chords: bounded, and the same twice */
    for (int pass = 0; pass < 2; pass++) {
        uint32_t rng = 4242u;
        synth_init(synth_default(), SR);
        synth_set_engine(synth_default(), SYNTH_ENGINE_GRAIN);
        synth_part_kit(synth_default(), 0, kit_mem, kit_size);
        float *l = pass ? L2 : L, *r = pass ? R2 : R;
        for (int k = 0; k < 40; k++) {
            for (int j = 0; j < 5; j++) {
                const int id = (int)(dsp_rand_unipolar(&rng) * (float)GRAIN_P_COUNT) % GRAIN_P_COUNT;
                if (id != GRAIN_P_VOLUME)
                    synth_set_param(synth_default(), id, dsp_rand_unipolar(&rng));
            }
            const uint8_t note = (uint8_t)(36 + (int)(dsp_rand_unipolar(&rng) * 48.0f));
            t_midi3(dsp_rand_unipolar(&rng) < 0.7f ? 0x90 : 0x80, note, 100);
            t_render(l + k * 3584, r + k * 3584, 3584);
        }
    }
    CHECK(all_finite_bounded(L, 40 * 3584, 4.0f) && all_finite_bounded(R, 40 * 3584, 4.0f),
          "grain under random settings: not finite or beyond 4 (peak %.3f)", (double)max_abs(L, 40 * 3584));
    CHECK(memcmp(L, L2, 40 * 3584 * sizeof(float)) == 0 && memcmp(R, R2, 40 * 3584 * sizeof(float)) == 0,
          "grain under random settings: two runs differ");
}
