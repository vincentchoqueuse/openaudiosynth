/* global_params.h — descriptors of the global parameters (SYNTH_PARAM_GLOBAL and above): master
 * level, effect bus, tempo, tuning, output filter, master saturation and limiter, a part's strip (the tables are
 * in global_params.c). The audio path decodes its parameters through them. */
#ifndef GLOBAL_PARAMS_H
#define GLOBAL_PARAMS_H

#include "engines/engine.h"
#include "mod/params.h"
#include "synth.h"
#include "fx/rack.h"

#define SYNTH_GLOBAL_COUNT (SYNTH_PARAM_GLOBAL_END - SYNTH_PARAM_GLOBAL)

/* MIDI CCs handled by the synth itself (on top of each engine's cc_map). */
typedef struct {
    uint8_t cc;
    const char *target;
    const char *help;
} synth_cc_doc_t;
extern const synth_cc_doc_t synth_midi_cc[];
extern const int synth_midi_cc_count;

/* The effect bus as a chain of stages (engine.h), after every engine's output ("engine"), for UIs. */
extern const engine_stage_t synth_fx_stages[];
extern const engine_stage_t synth_event_stages[]; /* the note's way before the engine: input, note effects */
extern const int synth_event_stage_count;
extern const int synth_fx_stage_count;

/* Descriptor of global parameter SYNTH_PARAM_GLOBAL + index, or NULL. */
const param_desc_t *synth_global_param(int index);

/* Gives a rack the value of one of its parameters by its global id (the chorus .. the reverb, the output filter,
 * the crush, the limiter, and SYNTH_PARAM_PHASER_MIX and above), normalized. Returns 0, and does nothing, for the
 * ids that are not a rack's: the master level, the tempo, the tuning, the old master saturation. */
int synth_rack_apply(rack_t *fx, int id, float norm);
/* 1 for the ids a rack takes that a macro target or a route can move (synth_rack_apply's, without the tempo's
 * delay sync): with a mixer, a part's own strip has them; the master level and the old saturation are the master's. */
static inline int synth_rack_param(int id)
{
    return (id >= SYNTH_PARAM_CHORUS_MODE && id < SYNTH_PARAM_TEMPO) ||
           (id >= SYNTH_PARAM_OUT_FILTER && id < SYNTH_PARAM_SATURATION) || (id >= SYNTH_PARAM_LIMITER && id < SYNTH_PARAM_GLOBAL_END);
}

/* The master's or a rack's parameters as last set (normalized, by index id - SYNTH_PARAM_GLOBAL), and those a macro
 * target or a route holds now: a held one comes back to its base once nothing moves it any more. */
typedef struct {
    float base[SYNTH_GLOBAL_COUNT];
    float applied[SYNTH_GLOBAL_COUNT]; /* the value the macros and routes gave */
    uint8_t held[SYNTH_GLOBAL_COUNT];
    int n_held;
} synth_hold_t;
/* Every base at its parameter's default, nothing held. */
void synth_hold_init(synth_hold_t *h);
/* A value set for global id: kept as its base. Returns 1 if the caller applies it now (no macro or route holds it,
 * or id is not a global one). */
static inline int synth_hold_set(synth_hold_t *h, int id, float norm)
{
    if (id < SYNTH_PARAM_GLOBAL || id >= SYNTH_PARAM_GLOBAL_END)
        return 1;
    h->base[id - SYNTH_PARAM_GLOBAL] = norm;
    return !h->held[id - SYNTH_PARAM_GLOBAL];
}
/* One block of macro targets and routes (partmod_global_targets: val/set, off/routed) on the ids `take` accepts
 * (NULL: every one): each moved one gets its macro value (or its base) plus its route offset, each released one its
 * base back, through apply(ctx, id, norm); a value that did not change is not applied again. */
void synth_hold_step(synth_hold_t *h, const float *val, const uint8_t *set, const float *off, const uint8_t *routed,
                     int (*take)(int id), void (*apply)(void *ctx, int id, float norm), void *ctx);

#define SYNTH_PART_COUNT (SYNTH_PART_PARAM_END - SYNTH_PART_PARAM)
/* Descriptor of part parameter SYNTH_PART_PARAM + index, or NULL. */
const param_desc_t *synth_part_param_info(int index);

/* Modulation parameters of a part: SYNTH_MOD_PARAM + index, index < SYNTH_MOD_COUNT. */
extern const int synth_mod_count;
#define SYNTH_MOD_COUNT synth_mod_count
const param_desc_t *synth_mod_param_info(int index);

/* the global parameter ids of synth.h mirror the effect-bus table */
_Static_assert(SYNTH_PARAM_REVERB_FREEZE - SYNTH_PARAM_CHORUS_MODE == RACK_P_REVERB_FREEZE, "rack ids");
_Static_assert(SYNTH_PARAM_TEMPO - SYNTH_PARAM_CHORUS_MODE == RACK_P_BUS_COUNT, "rack ids");
_Static_assert(SYNTH_PARAM_GLOBAL_END - SYNTH_PARAM_PHASER_MIX == RACK_P_COUNT - RACK_P_BUS_COUNT, "rack ids");
/* a global id of the rack -> its index in rack_params */
static inline int rack_index(int id)
{
    return id >= SYNTH_PARAM_PHASER_MIX ? RACK_P_BUS_COUNT + id - SYNTH_PARAM_PHASER_MIX : id - SYNTH_PARAM_CHORUS_MODE;
}

#endif /* GLOBAL_PARAMS_H */
