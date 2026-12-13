/* mixer.h — a mixing desk around the parts of the synth: one strip per part and a few buses, each with an effect
 * rack of its own (fx/rack.h: the same effects, parameters and order as the synth's), which the synth's own rack
 * and master follow. A strip's signal goes through its rack, then its fader (the part's level, balance and mute, in
 * synth.c), then to the master or to a bus, and to any bus by a send (after the fader). A bus sums what it gets,
 * goes through its rack, its level, and joins the master's input. The compressor of any strip or bus can listen to
 * a part instead of its own signal (a kick ducking a bass): the key is that part's sound as the engine gives it,
 * before its strip. No loop is possible: a bus only goes to the master. Optional: it lives in memory the caller
 * gives (mixer_size), and without it the synth runs as before.
 * Reference: the signal flow of a mixing console (channel inserts, post-fader sends, groups, master). */
#ifndef MIXER_H
#define MIXER_H

#include "../core/smooth.h"
#include "../fx/rack.h"
#include "../global_params.h"
#include "../mod/params.h"
#include "../mod/tempo.h"
#include "../synth.h"

#define MIXER_CHANNELS (SYNTH_PARTS + SYNTH_MIX_BUSES) /* the strips, then the buses */
#define MIXER_P_COUNT (SYNTH_MIX_PARAM_END - SYNTH_MIX_PARAM)
/* descriptors of the channel parameters (SYNTH_MIX_PARAM + index) */
extern const param_desc_t mixer_params[MIXER_P_COUNT];

typedef struct {
    rack_t fx;
    float *mem;                /* the rack's arena */
    synth_hold_t hold;         /* its rack's parameters as set, and those its part's macros and routes hold */
    float p[MIXER_P_COUNT];    /* physical values */
    int delay_div;             /* the echo follows this division of the tempo (0: free) */
    smooth_t level;            /* a bus: its gain (linear), smoothed */
    float level_prev;
    smooth_t send[SYNTH_MIX_BUSES]; /* a strip: its sends */
    float send_prev[SYNTH_MIX_BUSES];
} mixer_chan_t;

typedef struct {
    float sr;
    size_t fx_floats;          /* arena of each rack */
    float max_delay_s, reverb_size;
    mixer_chan_t ch[MIXER_CHANNELS];
    float raw[SYNTH_PARTS][2][SYNTH_BLOCK];     /* each part as its engine gives it, this block (the keys) */
    float sum[SYNTH_MIX_BUSES][2][SYNTH_BLOCK]; /* what each bus got this block */
    uint32_t nan_count;        /* blocks a rack gave something non-finite (emptied, the block silent) */
} mixer_t;

/* Bytes a mixer needs when each of its racks has fx_floats floats of effect memory. */
size_t mixer_size(size_t fx_floats);
/* Places a mixer in mem (mixer_size(fx_floats) bytes, 16-byte aligned) and initializes it; NULL if it does not fit.
 * max_delay_s and reverb_size: as rack_init. */
mixer_t *mixer_place(void *mem, size_t bytes, float sample_rate, size_t fx_floats, float max_delay_s, float reverb_size);
/* Every rack and setting back to its default (strips to the master, no send, buses at 0 dB, no key). */
void mixer_init(mixer_t *m, float sample_rate);
/* A parameter of a channel (SYNTH_MIX_STRIP(part) or SYNTH_MIX_BUS(bus)), normalized: a channel parameter
 * (SYNTH_MIX_*), a parameter of its rack by its global id (synth_rack_apply; kept as its base, applied unless a
 * macro of the strip's part holds it), or SYNTH_PARAM_DELAY_SYNC. Others, and channels that do not exist, are
 * ignored. */
void mixer_set(mixer_t *m, int channel, int id, float norm);

/* One block, in this order. mixer_begin: empties the buses and the keys, gives the racks the tempo. */
void mixer_begin(mixer_t *m, const tempo_t *t);
/* Where part k's engine renders (side 0 left, 1 right): SYNTH_BLOCK samples, zeroed by mixer_begin. Every part is
 * rendered before the first mixer_strip, so that a key is this block's whatever the order of the parts. */
static inline float *mixer_raw(mixer_t *m, int part, int side) { return m->raw[part][side]; }
/* Part k through its strip's rack, into L and R. */
void mixer_strip(mixer_t *m, int part, float *L, float *R);
/* Part k after its fader: sent to the buses; returns 1 if the strip goes to the master (the caller mixes it there),
 * 0 if it went to a bus. */
int mixer_route(mixer_t *m, int part, const float *L, const float *R);
/* The buses through their racks and levels, added to L and R (the master's input). */
void mixer_buses(mixer_t *m, float *L, float *R);

#endif /* MIXER_H */
