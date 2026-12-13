/* synth.c — public API implementation: timestamped event queue, dispatch to the current engine
 * through engine_ops_t (no engine-specific code here), block splitting, effect bus, master
 * (smoothed gain, DC blocker, soft clipper). Each instance (struct synth) carries its state and its delay/reverb
 * memory; synth_default is a static one (g_synth + g_fx_mem). The engines' read-only data (wavetables) is one
 * static arena shared by every instance (g_engine_mem). The descriptor tables are in global_params.c. */
#include "synth.h"

#define SAT_DRIVE_OFFSET_DB 8.94f /* 20 log10(2.8): the old saturation scaled the mix to its nominal peak first */
#include "synth_probe.h"

#include "core/denormal.h"
#include "core/fastmath.h"
#include "core/smooth.h"
#include "engines/engine.h"
#include "engines/registry.h"
#include "filter/dcblock.h"
#include "fx/rack.h"
#include "mix/mixer.h"
#include "mod/notefx.h"
#include "mod/partmod.h"
#include "mod/tempo.h"
#include "global_params.h"
#include "synth_debug.h"

/* Events waiting for the next block (power of 2). A whole sound pushed at once must fit: an engine (up to 165
 * parameters) plus the modulation of a part (225) plus notes; beyond it the newest events are dropped, except
 * the events that end sound, which have reserved slots. */
#ifndef SYNTH_EVQ_SIZE
#define SYNTH_EVQ_SIZE 1024 /* power of two; a target may lower it (16 bytes per event) */
#endif
_Static_assert((SYNTH_EVQ_SIZE & (SYNTH_EVQ_SIZE - 1)) == 0 && SYNTH_EVQ_SIZE >= 64, "SYNTH_EVQ_SIZE: power of two >= 64");
/* the last slots are kept for the events that end sound (note-off, sustain off, all notes / sound off): a burst
 * of parameters or notes can fill the queue, never leave a note hanging */
#define SYNTH_EVQ_RESERVE (SYNTH_EVQ_SIZE / 16)
#define SOFTCLIP_KNEE 0.5f /* linear up to -6 dBFS, then tanh up to 0 dBFS */

/* Effect memory (delay + reverb). A target overrides these and places the arena in a large RAM
 * (SDRAM / AXI SRAM) with DSP_LARGE_DATA. If it is too small, the reverb shrinks, then the delay. */
#ifndef SYNTH_FX_MAX_DELAY_S
#define SYNTH_FX_MAX_DELAY_S 2.0f
#endif
#ifndef SYNTH_FX_REVERB_SIZE
#define SYNTH_FX_REVERB_SIZE 2.0f /* the hall's; the plate uses 1.5 of it */
#endif
#ifndef SYNTH_FX_MEM_FLOATS
#define SYNTH_FX_MEM_FLOATS 640000 /* ~2.5 MB: the 2 s stereo delay, the hall and the shimmer and tape lines, in full up
                                     * to 96 kHz (above, the delay shrinks); a board sets less (its own 48 kHz) */
#endif
/* Engine arena: read-only data of the engines that declare shared_floats (wavetables: ~11.8 MB with the
 * 9 factory tables of 32 frames). A board lowers it (fewer tables are built) and places it in SDRAM. */
#ifndef SYNTH_ENGINE_MEM_FLOATS
#define SYNTH_ENGINE_MEM_FLOATS 2965000
#endif
#ifndef DSP_LARGE_DATA
#define DSP_LARGE_DATA
#endif

enum { EV_MIDI = 0, EV_PARAM, EV_ENGINE, EV_MIX };
#define SWITCH_BLOCKS 16 /* an engine switch waits this many blocks at most for its voices' 3 ms fade */

typedef struct {
    uint32_t time; /* in samples, synth_render clock */
    uint8_t type, len, part; /* part: a mixer channel for EV_MIX */
    uint8_t data[3];
    int16_t id;
    float value;
} synth_event_t;

/* offsets in semitones from equal temperament, by degree above the root (computed from the exact ratios) */
static const float tuning_tables[4][12] = {
    {0.0000f, 0.1173f, 0.0391f, 0.1564f, -0.1369f, -0.0196f, -0.0978f, 0.0196f, 0.1369f, -0.1564f, 0.1760f, -0.1173f},
    {0.0000f, 0.1369f, 0.0391f, -0.0587f, 0.0782f, -0.0196f, 0.1173f, 0.0196f, -0.0782f, 0.0587f, -0.0391f, 0.0978f},
    {0.0000f, -0.2395f, -0.0684f, 0.1026f, -0.1369f, 0.0342f, -0.2053f, -0.0342f, 0.1369f, -0.1026f, 0.0684f, -0.1711f},
    {0.0000f, -0.0978f, -0.0782f, -0.0587f, -0.0977f, -0.0195f, -0.1173f, -0.0391f, -0.0782f, -0.1173f, -0.0391f, -0.0782f},
};

typedef struct {
    int engine; /* SYNTH_ENGINE_NONE = off */
    const engine_ops_t *ops;
    int switching, next_engine; /* switching: blocks waited for the old voices to fade (0: none) */
    float p[SYNTH_PART_COUNT]; /* mixer strip (physical values) */
    smooth_t gain;
    float gain_prev;
    uint8_t sounding_note[128]; /* note sent to the engine for each received note (0xFF: none): transpose-safe note-offs */
    int16_t mpe_note[16];       /* MPE: note playing on each channel (-1: none) */
    float mpe_val[16][3];       /* MPE: last bend, pressure, slide received on each channel */
    partmod_t mod;              /* macros, LFOs, MSEGs, routes */
    notefx_t nfx;               /* chord, scale, arpeggiator, random: between the keys and the engine */
    const uint8_t *kit;         /* sample kit (synth_part_kit), NULL none */
    size_t kit_bytes;
    engine_state_t eng;
} synth_part_t;

struct synth {
    float sr;
    float *fx_mem; /* delay and reverb memory: SYNTH_FX_MEM_FLOATS */
    synth_part_t part[SYNTH_PARTS];

    synth_event_t evq[SYNTH_EVQ_SIZE];
    uint32_t ev_head, ev_count, ev_dropped;
    uint32_t time_served;   /* samples handed to the caller */
    uint32_t time_rendered; /* start of the next block to compute */

    float outL[SYNTH_BLOCK], outR[SYNTH_BLOCK];
    int out_pos;

    rack_t fx; /* the effect rack */
    mixer_t *mix; /* strips and buses around the parts (synth_mixer_attach), NULL none */
    tempo_t tempo;
    int delay_sync; /* division index, 0 = off */
    int tuning, tuning_root;
    float tune_cents[12], tuning_st[12];
    float a4_hz;
    float master_db;
    int sat_on; /* the old master saturation is on: it drives the rack's distortion */
    /* the master level and effects as last set (normalized): what a macro target returns them to */
    synth_hold_t hold;
    smooth_t master;
    float master_prev;
    dcblock_t dc[2];
    uint32_t nan_count;
};

static DSP_FAST_DATA synth_t g_synth;
static DSP_LARGE_DATA float g_fx_mem[SYNTH_FX_MEM_FLOATS];
static DSP_LARGE_DATA float g_engine_mem[SYNTH_ENGINE_MEM_FLOATS];
static int g_engine_mem_built; /* the shared data does not depend on the sample rate: built once */

/* Memory of engine id inside g_engine_mem (engines take consecutive slices; the last ones may get less). */
static float *engine_mem(int id, size_t *floats)
{
    size_t off = 0;
    for (int i = 0; i < id; i++)
        off += engine_registry[i] ? engine_registry[i]->shared_floats : 0;
    const size_t want = engine_registry[id]->shared_floats;
    *floats = off >= SYNTH_ENGINE_MEM_FLOATS ? 0 : (want < SYNTH_ENGINE_MEM_FLOATS - off ? want : SYNTH_ENGINE_MEM_FLOATS - off);
    return g_engine_mem + (off < SYNTH_ENGINE_MEM_FLOATS ? off : 0);
}

/* ---------------- parts and engines ---------------- */

/* the engine of pt from its init: per-voice modulation, shared tables, kit */
static void engine_boot(synth_t *s, synth_part_t *pt)
{
    pt->ops->init(&pt->eng, s->sr);
    vpoly_set_vmod(pt->ops->poly(&pt->eng), &pt->mod.vcfg); /* per-voice modulation, microtuning, MPE */
    if (pt->ops->shared_attach) {
        size_t floats;
        float *mem = engine_mem(pt->engine, &floats);
        pt->ops->shared_attach(&pt->eng, mem, floats);
    }
    if (pt->ops->kit)
        pt->ops->kit(&pt->eng, pt->kit, pt->kit_bytes);
}

/* the engine a fresh synth plays: va, or the first one this build has */
static int default_engine(void)
{
    if (engine_registry[SYNTH_ENGINE_VA])
        return SYNTH_ENGINE_VA;
    for (int i = 0; i < SYNTH_ENGINE_COUNT; i++)
        if (engine_registry[i])
            return i;
    return SYNTH_ENGINE_NONE;
}

static void engine_start(synth_t *s, synth_part_t *pt, int id)
{
    for (int k = 0; k < 128; k++)
        pt->sounding_note[k] = 0xFF;
    notefx_reset(&pt->nfx);
    pt->engine = id;
    if (id < 0) {
        pt->ops = 0;
        partmod_engine(&pt->mod, 0);
        return;
    }
    pt->ops = engine_registry[id];
    partmod_engine(&pt->mod, pt->ops);
    engine_boot(s, pt);
}

/* A part whose output was not finite (NaN or Inf: a numerical bug in an engine): its engine starts again from
 * a clean state with the values it had (the modulation layer keeps them), so the sound comes back at the next
 * note instead of the part, and the effects it feeds, staying broken until the next synth_init. */
static void part_recover(synth_t *s, synth_part_t *pt)
{
    for (int k = 0; k < 128; k++)
        pt->sounding_note[k] = 0xFF;
    notefx_reset(&pt->nfx);
    engine_boot(s, pt);
    for (int i = 0; i < pt->ops->param_count && i < PM_ENGINE_PARAMS; i++)
        pt->ops->set_param(&pt->eng, i, pt->mod.cur[i]);
    s->nan_count++;
}

static void part_init(synth_t *s, int k)
{
    synth_part_t *pt = &s->part[k];
    for (int i = 0; i < SYNTH_PART_COUNT; i++)
        pt->p[i] = synth_part_param_info(i)->def;
    pt->p[SYNTH_PART_CHANNEL - SYNTH_PART_PARAM] = k == 0 ? 0.0f : (float)(k + 1);
    smooth_init(&pt->gain, 0.005f, s->sr / (float)SYNTH_BLOCK, 1.0f);
    pt->gain_prev = 1.0f;
    pt->switching = 0;
    partmod_init(&pt->mod, s->sr, 0x5EED0u + (uint32_t)k);
    notefx_init(&pt->nfx, s->sr, 0xA4F0u + (uint32_t)k);
    pt->kit = 0;
    pt->kit_bytes = 0;
    for (int c = 0; c < 16; c++)
        pt->mpe_note[c] = -1, pt->mpe_val[c][0] = pt->mpe_val[c][1] = pt->mpe_val[c][2] = 0.0f;
    engine_start(s, pt, k == 0 ? default_engine() : SYNTH_ENGINE_NONE);
    pt->next_engine = pt->engine;
}

static inline float part_p(const synth_part_t *pt, int id) { return pt->p[id - SYNTH_PART_PARAM]; }

/* Does part pt take this channel voice message? */
static int part_listens(const synth_part_t *pt, int channel)
{
    const int ch = (int)part_p(pt, SYNTH_PART_CHANNEL);
    return pt->ops && !pt->switching && (ch == 0 || ch == channel + 1 || part_p(pt, SYNTH_PART_MPE) > 0.5f);
}

/* the part forgets its held notes: what it sends to the engine, the MPE channels, the note effects (a latched
 * arpeggio), the modulation's count of held keys */
static void part_forget_notes(synth_part_t *pt)
{
    for (int k = 0; k < 128; k++)
        pt->sounding_note[k] = 0xFF;
    for (int c = 0; c < 16; c++) /* MPE: no channel owns a note any more */
        pt->mpe_note[c] = -1;
    notefx_reset(&pt->nfx);
    partmod_all_notes_off(&pt->mod);
}

static void part_notes_off(synth_part_t *pt)
{
    vpoly_all_notes_off(pt->ops->poly(&pt->eng));
    part_forget_notes(pt);
}

/* a note out of the note effects, to the engine (on: at `offset` samples into the block) */
static void part_emit(void *ctx, int note, float v, int on, int offset)
{
    synth_part_t *pt = ctx;
    vpoly_t *poly = pt->ops->poly(&pt->eng);
    if (on) {
        const int was = poly->onset;
        poly->onset = offset;
        partmod_note_on(&pt->mod, note, v);
        vpoly_note_on(poly, note, v);
        poly->onset = was;
    } else {
        vpoly_note_off(poly, note);
        partmod_note_off(&pt->mod);
    }
}

/* the note effects' settings, from the part's parameters */
static void part_notefx(synth_part_t *pt)
{
    const notefx_cfg_t c = {
        .transpose = (int)part_p(pt, SYNTH_PART_TRANSPOSE),
        .chord = (int)part_p(pt, SYNTH_PART_CHORD),
        .scale = (int)part_p(pt, SYNTH_PART_SCALE),
        .root = (int)part_p(pt, SYNTH_PART_SCALE_ROOT),
        .arp = (int)part_p(pt, SYNTH_PART_ARP),
        .rate = (int)part_p(pt, SYNTH_PART_ARP_RATE),
        .octaves = (int)part_p(pt, SYNTH_PART_ARP_OCTAVES),
        .gate = part_p(pt, SYNTH_PART_ARP_GATE),
        .hold = part_p(pt, SYNTH_PART_ARP_HOLD) > 0.5f,
        .random = part_p(pt, SYNTH_PART_RANDOM) > 0.5f,
        .rnd_velocity = part_p(pt, SYNTH_PART_RANDOM_VELOCITY),
        .rnd_skip = part_p(pt, SYNTH_PART_RANDOM_SKIP),
        .rnd_pitch = part_p(pt, SYNTH_PART_RANDOM_PITCH),
        .dynamics = part_p(pt, SYNTH_PART_DYNAMICS) > 0.5f,
        .vel_gain = part_p(pt, SYNTH_PART_VELOCITY_GAIN),
        .vel_compress = part_p(pt, SYNTH_PART_VELOCITY_COMPRESS),
        .vel_curve = part_p(pt, SYNTH_PART_VELOCITY_CURVE),
        .vel_min = part_p(pt, SYNTH_PART_VELOCITY_MIN),
        .vel_max = part_p(pt, SYNTH_PART_VELOCITY_MAX),
    };
    if (pt->ops)
        notefx_set(&pt->nfx, &c, part_emit, pt);
    else
        pt->nfx.c = c;
}

/* MPE expression on a member channel (2..16): goes to the note playing there. what: -1 bend, or VM_SRC_*. */
/* Sets the base value of an engine parameter (0..1): a realtime one glides to it through partmod_block, which
 * also adds its modulation; the others reach the engine at once. */
static void part_engine_param(synth_part_t *pt, int id, float value)
{
    if (!pt->ops || id < 0 || id >= pt->ops->param_count)
        return;
    const int sounding = vpoly_active_count(pt->ops->poly(&pt->eng)) > 0;
    if (!partmod_base(&pt->mod, pt->ops, id, value, sounding))
        pt->ops->set_param(&pt->eng, id, value);
}

static void mpe_expression(synth_part_t *pt, int channel, int what, float value)
{
    pt->mpe_val[channel][what < 0 ? 0 : what == VM_SRC_PRESSURE ? 1 : 2] = value;
    if (pt->mpe_note[channel] >= 0)
        vpoly_expression(pt->ops->poly(&pt->eng), pt->mpe_note[channel], what, value);
}

static void part_midi(synth_part_t *pt, int channel, int type, int d1, int d2, int len)
{
    const int mpe = part_p(pt, SYNTH_PART_MPE) > 0.5f && channel > 0; /* channel 1 stays global */
    const float v = (float)d2 * (1.0f / 127.0f);
    const engine_ops_t *o = pt->ops;
    vpoly_t *poly = o->poly(&pt->eng);

    switch (type) {
    case 0x90:
        if (len < 3)
            return;
        if (d2 > 0) {
            if (d1 < (int)part_p(pt, SYNTH_PART_KEY_LO) || d1 > (int)part_p(pt, SYNTH_PART_KEY_HI))
                return;
            const float vel = notefx_velocity(&pt->nfx.c, v); /* the dynamics first */
            if (!mpe && notefx_active(&pt->nfx.c)) { /* through the note effects */
                notefx_note_on(&pt->nfx, d1, vel, poly->onset, part_emit, pt);
                return;
            }
            const int note = d1 + (int)part_p(pt, SYNTH_PART_TRANSPOSE);
            if (note < 0 || note > 127)
                return;
            if (pt->sounding_note[d1] != 0xFF && !mpe) { /* (MPE: another finger on this key, it shares the voice) */
                if (pt->sounding_note[d1] != note)
                    vpoly_note_off(poly, pt->sounding_note[d1]); /* transposition changed while held */
                partmod_note_off(&pt->mod);
            }
            pt->sounding_note[d1] = (uint8_t)note;
            partmod_note_on(&pt->mod, note, vel);
            vpoly_note_on(poly, note, vel);
            if (mpe) { /* the expression sent before the note belongs to it */
                pt->mpe_note[channel] = (int16_t)note;
                vpoly_expression(poly, note, -1, pt->mpe_val[channel][0]);
                vpoly_expression(poly, note, VM_SRC_PRESSURE, pt->mpe_val[channel][1]);
                vpoly_expression(poly, note, VM_SRC_SLIDE, pt->mpe_val[channel][2]);
            }
            return;
        }
        /* velocity 0 = note-off */
        /* fallthrough */
    case 0x80:
        if (len >= 3 && mpe) { /* MPE: the note of this channel; released once no other finger holds its key */
            const int note = pt->mpe_note[channel];
            if (note < 0)
                return;
            pt->mpe_note[channel] = -1;
            partmod_note_off(&pt->mod);
            for (int c = 0; c < 16; c++)
                if (pt->mpe_note[c] == note)
                    return;
            vpoly_note_off(poly, note);
            if (pt->sounding_note[d1] == note)
                pt->sounding_note[d1] = 0xFF;
            return;
        }
        if (len >= 3 && pt->sounding_note[d1] != 0xFF) {
            vpoly_note_off(poly, pt->sounding_note[d1]);
            pt->sounding_note[d1] = 0xFF;
            partmod_note_off(&pt->mod);
        } else if (len >= 3 && !mpe)
            notefx_note_off(&pt->nfx, d1, part_emit, pt); /* a key played through the note effects */
        return;
    case 0xB0:
        if (len < 3)
            return;
        if (mpe && d1 == 74) { /* MPE slide */
            mpe_expression(pt, channel, VM_SRC_SLIDE, v);
            return;
        }
        switch (d1) {
        case 1:
            partmod_midi_source(&pt->mod, PM_SRC_WHEEL, v);
            if (o->mod_wheel)
                o->mod_wheel(&pt->eng, v);
            return;
        case 64: vpoly_sustain(poly, d2 >= 64); return;
        case 120: vpoly_all_sound_off(poly), part_forget_notes(pt); return; /* silent at once, nothing held */
        case 123: part_notes_off(pt); return;
        default: {
            const int mac = partmod_macro_cc(&pt->mod, d1); /* a macro's CC (macro<k>_cc) comes first */
            if (mac >= 0) {
                partmod_set(&pt->mod, PM_MACRO(mac), v);
                return;
            }
        }
            for (int i = 0; i < o->cc_count; i++) /* the engine's declared CC map: like a parameter set */
                if (o->cc_map[i].cc == d1)
                    part_engine_param(pt, o->cc_map[i].param, v);
            return;
        }
    case 0xE0:
        if (len >= 3) {
            const float bend = (float)(((d2 << 7) | d1) - 8192) * (1.0f / 8192.0f); /* 14 bits */
            if (mpe) {
                mpe_expression(pt, channel, -1, bend);
                return;
            }
            partmod_midi_source(&pt->mod, PM_SRC_BEND, bend);
            if (o->pitch_bend) /* NULL: an engine that does not bend (its routes still can) */
                o->pitch_bend(&pt->eng, bend);
        }
        return;
    case 0xD0: /* channel pressure (MPE: the note's pressure) */
        if (mpe) {
            mpe_expression(pt, channel, VM_SRC_PRESSURE, (float)d1 * (1.0f / 127.0f));
            return;
        }
        partmod_midi_source(&pt->mod, PM_SRC_AFTERTOUCH, (float)d1 * (1.0f / 127.0f));
        return;
    case 0xA0: /* polyphonic pressure: the part follows the last key that moved */
        if (len >= 3)
            partmod_midi_source(&pt->mod, PM_SRC_AFTERTOUCH, v);
        return;
    default:
        return; /* program change: later */
    }
}

static void global_set(synth_t *s, int id, float norm);

static void handle_midi(synth_t *s, const uint8_t *m, int len, uint32_t time)
{
    switch (m[0]) { /* real-time: transport and clock */
    case 0xF8: tempo_clock(&s->tempo, time); return;
    case 0xFA: tempo_start(&s->tempo); return;
    case 0xFB: tempo_continue(&s->tempo); return;
    case 0xFC: tempo_stop(&s->tempo); return;
    default: break;
    }
    if (m[0] >= 0xF0)
        return;
    const int type = m[0] & 0xF0, channel = m[0] & 0x0F;
    const int d1 = len > 1 ? (m[1] & 0x7F) : 0;
    const int d2 = len > 2 ? (m[2] & 0x7F) : 0;
    const float v = (float)d2 * (1.0f / 127.0f);
    if (type == 0xB0 && len >= 3) { /* effect-bus CCs act once, whatever the channel */
        switch (d1) {
        case 69: global_set(s, SYNTH_PARAM_REVERB_FREEZE, d2 >= 64 ? 1.0f : 0.0f); return;
        case 91: global_set(s, SYNTH_PARAM_REVERB_MIX, v); return;
        case 93:
            if (s->fx.p[RACK_P_CHORUS_MODE] < 0.5f && d2 > 0) /* turning the chorus up switches it on */
                global_set(s, SYNTH_PARAM_CHORUS_MODE, 0.75f /* I+II */);
            global_set(s, SYNTH_PARAM_CHORUS_MIX, v);
            return;
        case 94: global_set(s, SYNTH_PARAM_DELAY_MIX, v); return;
        default: break;
        }
    }
    for (int k = 0; k < SYNTH_PARTS; k++)
        if (part_listens(&s->part[k], channel))
            part_midi(&s->part[k], channel, type, d1, d2, len);
}

static void part_set(synth_part_t *pt, int id, float value)
{
    if (id >= SYNTH_PART_PARAM && id < SYNTH_PART_PARAM_END) {
        const int i = id - SYNTH_PART_PARAM;
        const float old_ch = pt->p[SYNTH_PART_CHANNEL - SYNTH_PART_PARAM];
        pt->p[i] = param_from_norm(synth_part_param_info(i), value);
        if (pt->ops && (id == SYNTH_PART_CHANNEL ? pt->p[i] != old_ch : id == SYNTH_PART_MUTE && pt->p[i] > 0.5f))
            part_notes_off(pt); /* no stuck notes when re-routed or muted */
        partmod_mpe(&pt->mod, part_p(pt, SYNTH_PART_MPE) > 0.5f, part_p(pt, SYNTH_PART_MPE_BEND));
        if (id == SYNTH_PART_TRANSPOSE || id >= SYNTH_PART_CHORD)
            part_notefx(pt);
    } else if (id >= SYNTH_MOD_PARAM && id < SYNTH_MOD_PARAM + PM_COUNT) {
        partmod_set(&pt->mod, id - SYNTH_MOD_PARAM, value);
    } else if (id >= 0 && id < SYNTH_PARAM_GLOBAL) {
        part_engine_param(pt, id, value);
    }
}

/* ---------------- microtuning ---------------- */

static void tuning_apply(synth_t *s)
{
    /* concert pitch as one offset on every degree (log2 once per change, never per sample) */
    const float a4_st = s->a4_hz == 440.0f ? 0.0f : 12.0f * fm_log2(s->a4_hz * (1.0f / 440.0f));
    for (int k = 0; k < 12; k++)
        s->tuning_st[k] = a4_st + (s->tuning == 5   ? 0.01f * s->tune_cents[k]
                                   : s->tuning > 0 ? tuning_tables[s->tuning - 1][k]
                                                   : 0.0f);
    const int plain = s->tuning == 0 && a4_st == 0.0f; /* equal at 440: no offset at all (bit-exact plain path) */
    for (int k = 0; k < SYNTH_PARTS; k++)
        partmod_tuning(&s->part[k].mod, plain ? 0 : s->tuning_st, s->tuning_root);
}

static void tuning_set(synth_t *s, int id, float v)
{
    if (id == SYNTH_PARAM_TUNING)
        s->tuning = (int)v;
    else if (id == SYNTH_PARAM_TUNING_ROOT)
        s->tuning_root = (int)v;
    else if (id == SYNTH_PARAM_A4_HZ)
        s->a4_hz = v;
    else
        s->tune_cents[id - SYNTH_PARAM_TUNE_0] = v;
    tuning_apply(s);
}

/* ---------------- event queue ---------------- */

/* an event that ends sound: note-off (or note-on velocity 0), sustain pedal up, all sound / notes off */
static int ev_ends_sound(const synth_event_t *ev)
{
    if (ev->type != EV_MIDI || ev->len < 3)
        return 0;
    const uint8_t st = ev->data[0] & 0xF0u;
    return st == 0x80u || (st == 0x90u && ev->data[2] == 0) ||
           (st == 0xB0u && ((ev->data[1] == 64 && ev->data[2] < 64) || ev->data[1] == 120 || ev->data[1] == 123));
}

static void ev_push(synth_t *s, const synth_event_t *ev)
{
    const uint32_t room = ev_ends_sound(ev) ? SYNTH_EVQ_SIZE : SYNTH_EVQ_SIZE - SYNTH_EVQ_RESERVE;
    if (s->ev_count >= room) {
        s->ev_dropped++;
        return;
    }
    s->evq[(s->ev_head + s->ev_count) & (SYNTH_EVQ_SIZE - 1)] = *ev;
    s->ev_count++;
}

static int any_switching(const synth_t *s)
{
    for (int k = 0; k < SYNTH_PARTS; k++)
        if (s->part[k].switching)
            return 1;
    return 0;
}

/* the master level or an effect parameter (id SYNTH_PARAM_MASTER_DB .. the effect bus), normalized */
static void global_apply(synth_t *s, int id, float norm)
{
    if (id == SYNTH_PARAM_MASTER_DB)
        s->master_db = param_from_norm(synth_global_param(SYNTH_PARAM_MASTER_DB - SYNTH_PARAM_GLOBAL), norm);
    else if (id >= SYNTH_PARAM_SATURATION && id <= SYNTH_PARAM_SATURATION_TONE) {
        /* the master's saturation of older patches and of the API: the rack's distortion in that mode, all wet, its
         * drive 9 dB higher and its level 9 dB lower (the saturation scaled the mix up to a voice's peak and back) */
        float sat[3]; /* mode, drive, tone: the one being set from norm (a macro may hold it), the others as set */
        for (int k = 0; k < 3; k++) {
            const int g = SYNTH_PARAM_SATURATION - SYNTH_PARAM_GLOBAL + k;
            sat[k] = param_from_norm(synth_global_param(g), SYNTH_PARAM_SATURATION + k == id ? norm : s->hold.base[g]);
        }
        const int mode = (int)sat[0];
        static const int ids[5] = {SYNTH_PARAM_DRIVE_MODE, SYNTH_PARAM_DRIVE_AMOUNT, SYNTH_PARAM_DRIVE_TONE,
                                   SYNTH_PARAM_DRIVE_MIX, SYNTH_PARAM_DRIVE_LEVEL};
        const float phys[5] = {(float)(mode > 0 ? mode - 1 : 0), dsp_minf(sat[1] + SAT_DRIVE_OFFSET_DB, 36.0f), sat[2],
                               mode > 0 ? 1.0f : 0.0f, -SAT_DRIVE_OFFSET_DB};
        /* as if the distortion's own settings were set: their base follows (a macro on them, once released, comes
         * back to these) and one a macro holds stays the macro's. Off, it leaves the distortion alone, but for
         * switching it off (its mix to 0) when it was the saturation that had switched it on. */
        const int was = s->sat_on;
        s->sat_on = mode > 0;
        for (int k = 0; k < 5; k++) {
            if (mode == 0 && (!was || ids[k] != SYNTH_PARAM_DRIVE_MIX))
                continue;
            const int g = ids[k] - SYNTH_PARAM_GLOBAL, r = rack_index(ids[k]);
            s->hold.base[g] = param_to_norm(&rack_params[r], phys[k]);
            if (!s->hold.held[g])
                rack_set_param(&s->fx, r, s->hold.base[g]);
        }
    } else
        synth_rack_apply(&s->fx, id, norm);
}

/* a new value for the master or an effect (event, effect CC): kept as the base, applied unless a macro holds it */
static void global_set(synth_t *s, int id, float norm)
{
    if (synth_hold_set(&s->hold, id, norm))
        global_apply(s, id, norm);
}

static void master_apply(void *ctx, int id, float norm) { global_apply((synth_t *)ctx, id, norm); }
static void strip_apply(void *ctx, int id, float norm) { synth_rack_apply((rack_t *)ctx, id, norm); }
static int master_param(int id) { return !synth_rack_param(id); }

/* Macro targets and routes on the master and the effects (several parts or macros add their travel; routes add
 * their offset, an LFO or an MSEG moving an effect): applied once per block on top of the value last set, which
 * comes back when nothing moves it any more. With a mixer, the effects a part's macros move are those of its own
 * strip, where its patch put them; only the master level and the old saturation stay shared. */
static void global_targets(synth_t *s)
{
    enum { G = SYNTH_GLOBAL_COUNT };
    float val[G], off[G];
    uint8_t set[G], routed[G];
    for (int g = 0; g < G; g++)
        off[g] = 0.0f, set[g] = routed[g] = 0;
    for (int k = 0; k < SYNTH_PARTS; k++)
        if (s->part[k].ops)
            partmod_global_targets(&s->part[k].mod, s->hold.base, val, set, off, routed);
    synth_hold_step(&s->hold, val, set, off, routed, s->mix ? master_param : NULL, master_apply, s);
    if (!s->mix)
        return;
    for (int k = 0; k < SYNTH_PARTS; k++) {
        mixer_chan_t *ch = &s->mix->ch[k];
        const partmod_t *pm = s->part[k].ops ? &s->part[k].mod : NULL;
        if (!ch->hold.n_held && (!pm || (!pm->n_maps && !pm->n_routes)))
            continue;
        for (int g = 0; g < G; g++)
            off[g] = 0.0f, set[g] = routed[g] = 0;
        if (pm)
            partmod_global_targets(pm, ch->hold.base, val, set, off, routed);
        synth_hold_step(&ch->hold, val, set, off, routed, synth_rack_param, strip_apply, &ch->fx);
    }
}

/* Applies, in arrival order, the events due before the end of the block starting at t0. */
static void set_onset(synth_t *s, int at)
{
    for (int k = 0; k < SYNTH_PARTS; k++)
        if (s->part[k].ops && s->part[k].ops->poly)
            s->part[k].ops->poly(&s->part[k].eng)->onset = at;
}

static void ev_process(synth_t *s, uint32_t t0)
{
    while (s->ev_count > 0 && !any_switching(s)) {
        const synth_event_t *ev = &s->evq[s->ev_head];
        if ((int32_t)(ev->time - t0) >= SYNTH_BLOCK)
            break; /* not due yet: keep the order */
        if (ev->type == EV_MIX) { /* (its part is a channel number) */
            if (s->mix)
                mixer_set(s->mix, ev->part, ev->id, ev->value);
            s->ev_head = (s->ev_head + 1) & (SYNTH_EVQ_SIZE - 1);
            s->ev_count--;
            continue;
        }
        synth_part_t *pt = &s->part[ev->part];
        switch (ev->type) {
        case EV_MIDI: {
            /* the event's sample in this block, for the engines that start notes on it (vpoly_t.onset) */
            const int32_t at = (int32_t)(ev->time - t0);
            set_onset(s, at > 0 ? (int)at : 0);
            handle_midi(s, ev->data, ev->len, ev->time);
            set_onset(s, 0);
            break;
        }
        case EV_PARAM:
            if (pm_global_target(ev->id))
                global_set(s, ev->id, ev->value);
            else if (ev->id == SYNTH_PARAM_TEMPO)
                tempo_set_bpm(&s->tempo, param_from_norm(synth_global_param(SYNTH_PARAM_TEMPO - SYNTH_PARAM_GLOBAL), ev->value));
            else if (ev->id == SYNTH_PARAM_CLOCK)
                tempo_set_external(&s->tempo, (int)param_from_norm(synth_global_param(SYNTH_PARAM_CLOCK - SYNTH_PARAM_GLOBAL), ev->value));
            else if (ev->id == SYNTH_PARAM_DELAY_SYNC)
                s->delay_sync = (int)param_from_norm(synth_global_param(SYNTH_PARAM_DELAY_SYNC - SYNTH_PARAM_GLOBAL), ev->value);
            else if (ev->id >= SYNTH_PARAM_TUNING && ev->id < SYNTH_PARAM_GLOBAL_END)
                tuning_set(s, ev->id, param_from_norm(synth_global_param(ev->id - SYNTH_PARAM_GLOBAL), ev->value));
            else
                part_set(pt, ev->id, ev->value);
            break;
        case EV_ENGINE:
            if (ev->id != pt->engine) {
                if (pt->ops && vpoly_active_count(pt->ops->poly(&pt->eng)) > 0) {
                    /* the voices fade out as stolen ones do (3 ms), then the switch (see render_block) */
                    vpoly_all_sound_off(pt->ops->poly(&pt->eng));
                    pt->switching = 1;
                    pt->next_engine = ev->id;
                } else {
                    engine_start(s, pt, ev->id);
                }
            }
            break;
        default:
            break;
        }
        s->ev_head = (s->ev_head + 1) & (SYNTH_EVQ_SIZE - 1);
        s->ev_count--;
    }
}

/* ---------------- master ---------------- */

static inline float softclip(float x)
{
    const float a = dsp_absf(x);
    if (a <= SOFTCLIP_KNEE)
        return x;
    const float y = SOFTCLIP_KNEE + (1.0f - SOFTCLIP_KNEE) * fm_tanh((a - SOFTCLIP_KNEE) * (1.0f / (1.0f - SOFTCLIP_KNEE)));
    return x < 0.0f ? -y : y;
}

/* The effects and the master filters got a non-finite value: emptied (delay lines, reverb), settings kept. */
static void fx_recover(synth_t *s)
{
    rack_recover(&s->fx, s->fx_mem, SYNTH_FX_MEM_FLOATS, SYNTH_FX_MAX_DELAY_S, SYNTH_FX_REVERB_SIZE);
    dcblock_reset(&s->dc[0]);
    dcblock_reset(&s->dc[1]);
    s->nan_count++;
}

/* Part pt as its engine gives it, into L and R: its note effects and modulation for this block, its voices (checked:
 * silent if not finite), and its engine switched once the old one has faded. */
static DSP_FAST_CODE void part_raw(synth_t *s, synth_part_t *pt, float *L, float *R)
{
    const int n = SYNTH_BLOCK;
    for (int i = 0; i < n; i++)
        L[i] = R[i] = 0.0f;
    if (!pt->switching) /* the arpeggiator's steps of this block reach the engine before it renders */
        notefx_block(&pt->nfx, s->tempo.bpm, n, part_emit, pt);
    partmod_block(&pt->mod, &s->tempo, n, pt->ops, &pt->eng);
    if (pt->ops->tempo)
        pt->ops->tempo(&pt->eng, s->tempo.bpm, s->tempo.beat);
    pt->ops->render(&pt->eng, L, R);
    if (!dsp_block_finite(L, R, n)) { /* every build: one bad voice must not silence the synth for good */
        for (int i = 0; i < n; i++)
            L[i] = R[i] = 0.0f;
        part_recover(s, pt);
    }
    if (pt->switching && (vpoly_active_count(pt->ops->poly(&pt->eng)) == 0 || ++pt->switching > SWITCH_BLOCKS)) {
        /* the old engine's voices have faded out (or it is too long: a last block's fade), then the switch (the
         * effects keep their tails) */
        if (pt->switching > SWITCH_BLOCKS) {
            dsp_ramp_mul(L, 1.0f, 0.0f, n);
            dsp_ramp_mul(R, 1.0f, 0.0f, n);
        }
        engine_start(s, pt, pt->next_engine);
        pt->switching = 0;
    }
}

/* Mixes a part's block: its fader, then send x signal into (busL, busR), (1 - send) x signal into (dryL, dryR).
 * Returns 1 if something went around the bus. */
static DSP_FAST_CODE int part_mix(synth_part_t *pt, float send, const float *L, const float *R, float *busL,
                                  float *busR, float *dryL, float *dryR)
{
    const int n = SYNTH_BLOCK;
    /* level (smoothed, mute = silent) and balance: centre keeps both sides at gain 1 */
    const float target = part_p(pt, SYNTH_PART_MUTE) > 0.5f ? 0.0f : fm_db2lin(part_p(pt, SYNTH_PART_LEVEL));
    const float g0 = pt->gain_prev, g1 = smooth_next(&pt->gain, target);
    pt->gain_prev = g1;
    const float pan = part_p(pt, SYNTH_PART_PAN);
    const float bl = pan > 0.0f ? 1.0f - pan : 1.0f, br = pan < 0.0f ? 1.0f + pan : 1.0f;
    const float dg = (g1 - g0) / (float)n;
    float g = g0;
    if (send >= 1.0f) {
        for (int i = 0; i < n; i++) {
            g += dg;
            busL[i] += L[i] * (g * bl);
            busR[i] += R[i] * (g * br);
        }
        return 0;
    }
    const float dry = 1.0f - send;
    for (int i = 0; i < n; i++) {
        g += dg;
        const float l = L[i] * (g * bl), r = R[i] * (g * br);
        busL[i] += send * l, busR[i] += send * r;
        dryL[i] += dry * l, dryR[i] += dry * r;
    }
    return 1;
}

/* Renders part pt and mixes it (no mixer): returns 1 if something went around the bus. */
static DSP_FAST_CODE int part_render(synth_t *s, synth_part_t *pt, float *busL, float *busR, float *dryL, float *dryR)
{
    float L[SYNTH_BLOCK], R[SYNTH_BLOCK];
    part_raw(s, pt, L, R);
    return part_mix(pt, part_p(pt, SYNTH_PART_FX_SEND), L, R, busL, busR, dryL, dryR);
}

/* The parts through the mixer: every part rendered first (the keys), then each through its strip's rack, its fader,
 * and to a bus or the master; the buses join the master's input. Returns 1 if something went around the bus. */
static DSP_FAST_CODE int parts_mixed(synth_t *s, float *busL, float *busR, float *dryL, float *dryR)
{
    const int n = SYNTH_BLOCK;
    mixer_t *m = s->mix;
    int has_dry = 0;
    mixer_begin(m, &s->tempo);
    for (int k = 0; k < SYNTH_PARTS; k++)
        if (s->part[k].ops)
            part_raw(s, &s->part[k], mixer_raw(m, k, 0), mixer_raw(m, k, 1));
    for (int k = 0; k < SYNTH_PARTS; k++) {
        synth_part_t *pt = &s->part[k];
        if (!pt->ops)
            continue;
        float L[SYNTH_BLOCK], R[SYNTH_BLOCK], fl[SYNTH_BLOCK], fr[SYNTH_BLOCK];
        mixer_strip(m, k, L, R);
        for (int i = 0; i < n; i++)
            fl[i] = fr[i] = 0.0f;
        part_mix(pt, 1.0f, L, R, fl, fr, NULL, NULL); /* the fader alone, into fl and fr */
        if (!mixer_route(m, k, fl, fr))
            continue;
        const float send = part_p(pt, SYNTH_PART_FX_SEND); /* to the master, as without the mixer */
        if (send >= 1.0f) {
            for (int i = 0; i < n; i++)
                busL[i] += fl[i], busR[i] += fr[i];
        } else {
            const float dry = 1.0f - send;
            for (int i = 0; i < n; i++) {
                busL[i] += send * fl[i], busR[i] += send * fr[i];
                dryL[i] += dry * fl[i], dryR[i] += dry * fr[i];
            }
            has_dry = 1;
        }
    }
    mixer_buses(m, busL, busR);
    return has_dry;
}

static DSP_FAST_CODE void render_block(synth_t *s)
{
    const int n = SYNTH_BLOCK;
    float *L = s->outL, *R = s->outR;
    float dryL[SYNTH_BLOCK], dryR[SYNTH_BLOCK];

    ev_process(s, s->time_rendered);
    global_targets(s);
    tempo_advance(&s->tempo, n);
    rack_tempo(&s->fx, &s->tempo, s->delay_sync);

    for (int i = 0; i < n; i++)
        L[i] = R[i] = dryL[i] = dryR[i] = 0.0f;
    int has_dry = 0;
    if (s->mix)
        has_dry = parts_mixed(s, L, R, dryL, dryR);
    else
        for (int k = 0; k < SYNTH_PARTS; k++)
            if (s->part[k].ops)
                has_dry |= part_render(s, &s->part[k], L, R, dryL, dryR);

    rack_process(&s->fx, L, R, n);
    if (has_dry)
        for (int i = 0; i < n; i++)
            L[i] += dryL[i], R[i] += dryR[i];
    if (!dsp_block_finite(L, R, n)) { /* the parts are checked: an effect went wrong on its own */
        for (int i = 0; i < n; i++)
            L[i] = R[i] = 0.0f;
        fx_recover(s);
    }

    const float g0 = s->master_prev;
    const float g1 = smooth_next(&s->master, fm_db2lin(s->master_db));
    s->master_prev = g1;
    dsp_ramp_mul(L, g0, g1, n);
    dsp_ramp_mul(R, g0, g1, n);

    dcblock_process(&s->dc[0], L, L, n);
    dcblock_process(&s->dc[1], R, R, n);
    for (int i = 0; i < n; i++) {
        L[i] = softclip(L[i]);
        R[i] = softclip(R[i]);
    }
    dsp_guard_block(L, n, &s->nan_count);
    dsp_guard_block(R, n, &s->nan_count);

    s->time_rendered += SYNTH_BLOCK;
}

/* ---------------- diagnostics (synth_debug.h) ---------------- */

void *synth_debug_engine_state(synth_t *s, int part)
{
    return part >= 0 && part < SYNTH_PARTS && s->part[part].ops ? (void *)&s->part[part].eng : 0;
}

/* the master's guard, plus each part's voices (counted in its vpoly by the voice guard) */
uint32_t synth_debug_nan_count(const synth_t *s)
{
    uint32_t n = s->nan_count;
    for (int k = 0; k < SYNTH_PARTS; k++)
        if (s->part[k].ops)
            n += s->part[k].ops->poly((void *)&s->part[k].eng)->nan_count;
    return n;
}

/* ---------------- public API ---------------- */

#define SYNTH_STATE_BYTES ((sizeof(synth_t) + 15u) & ~(size_t)15u)

size_t synth_size(void) { return SYNTH_STATE_BYTES + sizeof(float) * SYNTH_FX_MEM_FLOATS; }

synth_t *synth_create(void *mem, size_t bytes, float sample_rate)
{
    if (!mem || ((uintptr_t)mem & 15u) || bytes < synth_size())
        return 0;
    synth_t *s = mem;
    s->fx_mem = (float *)((uint8_t *)mem + SYNTH_STATE_BYTES);
    s->mix = NULL;
    synth_init(s, sample_rate);
    return s;
}

synth_t *synth_default(void)
{
    g_synth.fx_mem = g_fx_mem;
    return &g_synth;
}

void synth_init(synth_t *s, float sample_rate)
{
    dsp_denormals_off();
    /* a rate nothing was built for (0, negative, not a number, a few hertz) would divide by zero or never end
     * somewhere below: not a number or not positive plays at the reference rate, the rest is brought into range */
    sample_rate = !(sample_rate > 0.0f) ? DSP_REF_SR : dsp_clampf(sample_rate, SYNTH_SR_MIN, SYNTH_SR_MAX);
    s->sr = sample_rate;
    if (!g_engine_mem_built) {
        for (int id = 0; id < SYNTH_ENGINE_COUNT; id++)
            if (engine_registry[id] && engine_registry[id]->shared_build) {
                size_t floats;
                float *mem = engine_mem(id, &floats);
                engine_registry[id]->shared_build(mem, floats);
            }
        g_engine_mem_built = 1;
    }
    for (int k = 0; k < SYNTH_PARTS; k++)
        part_init(s, k);
    s->ev_head = s->ev_count = s->ev_dropped = 0;
    s->time_served = s->time_rendered = 0;
    s->out_pos = SYNTH_BLOCK; /* empty buffer */
    rack_init(&s->fx, sample_rate, s->fx_mem, SYNTH_FX_MEM_FLOATS, SYNTH_FX_MAX_DELAY_S, SYNTH_FX_REVERB_SIZE);
    tempo_init(&s->tempo, sample_rate, synth_global_param(SYNTH_PARAM_TEMPO - SYNTH_PARAM_GLOBAL)->def);
    s->delay_sync = 0;
    s->tuning = s->tuning_root = 0;
    for (int k = 0; k < 12; k++)
        s->tune_cents[k] = 0.0f;
    s->a4_hz = 440.0f;
    tuning_apply(s);
    s->master_db = synth_global_param(SYNTH_PARAM_MASTER_DB - SYNTH_PARAM_GLOBAL)->def;
    s->sat_on = 0;
    synth_hold_init(&s->hold);
    for (int g = RACK_P_BUS_COUNT + 1; g < SYNTH_GLOBAL_COUNT; g++)
        if (pm_global_target(SYNTH_PARAM_GLOBAL + g))
            global_apply(s, SYNTH_PARAM_GLOBAL + g, s->hold.base[g]); /* the output filter's defaults */
    if (s->mix)
        mixer_init(s->mix, sample_rate);
    smooth_init(&s->master, 0.005f, sample_rate / (float)SYNTH_BLOCK, fm_db2lin(s->master_db));
    s->master_prev = s->master.y;
    dcblock_init(&s->dc[0], sample_rate);
    dcblock_init(&s->dc[1], sample_rate);
    s->nan_count = 0;
}

int synth_engine_available(synth_engine_t engine)
{
    return (int)engine >= 0 && (int)engine < SYNTH_ENGINE_COUNT && engine_registry[engine] != 0;
}

void synth_part_engine(synth_t *s, int part, synth_engine_t engine)
{
    if (part < 0 || part >= SYNTH_PARTS || (engine != SYNTH_ENGINE_NONE && !synth_engine_available(engine)))
        return;
    synth_event_t ev = {0};
    ev.type = EV_ENGINE;
    ev.part = (uint8_t)part;
    ev.id = (int16_t)engine;
    ev.time = s->time_served;
    ev_push(s, &ev);
}

void synth_part_kit(synth_t *s, int part, const void *kit, size_t bytes)
{
    if (part < 0 || part >= SYNTH_PARTS)
        return;
    synth_part_t *pt = &s->part[part];
    pt->kit = kit;
    pt->kit_bytes = kit ? bytes : 0;
    if (pt->ops && pt->ops->kit)
        pt->ops->kit(&pt->eng, pt->kit, pt->kit_bytes);
}

void synth_set_engine(synth_t *s, synth_engine_t engine)
{
    if (engine != SYNTH_ENGINE_NONE)
        synth_part_engine(s, 0, engine);
}

void synth_midi(synth_t *s, const uint8_t *msg, int len, int sample_offset)
{
    if (!msg || len < 1 || len > 3 || msg[0] < 0x80)
        return;
    synth_event_t ev = {0};
    ev.type = EV_MIDI;
    ev.len = (uint8_t)len;
    for (int i = 0; i < len; i++)
        ev.data[i] = msg[i];
    ev.time = s->time_served + (uint32_t)(sample_offset > 0 ? sample_offset : 0);
    ev_push(s, &ev);
}

void synth_part_param(synth_t *s, int part, int id, float value)
{
    /* unknown ids and NaN are ignored here: the id is stored in 16 bits, and a NaN would reach integer casts */
    if (part < 0 || part >= SYNTH_PARTS || id < 0 || id >= SYNTH_MOD_PARAM + PM_COUNT || !(value == value))
        return;
    synth_event_t ev = {0};
    ev.type = EV_PARAM;
    ev.part = (uint8_t)part;
    ev.id = (int16_t)id;
    ev.value = value;
    ev.time = s->time_served;
    ev_push(s, &ev);
}

void synth_set_param(synth_t *s, int id, float value) { synth_part_param(s, 0, id, value); }

size_t synth_mixer_size(void) { return mixer_size(SYNTH_FX_MEM_FLOATS); }

int synth_mixer_attach(synth_t *s, void *mem, size_t bytes)
{
    s->mix = mem ? mixer_place(mem, bytes, s->sr, SYNTH_FX_MEM_FLOATS, SYNTH_FX_MAX_DELAY_S, SYNTH_FX_REVERB_SIZE) : NULL;
    return s->mix != NULL;
}

void synth_mix_param(synth_t *s, int channel, int id, float value)
{
    /* (the channel is stored in 8 bits, the id in 16; a NaN would reach integer casts) */
    if (channel < 0 || channel > 255 || id < 0 || id >= SYNTH_MIX_PARAM_END || !(value == value))
        return;
    synth_event_t ev = {0};
    ev.type = EV_MIX;
    ev.part = (uint8_t)channel;
    ev.id = (int16_t)id;
    ev.value = value;
    ev.time = s->time_served;
    ev_push(s, &ev);
}

DSP_FAST_CODE void synth_render(synth_t *s, float *L, float *R, int n)
{
    dsp_denormals_off(); /* per-thread setting: the host's audio thread is not the init thread */
    int done = 0;
    while (done < n) {
        if (s->out_pos >= SYNTH_BLOCK) {
            render_block(s);
            s->out_pos = 0;
        }
        int k = SYNTH_BLOCK - s->out_pos;
        if (k > n - done)
            k = n - done;
        for (int i = 0; i < k; i++) {
            L[done + i] = s->outL[s->out_pos + i];
            R[done + i] = s->outR[s->out_pos + i];
        }
        s->out_pos += k;
        done += k;
        s->time_served += (uint32_t)k;
    }
}

/* ---- read-only views for displays (synth_probe.h) ---- */

int synth_probe_wavetable(const synth_t *s, int part, int osc, int frame, float *out, int n)
{
    if (!s || part < 0 || part >= SYNTH_PARTS || !s->part[part].ops || !s->part[part].ops->probe_table)
        return 0;
    return s->part[part].ops->probe_table(&s->part[part].eng, osc, frame, out, n);
}

float synth_probe_source(const synth_t *s, int part, int src)
{
    if (!s || part < 0 || part >= SYNTH_PARTS || src <= PM_SRC_NONE || src >= PM_SRC_COUNT)
        return 0.0f;
    return s->part[part].mod.src[src];
}

float synth_probe_mseg(const synth_t *s, int part, int which)
{
    if (!s || part < 0 || part >= SYNTH_PARTS)
        return -1.0f;
    const synth_part_t *pt = &s->part[part];
    if (which == 0 || which == 1)
        return mseg_progress(&pt->mod.mseg[which], &pt->mod.shape[which]);
    if (which != 2 || !pt->ops || !pt->ops->poly)
        return -1.0f;
    vpoly_t *p = pt->ops->poly((void *)&pt->eng);
    if (!p || !p->vm_cfg)
        return -1.0f;
    float best = -1.0f, best_t = 1e30f; /* the note least far along its envelope: usually the last one */
    for (int v = 0; v < p->n; v++) {
        if (!p->v[v].active)
            continue;
        const float x = mseg_progress(&p->vm[v].env, &p->vm_cfg->shape);
        if (x >= 0.0f && x < best_t)
            best = x, best_t = x;
    }
    return best;
}
