/* test_lean.c — a build with some engines only (here mono and piano: SYNTH_NO_<NAME> for the others, as a board
 * with one instrument is built): the engines kept play, the others are absent without harm, and nothing of
 * them is linked. A program of its own: it links its own copy of the DSP library. */
#include <math.h>
#include <stdio.h>

#include "engines/engine.h"
#include "synth.h"

static int fails;
#define CHECK(cond, ...)                 \
    do {                                 \
        if (!(cond)) {                   \
            fails++;                     \
            printf("  FAIL: " __VA_ARGS__); \
            printf("\n");                \
        }                                \
    } while (0)

static float play(synth_t *s, int note)
{
    static float L[24000], R[24000];
    const uint8_t on[3] = {0x90, (uint8_t)note, 100};
    synth_midi(s, on, 3, 0);
    float peak = 0.0f;
    for (int i = 0; i < 24000; i += 256)
        synth_render(s, L + i, R + i, 24000 - i < 256 ? 24000 - i : 256);
    for (int i = 0; i < 24000; i++) {
        CHECK(isfinite(L[i]) && isfinite(R[i]), "sample %d is not finite", i);
        peak = fmaxf(peak, fabsf(L[i]));
    }
    return peak;
}

int main(void)
{
    synth_t *s = synth_default();
    synth_init(s, 48000.0f);
    printf("[lean] mono + piano: %zu bytes of state\n", synth_size());

    for (int e = 0; e < SYNTH_ENGINE_COUNT; e++) {
        const int kept = e == SYNTH_ENGINE_MONO || e == SYNTH_ENGINE_PIANO;
        CHECK(synth_engine_available((synth_engine_t)e) == kept, "engine %d available: %d", e, !kept);
        CHECK((engine_registry[e] != NULL) == kept, "engine %d in the registry: %d", e, !kept);
    }
    CHECK(!synth_engine_available(SYNTH_ENGINE_NONE) && !synth_engine_available(SYNTH_ENGINE_COUNT), "out of range");
    CHECK(engine_find("va") == NULL && engine_find("piano") == engine_registry[SYNTH_ENGINE_PIANO], "engine_find");

    /* no va: a fresh synth plays the first engine of the build */
    CHECK(play(s, 48) > 0.01f, "the default engine (mono) is silent");

    synth_set_engine(s, SYNTH_ENGINE_PIANO);
    CHECK(play(s, 60) > 0.01f, "the piano is silent");

    /* an absent engine: ignored, the part keeps playing the piano */
    synth_set_engine(s, SYNTH_ENGINE_VA);
    synth_part_engine(s, 0, SYNTH_ENGINE_WT);
    CHECK(play(s, 64) > 0.01f, "the part went silent after asking for an absent engine");

    printf(fails ? "  FAILURES: %d\n" : "  ok\n", fails);
    return fails ? 1 : 0;
}
