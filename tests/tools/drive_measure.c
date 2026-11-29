/* drive_measure.c — the rack's distortion (dsp/fx/dist) measured as a curve: a slow sine (5 Hz, peak 1) through it,
 * the tone open, and each output sample paired with the input that made it (its latency taken out), for each mode at
 * three drives and a partial mix, as JSON on stdout. web/test_drive_curve.mjs holds the page's drawn curve
 * (web/ui/src/lib/drivecurve.js) to it. A host tool: doubles for the measurement. */
#include <math.h>
#include <stdio.h>

#include "fx/dist.h"

#define SR 48000.0
#define N 9600 /* one period of 5 Hz */
static float x[N + 64], y[N + 64];

int main(void)
{
    static const char *const names[4] = {"soft", "tube", "hard", "fold"};
    static const float drives[3] = {0.0f, 12.0f, 30.0f}, mixes[2] = {1.0f, 0.5f};
    int first = 1;
    printf("[");
    for (int m = 0; m < 4; m++)
        for (int k = 0; k < 3; k++)
            for (int j = 0; j < 2; j++) {
                static dist_t d;
                dist_init(&d, (float)SR);
                dist_set(&d, (dist_mode_t)(DIST_SOFT + m), drives[k], 20000.0f, mixes[j]);
                dist_reset(&d);
                for (int i = 0; i < N + 64; i++)
                    x[i] = (float)sin(6.283185307179586 * 5.0 * (double)i / SR);
                for (int i = 0; i < N + 64; i += SYNTH_BLOCK)
                    dist_process(&d, x + i, y + i, SYNTH_BLOCK);
                for (int i = 600; i < N; i += 300) /* the output DIST_LATENCY samples later */
                    printf("%s{\"mode\":\"%s\",\"amount\":%g,\"mix\":%g,\"x\":%.6f,\"y\":%.6f}", first ? "" : ",", names[m],
                           (double)drives[k], (double)mixes[j], (double)x[i], (double)y[i + DIST_LATENCY]), first = 0;
            }
    printf("]\n");
    return 0;
}
