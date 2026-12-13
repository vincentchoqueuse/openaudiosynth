/* registry.c — the list of engines, indexed by synth_engine_t. Add new engines here.
 * An engine left out of the build (SYNTH_NO_<NAME>, see registry.h) has a NULL entry. */
#include "engine.h"
#include "registry.h"
#include "built.h"

const engine_ops_t *const engine_registry[SYNTH_ENGINE_COUNT] = {
#ifndef SYNTH_NO_VA
    [SYNTH_ENGINE_VA] = &va_engine,
#endif
#ifndef SYNTH_NO_MODAL
    [SYNTH_ENGINE_MODAL] = &modal_engine,
#endif
#ifndef SYNTH_NO_DRUMS
    [SYNTH_ENGINE_DRUMS] = &drums_engine,
#endif
#ifndef SYNTH_NO_MONO
    [SYNTH_ENGINE_MONO] = &mono_engine,
#endif
#ifndef SYNTH_NO_FM6
    [SYNTH_ENGINE_FM6] = &fm6_engine,
#endif
#ifndef SYNTH_NO_WT
    [SYNTH_ENGINE_WT] = &wt_engine,
#endif
#ifndef SYNTH_NO_SAMPLER
    [SYNTH_ENGINE_SAMPLER] = &sampler_engine,
#endif
#ifndef SYNTH_NO_DRONE
    [SYNTH_ENGINE_DRONE] = &drone_engine,
#endif
#ifndef SYNTH_NO_MICRO
    [SYNTH_ENGINE_MICRO] = &micro_engine,
#endif
#ifndef SYNTH_NO_PIANO
    [SYNTH_ENGINE_PIANO] = &piano_engine,
#endif
#ifndef SYNTH_NO_KICK
    [SYNTH_ENGINE_KICK] = &kick_engine,
#endif
#ifndef SYNTH_NO_GRAIN
    [SYNTH_ENGINE_GRAIN] = &grain_engine,
#endif
#ifndef SYNTH_NO_HAT
    [SYNTH_ENGINE_HAT] = &hat_engine,
#endif
#ifndef SYNTH_NO_SNARE
    [SYNTH_ENGINE_SNARE] = &snare_engine,
#endif
};

static int same(const char *a, const char *b)
{
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return *a == *b;
}

const engine_ops_t *engine_find(const char *name)
{
    for (int i = 0; i < SYNTH_ENGINE_COUNT; i++)
        if (engine_registry[i] && same(engine_registry[i]->name, name))
            return engine_registry[i];
    return 0;
}

int engine_id(const engine_ops_t *e)
{
    for (int i = 0; i < SYNTH_ENGINE_COUNT; i++)
        if (e && engine_registry[i] == e)
            return i;
    return -1;
}
