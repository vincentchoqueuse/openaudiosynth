/* concert.h — a concert hall: the early reflections of a shoebox hall by the image-source method (Allen & Berkley,
 * JASA 65(4), 1979), orders 1 and 2, heard by a near-coincident pair of cardioids in the stalls; then a diffuse tail
 * from an 8-line feedback delay network with a Hadamard matrix and per-line absorption filters that set the decay
 * time at low and high frequencies (Jot & Chaigne, AES 90th Convention, 1991), its lines slowly modulated. Wet only,
 * stereo out. Its memory is the caller's (in the reverb, the plate tank's, which this type does not use). */
#ifndef CONCERT_H
#define CONCERT_H

#include "../core/dsp.h"

#define CONCERT_LINES 8
#define CONCERT_ER 24     /* image sources of orders 1 and 2 (6 + 18) */
#define CONCERT_ER_S 0.1f /* reflections later than this after the direct sound are left to the tail */

typedef struct {
    float sr;
    float *mem;
    size_t floats;
    /* the reflections: the input's history, each image's delay and gain at each microphone, the reflections of
     * order 1 and 2 summed apart (the second has met two walls: darker) */
    float *er_buf;
    int er_len, er_pos, ner;
    int16_t er_d[2][CONCERT_ER];  /* samples: at most CONCERT_ER_S at 192 kHz */
    float er_g[2][CONCERT_ER];
    uint8_t er_order[CONCERT_ER];
    float er_lp[2][2], er_a[2];
    /* the tail: its lines, their absorption (gain at DC, pole) and state */
    float *line[CONCERT_LINES];
    int len[CONCERT_LINES], pos[CONCERT_LINES], cap[CONCERT_LINES];
    float k[CONCERT_LINES], a[CONCERT_LINES], z[CONCERT_LINES];
    float lfo[CONCERT_LINES], lfo_inc[CONCERT_LINES], depth, mod_prev[CONCERT_LINES];
    /* what it was built for */
    float want, scale, rt, damp_hz; /* the scale asked for, and the one the memory allowed */
    int freeze;
} concert_t;

/* the memory it needs for a scale (1 = its own hall, 32 x 22 x 14 m, about 2 s) */
size_t concert_mem_floats(float sample_rate, float scale);
/* mem holds `floats` floats: the hall is scaled down to fit if they are fewer than concert_mem_floats(sr, scale) */
void concert_init(concert_t *c, float sample_rate, float *mem, size_t floats);
void concert_reset(concert_t *c);
/* scale: the hall's size (0.5 .. 2 x its own); rt60_s: the reverberation time at middle frequencies (s); damping_hz:
 * where the decay has halved (air and seats absorb the highs); freeze: lossless, the input to be closed by the caller.
 * Rebuilds only what changed (the geometry clears the lines). */
void concert_set(concert_t *c, float scale, float rt60_s, float damping_hz, int freeze);
/* in: mono (predelayed, filtered by the caller); outL / outR overwritten */
void concert_process(concert_t *c, const float *in, float *outL, float *outR, int n);

#endif /* CONCERT_H */
