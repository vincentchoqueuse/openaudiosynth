/* patch.h — sound patches as versioned JSON files (host side). A patch names an engine and sets its settings grouped
 * by module, {"osc1": {"waveform": "saw"}, "filter": {"cutoff": 800}, "fx": {"delay": {"mix": 0.2}}}: each leaf's
 * path is a parameter's role (the catalog's), its value in physical units or a label, and named macros. A patch is
 * the instrument alone: what plays it, its demo, is a clip of its own (clips/<name>.json, patch_load_clip).
 * Format documented in docs/patch_format.md. */
#ifndef PATCH_H
#define PATCH_H

#include "catalog.h"
#include "demos.h"

#define PATCH_VERSION 2
#define PATCH_MAX_PARAMS 512
#define PATCH_MACROS 8 /* the part's macros (dsp/mod/partmod.h) */
#define PATCH_MACRO_NAME 32
#define PATCH_MAX_CLIP 1024 /* notes (and pedal presses) of a patch's clip */
#define PATCH_PEDAL 128     /* a clip entry of this pitch is the sustain pedal held from start for length (CC 64) */

typedef struct {
    const engine_ops_t *engine;
    char name[64];
    char kit[64];                               /* sample kit by name ("synth_analog"), "" none */
    char macro_name[PATCH_MACROS][PATCH_MACRO_NAME]; /* the "macros" section's names ("" unnamed) */
    int n;
    int ids[PATCH_MAX_PARAMS];                  /* synth_set_param ids (engine or global) */
    const param_desc_t *desc[PATCH_MAX_PARAMS];
    float values[PATCH_MAX_PARAMS];             /* physical units */
    /* while reading: a route's "from"/"to" in its destination's units, and the "amount" of older patches, resolved
     * once every setting is read (they need the destination and its value) */
    float route_units[8][2], legacy_amount[8 + 4]; /* part routes 1..8, then per-voice routes 1..4 */
    unsigned char route_has[8][2], legacy_has[8 + 4];
    /* what plays it: a phrase (the default one, or a song track's) or the clip of patch_load_clip */
    char notes[2048];
    float bpm, step_beats, gate;
    int velocity;
    float humanize_vel, humanize_ms; /* random +/- velocity and 0..ms delay per note (deterministic) */
    float swing;                     /* 0..0.5: every odd step is delayed by swing x step (shuffle) */
    /* the clip: MIDI notes in beats, played instead of the phrase */
    int clip_n;                      /* 0: no clip */
    float clip_beats;                /* its length (the loop of the web sequencer) */
    float clip[PATCH_MAX_CLIP][4];   /* pitch (PATCH_PEDAL: the pedal), start (beats), length (beats), velocity */
} patch_t;

/* How the host finds the sample kit a patch names (host/kitfile.c's kitfile_find on the Mac): set by the tool
 * before patch_apply; NULL, or a kit it cannot find: the patch plays without samples. */
extern const uint8_t *(*patch_kit_resolver)(const char *name, size_t *bytes);

/* Loads and validates a patch. Returns 0, or -1 with a message in err (unknown parameter names
 * list the valid ones). Out-of-range values are clamped and reported in warn (may be empty). */
int patch_load(const char *path, patch_t *p, char *err, size_t errlen, char *warn, size_t warnlen);
/* A clip file (clips/<name>.json, the web sequencer's clip: bpm, length in beats, notes) into the patch's clip, played
 * by patch_audition instead of the default phrase. Returns 0, or -1 with a message. */
int patch_load_clip(const char *path, patch_t *p, char *err, size_t errlen);
/* Same, from the clip's JSON text. */
int patch_parse_clip(const char *text, patch_t *p, char *err, size_t errlen);
/* Same as patch_load, from JSON text already in memory (web build, embedded patches). */
int patch_parse(const char *text, patch_t *p, char *err, size_t errlen, char *warn, size_t warnlen);
struct json;
/* Same, from a patch object inside a larger document (a song's inline patch); obj stays the caller's. */
int patch_from_object(const struct json *obj, patch_t *p, char *err, size_t errlen, char *warn, size_t warnlen);

struct json;
/* Sets parameters from a tree of modules ({"filter": {"cutoff": 800}}, leaves by role); later values override
 * earlier ones. Same error/warning conventions as patch_load. */
int patch_set_params(patch_t *p, const struct json *params, char *err, size_t errlen, char *warn, size_t warnlen);

/* A setting to write: its role ("filter.cutoff") and its value as JSON text (a number, or a quoted label). */
typedef struct {
    const char *role;
    char value[64];
} patch_setting_t;
/* Writes settings as the patch's module tree, {"filter": {"cutoff": 300}}, through put(ctx, text): sorted by role in
 * place (a module's settings come together), every line indented by `indent` spaces plus 2 per level. Writes the
 * members only (the caller writes the braces around and a comma before when other members precede); nothing for
 * n = 0. */
void patch_write_settings(void (*put)(void *ctx, const char *text), void *ctx, patch_setting_t *s, int n, int indent);

/* After patch_set_params on a patch already read (a song track's "params"): the routes' ranges it gave ("from" and
 * "to" in their destination's units, an older "amount") turned into their values. patch_load and patch_parse do it
 * themselves. */
int patch_resolve_routes(patch_t *p, char *err, size_t errlen);

/* A route's destination (its value: a synth parameter id + 1) as a descriptor, the engine's or the master's and the
 * effects', or NULL; and a range end between its normalized value and its units, without clamping (a range may
 * reach past the ends of its setting: the part beyond is cut where it plays). */
const param_desc_t *patch_route_dest(const engine_ops_t *en, int dst_plus1);
float patch_route_units(const param_desc_t *d, float norm);
float patch_route_norm(const param_desc_t *d, float units);

/* One entry of a clip (pitch, start and length in beats, velocity) into s at spb seconds a beat: a note ending 2 ms early
 * (a note starting where another of its pitch ends is never cut), or the sustain pedal down then up (PATCH_PEDAL). */
void patch_clip_event(seq_t *s, const float *n, float spb);

/* Adds engine selection + parameter events at t = 0. */
void patch_apply(const patch_t *p, seq_t *s);

/* Adds the audition: the patch's clip when it has one and notes is NULL (its notes at p->bpm, over its length),
 * else the phrase (notes override p->notes when not NULL). Returns its length in seconds, or -1 with a message in
 * err on a syntax error.
 * Syntax: space-separated steps; each step is a note (C2, Eb3, F#4), a chord (C3+E3+G3), '-' (rest)
 * or '_' (tie: extends the previous step). A note suffix '!' = accent (velocity 127), '?' = soft
 * (velocity 50), per note, also inside chords ("C2!+F#2?"); '~' = slide into the next note (the note
 * is held past the next step start, so a mono/legato engine glides: "C2~ C3 D#2").
 * humanize_vel / humanize_ms add a reproducible random velocity and delay to every note (chord notes
 * get different delays: they roll slightly, like fingers). */
float patch_audition(const patch_t *p, const char *notes, seq_t *s, char *err, size_t errlen);

/* "C3", "Eb2", "F#4" (C4 = 60) -> MIDI note, or -1. */
int patch_parse_note(const char *t, int len);

#endif /* PATCH_H */
