/* tape.h — a worn tape machine on the whole signal: wow (slow pitch wander, part sine, part random drift, at a
 * chosen rate), flutter (fast) and sags (now and then the tape drags: the pitch dips and comes back) from a short
 * modulated delay read with linear interpolation, a soft saturation (tanh, level kept at low drive), the loss of
 * highs (one-pole low-pass) and hiss (white noise). Stereo, the two channels through the same transport (one wow,
 * one flutter). Switched on and off through a short cross-fade with the dry signal; it starts from an empty
 * transport each time it is switched on. Its delay memory is the caller's.
 * References: the wow / flutter of a transport as a delay modulation (DAFX, Zolzer ed., "Vibrato"); tape
 * saturation as a tanh shaper (V. Valimaki et al., virtual analog effects). */
#ifndef TAPE_H
#define TAPE_H

#include "../core/dsp.h"

#define TAPE_LEN 4096 /* a power of two: samples of the transport's delay, per channel (the deepest, slowest wow at 48 kHz; held within it above) */

typedef struct {
    float sr, inv_sr;
    float *buf[2]; /* the caller's memory: TAPE_LEN floats per channel */
    int w;
    float wow_ph, flutter_ph, drift;    /* phases (cycles), slow random offset of the wow's rate */
    float rw_ph, rw_from, rw_to;        /* the wow's random drift: from one random point to the next, every half period */
    float sag_t, sag_len, sag_q, sag_off; /* the sag under way: time in it, length (s), depth (pitch), extra delay (samples) */
    float rate, wow, flutter, sag, gain, norm, hiss, lp_k; /* settings as the loop uses them */
    float lp[2];
    float d_prev;                       /* delay at the end of the last block (samples) */
    float mix, mix_prev;                /* 1 on, 0 off; ramped per block */
    uint32_t rng;
} tape_t;

/* mem must hold TAPE_MEM_FLOATS floats (no allocation). */
#define TAPE_MEM_FLOATS (2 * TAPE_LEN)
void tape_init(tape_t *t, float sample_rate, float *mem);
void tape_reset(tape_t *t);
/* on: 0 / 1; wow, flutter, drive, hiss, sag: 0..1; tone_hz: the low-pass (the loss of highs); rate_hz: the wow's
 * speed (0.1 .. 4 Hz). Wow 1 is a pitch wander of about 2 % (a third of a semitone), sag 1 about one sag a second,
 * each down to about 4 %. */
void tape_set(tape_t *t, int on, float wow, float flutter, float drive, float hiss, float tone_hz, float rate_hz, float sag);
/* in place; passes the signal through untouched while it is and was off */
void tape_process(tape_t *t, float *L, float *R, int n);

#endif /* TAPE_H */
