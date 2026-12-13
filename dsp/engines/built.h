/* built.h — which engines this build has, as a constant: bit e of ENGINE_BUILT is set when engine e (synth_engine_t)
 * is compiled in. For code that does not link the registry (the board's second core); everything else asks
 * synth_engine_available(). A build leaves an engine out with -DSYNTH_NO_<NAME> (see registry.h). */
#ifndef ENGINE_BUILT_H
#define ENGINE_BUILT_H

#include "../synth.h"

enum {
    ENGINE_BUILT = 0
#ifndef SYNTH_NO_VA
                   | 1 << SYNTH_ENGINE_VA
#endif
#ifndef SYNTH_NO_MODAL
                   | 1 << SYNTH_ENGINE_MODAL
#endif
#ifndef SYNTH_NO_DRUMS
                   | 1 << SYNTH_ENGINE_DRUMS
#endif
#ifndef SYNTH_NO_MONO
                   | 1 << SYNTH_ENGINE_MONO
#endif
#ifndef SYNTH_NO_FM6
                   | 1 << SYNTH_ENGINE_FM6
#endif
#ifndef SYNTH_NO_WT
                   | 1 << SYNTH_ENGINE_WT
#endif
#ifndef SYNTH_NO_SAMPLER
                   | 1 << SYNTH_ENGINE_SAMPLER
#endif
#ifndef SYNTH_NO_DRONE
                   | 1 << SYNTH_ENGINE_DRONE
#endif
#ifndef SYNTH_NO_MICRO
                   | 1 << SYNTH_ENGINE_MICRO
#endif
#ifndef SYNTH_NO_PIANO
                   | 1 << SYNTH_ENGINE_PIANO
#endif
#ifndef SYNTH_NO_KICK
                   | 1 << SYNTH_ENGINE_KICK
#endif
#ifndef SYNTH_NO_GRAIN
                   | 1 << SYNTH_ENGINE_GRAIN
#endif
#ifndef SYNTH_NO_HAT
                   | 1 << SYNTH_ENGINE_HAT
#endif
#ifndef SYNTH_NO_SNARE
                   | 1 << SYNTH_ENGINE_SNARE
#endif
};

#endif /* ENGINE_BUILT_H */
