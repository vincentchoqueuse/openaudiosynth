/* busfx.h — three effects of the rack that shape the whole mix rather than colour it: the output filter (a TPT state
 * variable filter, low / high / band pass, its cutoff gliding about 5 ms), the crush (sample and hold, then the
 * amplitude rounded to a number of bits: deliberately aliasing) and the limiter (look-ahead). The limiter fades in and
 * out over 8 blocks when switched, since it delays the signal (the master's saturation is the rack's distortion now). Each keeps its settings across a reset (only its state is emptied).
 * References: V. Zavalishin, The Art of VA Filter Design (the SVF); the limiter and the shaper: limiter.h, dist.h. */
#ifndef BUSFX_H
#define BUSFX_H

#include "../core/dsp.h"
#include "../filter/svf_tpt.h"
#include "limiter.h"

typedef struct {
    svf_t f[2];
    float sr, glide;    /* per-block glide of the cutoff (5 ms) */
    int mode, run_mode; /* 0 off, 1 lp, 2 hp, 3 bp; the mode the filters run in */
    float cutoff, q, oct; /* Hz, Q, the cutoff as it glides (log2 Hz) */
    float mix;          /* 0 dry .. 1 filtered: switched on, off or to another mode, it fades over 8 blocks */
    int fresh;          /* nothing rendered since init or reset: a setting takes effect at once */
} busfx_filter_t;

typedef struct {
    float sr, rate; /* Hz (the top of its range: off) */
    int bits;       /* 24: off */
    float hold[2], acc;
} busfx_crush_t;

typedef struct {
    limiter_t lim;
    int on;
    float gain, ceiling, release;
    float mix, mix_prev;
} busfx_lim_t;

void busfx_filter_init(busfx_filter_t *f, float sample_rate);
void busfx_filter_reset(busfx_filter_t *f);
/* mode: 0 off, 1 lp, 2 hp, 3 bp; cutoff in Hz; q 0.5 .. ~10 */
void busfx_filter_set(busfx_filter_t *f, int mode, float cutoff_hz, float q);
void busfx_filter_process(busfx_filter_t *f, float *L, float *R, int n);

void busfx_crush_init(busfx_crush_t *c, float sample_rate);
void busfx_crush_reset(busfx_crush_t *c);
/* bits: 2 .. 24 (24 off); rate_hz: the sample and hold (47 900 Hz and more: off) */
void busfx_crush_set(busfx_crush_t *c, int bits, float rate_hz);
void busfx_crush_process(busfx_crush_t *c, float *L, float *R, int n);

void busfx_lim_init(busfx_lim_t *l, float sample_rate);
void busfx_lim_reset(busfx_lim_t *l);
void busfx_lim_set(busfx_lim_t *l, int on, float gain_db, float ceiling_db, float release_s);
void busfx_lim_process(busfx_lim_t *l, float *L, float *R, int n);

#endif /* BUSFX_H */
