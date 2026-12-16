/* oasynth.c — the engine behind one small C interface (see oasynth.h). */
#include "oasynth.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "catalog.h"
#include "kitfile.h"
#include "mix/mixer.h"
#include "patch.h"
#include "synth.h"

#define OA_ABI 2
#define OA_FLUSH_AFTER 700 /* settings pushed without a render before a block is rendered to apply them (the synth's
                            * queue holds 1024) */
#define OA_AHEAD_MAX 4096 /* frames a live instance keeps when a block renders the settings in */

struct oa {
    synth_t *s;
    void *synth_mem, *mix_mem;
    patch_t *patch;                           /* scratch for reading a patch (large) */
    const engine_ops_t *engine[SYNTH_PARTS];  /* NULL: the track is off */
    float patch_level[SYNTH_PARTS];           /* the patch's master level (dB), added to the track's */
    float level[SYNTH_PARTS];                 /* the track's level as set (dB) */
    char macro[SYNTH_PARTS][PATCH_MACROS][PATCH_MACRO_NAME];
    int pushed;                               /* settings pushed since the last render */
    int live, ahead;                          /* live playing; frames rendered ahead, waiting in held[] */
    float held[2][OA_AHEAD_MAX];
    char err[1024], warn[4096], warn_out[4096];
};

static void *alloc16(size_t bytes) { return aligned_alloc(16, (bytes + 15u) & ~(size_t)15u); }

int oa_abi(void) { return OA_ABI; }
int oa_tracks(void) { return SYNTH_PARTS; }
int oa_buses(void) { return SYNTH_MIX_BUSES; }
void oa_kit_dir(const char *dir) { kitfile_add_search_dir(dir); }

const char *oa_effects(void)
{
    static char text[4096];
    size_t u = 0;
    u += (size_t)snprintf(text + u, sizeof text - u, "[");
    int first = 1;
    for (int i = 0; i < synth_fx_stage_count && u < sizeof text; i++) {
        const engine_stage_t *st = &synth_fx_stages[i];
        if (!st->enable)
            continue; /* the master's level: not an effect */
        u += (size_t)snprintf(text + u, sizeof text - u, "%s{\"id\": \"%s\", \"prefix\": \"%s\", \"enable\": \"%s\", \"off\": %g, \"on\": %g}",
                              first ? "" : ", ", st->id, st->params ? st->params : "", st->enable, (double)st->off, (double)st->on);
        first = 0;
    }
    snprintf(text + (u < sizeof text ? u : sizeof text - 1), sizeof text - (u < sizeof text ? u : sizeof text - 1), "]");
    return text;
}

oa_t *oa_new(float sample_rate)
{
    oa_t *o = calloc(1, sizeof *o);
    if (!o)
        return NULL;
    o->synth_mem = alloc16(synth_size());
    o->mix_mem = alloc16(synth_mixer_size());
    o->patch = malloc(sizeof *o->patch);
    o->s = o->synth_mem ? synth_create(o->synth_mem, synth_size(), sample_rate) : NULL;
    if (!o->s || !o->mix_mem || !o->patch || !synth_mixer_attach(o->s, o->mix_mem, synth_mixer_size())) {
        oa_free(o);
        return NULL;
    }
    patch_kit_resolver = kitfile_find;
    for (int k = 0; k < SYNTH_PARTS; k++) /* a new instance has part 0 on: every track starts off */
        synth_part_engine(o->s, k, SYNTH_ENGINE_NONE);
    return o;
}

void oa_free(oa_t *o)
{
    if (!o)
        return;
    free(o->synth_mem);
    free(o->mix_mem);
    free(o->patch);
    free(o);
}

const char *oa_error(const oa_t *o) { return o->err; }

const char *oa_warnings(oa_t *o)
{
    memcpy(o->warn_out, o->warn, sizeof o->warn_out);
    o->warn[0] = 0;
    return o->warn_out;
}

static void warn(oa_t *o, const char *fmt, const char *a, const char *b)
{
    const size_t u = strlen(o->warn);
    snprintf(o->warn + u, sizeof o->warn - u, fmt, a, b);
}

/* one block rendered to let the settings in: kept for the next oa_render when playing live, else dropped */
static void render_settings(oa_t *o)
{
    float l[SYNTH_BLOCK], r[SYNTH_BLOCK];
    synth_render(o->s, l, r, SYNTH_BLOCK);
    o->pushed = 0;
    if (o->live && o->ahead + SYNTH_BLOCK <= OA_AHEAD_MAX) {
        memcpy(&o->held[0][o->ahead], l, sizeof l);
        memcpy(&o->held[1][o->ahead], r, sizeof r);
        o->ahead += SYNTH_BLOCK;
    }
}

/* settings wait in the synth's queue until a block is rendered: past a number of them, one block renders them in */
static void pushed(oa_t *o)
{
    if (++o->pushed >= OA_FLUSH_AFTER)
        render_settings(o);
}

/* a global id (the synth's effects) is a rack's: a strip or a bus takes it */
static int rack_id(int id) { return synth_rack_param(id) || id == SYNTH_PARAM_DELAY_SYNC; }

static void track_level(oa_t *o, int track)
{
    const param_desc_t *d = synth_part_param_info(SYNTH_PART_LEVEL - SYNTH_PART_PARAM);
    synth_part_param(o->s, track, SYNTH_PART_LEVEL, param_to_norm(d, o->level[track] + o->patch_level[track]));
    pushed(o);
}

/* one setting of a track, by its synth id, normalized: where it belongs with a mixer around the parts */
static void track_param(oa_t *o, int track, const char *name, int id, const param_desc_t *d, float value)
{
    const float norm = param_to_norm(d, value);
    if (id == SYNTH_PARAM_MASTER_DB) {
        o->patch_level[track] = value;
        track_level(o, track);
        return;
    } else if (id == SYNTH_PART_LEVEL) {
        o->level[track] = value;
        track_level(o, track);
        return;
    } else if (id < SYNTH_PARAM_GLOBAL || id >= SYNTH_PART_PARAM)
        synth_part_param(o->s, track, id, norm); /* engine, part, modulation */
    else if (rack_id(id))
        synth_mix_param(o->s, SYNTH_MIX_STRIP(track), id, norm);
    else if (id >= SYNTH_PARAM_TUNING && id < SYNTH_PARAM_OUT_FILTER)
        synth_set_param(o->s, id, norm); /* tuning and concert pitch: the whole synth */
    else {
        warn(o, "%s: not a track's setting (%s), left out\n", name, "the tempo and the old master saturation are the song's");
        return;
    }
    pushed(o);
}

int oa_track_patch(oa_t *o, int track, const char *patch_json)
{
    if (track < 0 || track >= SYNTH_PARTS) {
        snprintf(o->err, sizeof o->err, "track %d: there are %d tracks", track + 1, SYNTH_PARTS);
        return -1;
    }
    patch_t *p = o->patch;
    const size_t u = strlen(o->warn);
    if (patch_parse(patch_json, p, o->err, sizeof o->err, o->warn + u, sizeof o->warn - u) != 0)
        return -1;
    o->engine[track] = p->engine;
    o->patch_level[track] = 0.0f;
    o->level[track] = 0.0f;
    synth_part_engine(o->s, track, (synth_engine_t)engine_id(p->engine));
    pushed(o);
    /* the engine starts with its own defaults when the block is rendered: the settings follow it in the queue */
    const param_desc_t *ch = synth_part_param_info(SYNTH_PART_CHANNEL - SYNTH_PART_PARAM);
    synth_part_param(o->s, track, SYNTH_PART_CHANNEL, param_to_norm(ch, (float)(track + 1)));
    pushed(o);
    for (int i = 0; i < p->n; i++)
        track_param(o, track, p->desc[i]->name, p->ids[i], p->desc[i], p->values[i]);
    for (int k = 0; k < PATCH_MACROS; k++)
        snprintf(o->macro[track][k], PATCH_MACRO_NAME, "%s", p->macro_name[k]);
    if (p->kit[0]) {
        size_t bytes = 0;
        const uint8_t *kit = kitfile_find(p->kit, &bytes);
        if (kit) {
            render_settings(o); /* the engine is there before it gets its kit */
            synth_part_kit(o->s, track, kit, bytes);
        } else
            warn(o, "kit %s not found: %s plays without samples\n", p->kit, p->name);
    }
    return 0;
}

const char *oa_track_macro(const oa_t *o, int track, int k)
{
    return track >= 0 && track < SYNTH_PARTS && k >= 0 && k < PATCH_MACROS ? o->macro[track][k] : "";
}

int oa_note(const oa_t *o, int track, const char *name)
{
    if (track < 0 || track >= SYNTH_PARTS || !name)
        return -1;
    const engine_ops_t *e = o->engine[track];
    for (int i = 0; e && i < e->note_count; i++)
        if (strcmp(e->notes[i].name, name) == 0)
            return e->notes[i].note;
    return patch_parse_note(name, (int)strlen(name));
}

/* the value of a setting from its text: a number, or one of the descriptor's labels; clamped to its range */
static int value_of(oa_t *o, const param_desc_t *d, const char *name, const char *text, float *out)
{
    char *end;
    double v = strtod(text, &end);
    if (end == text || *end) {
        int k = 0;
        for (; d->labels && d->labels[k]; k++)
            if (strcmp(d->labels[k], text) == 0)
                break;
        if (!d->labels || !d->labels[k]) {
            size_t u = (size_t)snprintf(o->err, sizeof o->err, "%s: \"%s\" is not a value", name, text);
            for (k = 0; d->labels && d->labels[k] && u < sizeof o->err; k++)
                u += (size_t)snprintf(o->err + u, sizeof o->err - u, "%s%s", k ? ", " : " (", d->labels[k]);
            if (d->labels && u < sizeof o->err)
                snprintf(o->err + u, sizeof o->err - u, ")");
            return -1;
        }
        v = (double)d->min + k;
    }
    if (v < (double)d->min || v > (double)d->max) {
        char range[96];
        snprintf(range, sizeof range, "%g (range %g .. %g)", v, (double)d->min, (double)d->max);
        warn(o, "%s = %s: clamped\n", name, range);
        v = v < (double)d->min ? (double)d->min : (double)d->max;
    }
    *out = (float)v;
    return 0;
}

int oa_set(oa_t *o, int scope, int index, const char *name, const char *value)
{
    if (!name || !value) {
        snprintf(o->err, sizeof o->err, "a setting needs a name and a value");
        return -1;
    }
    const int tracks = scope == OA_TRACK ? SYNTH_PARTS : scope == OA_BUS ? SYNTH_MIX_BUSES : 1;
    if (scope != OA_MASTER && (index < 0 || index >= tracks)) {
        snprintf(o->err, sizeof o->err, "%s %d does not exist (%d)", scope == OA_TRACK ? "track" : "bus", index + 1, tracks);
        return -1;
    }
    float v;
    /* the mixer's own parameters, on a track or a bus */
    for (int k = 0; scope != OA_MASTER && k < MIXER_P_COUNT; k++) {
        const param_desc_t *d = &mixer_params[k];
        if (strcmp(d->name, name) != 0 && strcmp(d->role, name) != 0)
            continue;
        if (value_of(o, d, name, value, &v) != 0)
            return -1;
        synth_mix_param(o->s, scope == OA_TRACK ? SYNTH_MIX_STRIP(index) : SYNTH_MIX_BUS(index), d->id, param_to_norm(d, v));
        pushed(o);
        return 0;
    }
    const engine_ops_t *e = scope == OA_TRACK ? o->engine[index] : engine_find("va");
    if (!e) {
        snprintf(o->err, sizeof o->err, "track %d has no patch yet", index + 1);
        return -1;
    }
    catalog_param_t cp;
    const int r = catalog_lookup(e, name, &cp);
    if (r != 0 || (scope != OA_TRACK && cp.id < SYNTH_PARAM_GLOBAL) || (scope != OA_TRACK && cp.id >= SYNTH_PART_PARAM)) {
        snprintf(o->err, sizeof o->err, "%s: %s", name,
                 r == -2 ? "several parameters have this role, use the name" : scope == OA_TRACK ? "unknown parameter for this track's engine"
                                                                              : "not an effect or a master setting");
        return -1;
    }
    if (value_of(o, cp.desc, name, value, &v) != 0)
        return -1;
    if (scope == OA_TRACK)
        track_param(o, index, name, cp.id, cp.desc, v);
    else if (scope == OA_BUS) {
        if (!rack_id(cp.id)) {
            snprintf(o->err, sizeof o->err, "%s: a bus has effects, a level (mix_level) and a mute (mix_mute)", name);
            return -1;
        }
        synth_mix_param(o->s, SYNTH_MIX_BUS(index), cp.id, param_to_norm(cp.desc, v));
        pushed(o);
    } else {
        synth_set_param(o->s, cp.id, param_to_norm(cp.desc, v));
        pushed(o);
    }
    return 0;
}

void oa_midi(oa_t *o, int track, int status, int data1, int data2, int offset)
{
    if (track < 0 || track >= SYNTH_PARTS || track > 15)
        return;
    const uint8_t msg[3] = {(uint8_t)((status & 0xF0) | track), (uint8_t)(data1 & 0x7F), (uint8_t)(data2 & 0x7F)};
    synth_midi(o->s, msg, 3, offset);
}

void oa_render(oa_t *o, float *L, float *R, int n)
{
    const int k = o->ahead < n ? o->ahead : n; /* first what was rendered ahead */
    if (k > 0) {
        memcpy(L, o->held[0], (size_t)k * sizeof(float));
        memcpy(R, o->held[1], (size_t)k * sizeof(float));
        o->ahead -= k;
        memmove(o->held[0], o->held[0] + k, (size_t)o->ahead * sizeof(float));
        memmove(o->held[1], o->held[1] + k, (size_t)o->ahead * sizeof(float));
    }
    if (n > k)
        synth_render(o->s, L + k, R + k, n - k);
    o->pushed = 0;
}

void oa_live(oa_t *o, int on) { o->live = on != 0; }

int oa_ahead(const oa_t *o) { return o->ahead; }

/* a global id that a strip, a bus or the master's rack takes (the effects, with the echo's tempo division) */
static int reset_id(int id) { return synth_rack_param(id) || id == SYNTH_PARAM_DELAY_SYNC; }

static float global_default(int id)
{
    const param_desc_t *d = synth_global_param(id - SYNTH_PARAM_GLOBAL);
    return param_to_norm(d, d->def);
}

int oa_reset(oa_t *o, int scope, int index)
{
    const int count = scope == OA_TRACK ? SYNTH_PARTS : scope == OA_BUS ? SYNTH_MIX_BUSES : 1;
    if (scope < OA_TRACK || scope > OA_MASTER || (scope != OA_MASTER && (index < 0 || index >= count))) {
        snprintf(o->err, sizeof o->err, "nothing to reset there (scope %d, index %d)", scope, index);
        return -1;
    }
    if (scope == OA_MASTER) {
        synth_set_param(o->s, SYNTH_PARAM_MASTER_DB, global_default(SYNTH_PARAM_MASTER_DB));
        pushed(o);
        for (int id = SYNTH_PARAM_GLOBAL; id < SYNTH_PARAM_GLOBAL_END; id++)
            if (reset_id(id) || (id >= SYNTH_PARAM_SATURATION && id <= SYNTH_PARAM_SATURATION_TONE)) {
                synth_set_param(o->s, id, global_default(id));
                pushed(o);
            }
        return 0;
    }
    const int channel = scope == OA_TRACK ? SYNTH_MIX_STRIP(index) : SYNTH_MIX_BUS(index);
    if (scope == OA_TRACK) {
        synth_part_engine(o->s, index, SYNTH_ENGINE_NONE);
        pushed(o);
        o->engine[index] = NULL;
        o->patch_level[index] = o->level[index] = 0.0f;
        for (int k = 0; k < PATCH_MACROS; k++)
            o->macro[index][k][0] = 0;
        for (int i = 0; i < SYNTH_PART_COUNT; i++) {
            const param_desc_t *d = synth_part_param_info(i);
            const float v = SYNTH_PART_PARAM + i == SYNTH_PART_CHANNEL ? (float)(index + 1) : d->def;
            synth_part_param(o->s, index, SYNTH_PART_PARAM + i, param_to_norm(d, v));
            pushed(o);
        }
        for (int i = 0; i < SYNTH_MOD_COUNT; i++) {
            const param_desc_t *d = synth_mod_param_info(i);
            synth_part_param(o->s, index, SYNTH_MOD_PARAM + i, param_to_norm(d, d->def));
            pushed(o);
        }
    }
    for (int k = 0; k < MIXER_P_COUNT; k++) {
        synth_mix_param(o->s, channel, mixer_params[k].id, param_to_norm(&mixer_params[k], mixer_params[k].def));
        pushed(o);
    }
    for (int id = SYNTH_PARAM_GLOBAL; id < SYNTH_PARAM_GLOBAL_END; id++)
        if (reset_id(id)) {
            synth_mix_param(o->s, channel, id, global_default(id));
            pushed(o);
        }
    return 0;
}
