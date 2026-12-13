/* registry.h — storage able to hold the state of any engine of this build (one per part).
 * Included by synth.c only; everything else uses engine.h.
 * A build leaves an engine out with -DSYNTH_NO_<NAME> (SYNTH_NO_PIANO...; cmake: SYNTH_ENGINES, see
 * cmake/synth_sources.cmake): its code and tables are not linked, its place in engine_registry is NULL, and the
 * state below is as large as the largest engine kept. The identifiers of synth_engine_t never change. */
#ifndef ENGINE_REGISTRY_H
#define ENGINE_REGISTRY_H

#ifndef SYNTH_NO_DRONE
#include "drone.h"
#endif
#ifndef SYNTH_NO_DRUMS
#include "drums.h"
#endif
#ifndef SYNTH_NO_FM6
#include "fm6.h"
#endif
#ifndef SYNTH_NO_MICRO
#include "micro.h"
#endif
#ifndef SYNTH_NO_MODAL
#include "modal.h"
#endif
#ifndef SYNTH_NO_MONO
#include "mono.h"
#endif
#ifndef SYNTH_NO_KICK
#include "kick.h"
#endif
#ifndef SYNTH_NO_GRAIN
#include "grain.h"
#endif
#ifndef SYNTH_NO_HAT
#include "hat.h"
#endif
#ifndef SYNTH_NO_SNARE
#include "snare.h"
#endif
#ifndef SYNTH_NO_PIANO
#include "piano.h"
#endif
#ifndef SYNTH_NO_SAMPLER
#include "sampler.h"
#endif
#ifndef SYNTH_NO_VA
#include "va.h"
#endif
#ifndef SYNTH_NO_WT
#include "wt.h"
#endif

typedef union {
#ifndef SYNTH_NO_VA
    va_t va;
#endif
#ifndef SYNTH_NO_MODAL
    modal_t modal;
#endif
#ifndef SYNTH_NO_DRUMS
    drums_t drums;
#endif
#ifndef SYNTH_NO_MONO
    mono_t mono;
#endif
#ifndef SYNTH_NO_FM6
    fm6_t fm6;
#endif
#ifndef SYNTH_NO_WT
    wt_t wt;
#endif
#ifndef SYNTH_NO_SAMPLER
    sampler_t sampler;
#endif
#ifndef SYNTH_NO_DRONE
    drone_t drone;
#endif
#ifndef SYNTH_NO_MICRO
    micro_t micro;
#endif
#ifndef SYNTH_NO_KICK
    kick_t kick;
#endif
#ifndef SYNTH_NO_GRAIN
    grain_t grain;
#endif
#ifndef SYNTH_NO_HAT
    hat_t hat;
#endif
#ifndef SYNTH_NO_SNARE
    snare_t snare;
#endif
#ifndef SYNTH_NO_PIANO
    piano_t piano;
#endif
    char none; /* (a union needs a member) */
} engine_state_t;

#endif /* ENGINE_REGISTRY_H */
