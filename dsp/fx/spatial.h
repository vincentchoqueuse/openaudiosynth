/* spatial.h — two effects of the rack that place the sound: the auto-pan (an LFO moves it between left and right at
 * constant power, free or on the tempo's grid, sine or triangle) and the width (mid / side: 0 mono, 1 as it is, 2 twice
 * as wide). Both are untouched at their rest (depth 0, width 1) and ramp their settings across a block.
 * References: constant-power panning (the sine / cosine law); mid / side stereo (Blumlein). */
#ifndef SPATIAL_H
#define SPATIAL_H

#include "../core/dsp.h"

typedef struct {
    float sr, phase;      /* cycles */
    float gl, gr;         /* the gains at the end of the last block */
} autopan_t;

void autopan_init(autopan_t *a, float sample_rate);
void autopan_reset(autopan_t *a);
/* depth 0..1 (0: untouched), rate_hz (free), shape 0 sine 1 triangle; grid_phase 0..1 the tempo grid's phase when
 * synced (its rate then ignored), or < 0 free. In place. */
void autopan_process(autopan_t *a, float *L, float *R, int n, float depth, float rate_hz, int shape, float grid_phase);
/* mid / side width ramping from w0 to w1 across the block (1: untouched). In place. */
void width_process(float *L, float *R, int n, float w0, float w1);

#endif /* SPATIAL_H */
