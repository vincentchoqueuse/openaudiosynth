/* test_character.c — an instrument's seed and deviation (dsp_deviate) in the physical engines that have them: another
 * seed is another instrument, the same seed the same one to the bit, and a strong deviation stays bounded. The piano
 * has its own, finer test (test_piano.c: instrument). */
#include <math.h>
#include <stdlib.h>

#include "engines/drone.h"
#include "engines/drums.h"
#include "engines/modal.h"
#include "synth.h"
#include "test.h"

#define SR 48000.0f
#define N 24000

typedef struct {
    const char *name;
    int engine, seed, deviation, note;
    const param_desc_t *params;
} character_t;

static void play(const character_t *c, float seed, float *L, float *R)
{
    synth_init(synth_default(), SR);
    synth_set_engine(synth_default(), c->engine);
    synth_set_param(synth_default(), c->seed, param_to_norm(&c->params[c->seed], seed));
    synth_set_param(synth_default(), c->deviation, param_to_norm(&c->params[c->deviation], 0.7f));
    for (int i = 0; i < 4800; i += 256) /* the settings in place */
        synth_render(synth_default(), L, R, 256);
    const uint8_t on[3] = {0x90, (uint8_t)c->note, 100};
    synth_midi(synth_default(), on, 3, 0);
    for (int i = 0; i < N; i += 256)
        synth_render(synth_default(), L + i, R + i, N - i < 256 ? N - i : 256);
}

void suite_character(void)
{
    const character_t cs[] = {
        {"modal", SYNTH_ENGINE_MODAL, MODAL_P_SEED, MODAL_P_DEVIATION, 60, modal_params},
        {"drone", SYNTH_ENGINE_DRONE, DRN_P_SEED, DRN_P_DEVIATION, 48, drone_params},
        {"drums", SYNTH_ENGINE_DRUMS, DRUMS_P_SEED, DRUMS_P_DEVIATION, 49, drums_params}, /* the cymbal */
    };
    float *a = malloc(sizeof(float) * N), *b = malloc(sizeof(float) * N), *c2 = malloc(sizeof(float) * N);
    float *R = malloc(sizeof(float) * N);
    for (unsigned k = 0; k < sizeof cs / sizeof cs[0]; k++) {
        play(&cs[k], 1.0f, a, R);
        play(&cs[k], 2.0f, b, R);
        play(&cs[k], 2.0f, c2, R);
        float d12 = 0.0f, d22 = 0.0f, peak = 0.0f;
        int ok = 1;
        for (int i = 0; i < N; i++) {
            d12 = fmaxf(d12, fabsf(a[i] - b[i]));
            d22 = fmaxf(d22, fabsf(b[i] - c2[i]));
            peak = fmaxf(peak, fabsf(b[i]));
            ok &= isfinite(b[i]);
        }
        printf("  %s: seed 1 vs 2 differ by %.2g (peak %.2g), seed 2 twice by %.2g\n", cs[k].name, (double)d12,
               (double)peak, (double)d22);
        CHECK(d12 > 1e-3f * peak, "%s: seeds 1 and 2 sound alike", cs[k].name);
        CHECK(d22 == 0.0f, "%s: the same seed twice differs by %.2g", cs[k].name, (double)d22);
        CHECK(ok && peak < 1.0f && peak > 1e-4f, "%s: deviation 0.7: peak %.2g", cs[k].name, (double)peak);
    }
    free(a), free(b), free(c2), free(R);
}
