/* delay_measure.c — the rack's tape delay (dsp/fx/delay) measured on a short burst (10 ms of 1 kHz at 0.1, where the loop's
 * saturation leaves it whole): its wow and drive at 0, the tone open, and the time (energy centroid) and level (energy, dB
 * re the burst) of each echo on each side, as JSON on stdout, for a few settings. web/test_delay_echoes.mjs holds the page's drawn echoes
 * (web/ui/src/lib/delaycurve.js) to it. A host tool: doubles for the measurement. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include "fx/delay.h"

#define SR 48000.0f
#define N (48000 * 4)

int main(void)
{
    /* time (s), ratio, feedback, pingpong */
    static const float sets[4][4] = {{0.25f, 1.0f, 0.5f, 0}, {0.3f, 1.5f, 0.6f, 0}, {0.2f, 1.0f, 0.7f, 1}, {0.5f, 0.75f, 0.3f, 0}};
    float *mem = malloc(sizeof(float) * delay_mem_floats(SR, 2.0f));
    static float inL[N], inR[N], oL[N], oR[N];
    int first = 1;
    printf("[");
    for (int s = 0; s < 4; s++) {
        static delay_t d;
        delay_init(&d, SR, 2.0f, mem);
        delay_set(&d, sets[s][0], sets[s][1], sets[s][2], 16000.0f, 0.0f, 0.0f, (int)sets[s][3]);
        delay_snap(&d);
        for (int i = 0; i < N; i++)
            inL[i] = inR[i] = 0.0f;
        double e0 = 0.0, c0 = 0.0;
        for (int i = 0; i < 480; i++) { /* the burst: a Hann-windowed 1 kHz at 0.1, 10 ms from sample 100 */
            const float v = 0.05f * (1.0f - cosf(6.2831853f * (float)i / 480.0f)) * sinf(6.2831853f * 1000.0f * (float)i / SR);
            inL[100 + i] = inR[100 + i] = v;
            e0 += (double)v * (double)v, c0 += (double)v * (double)v * (double)i;
        }
        c0 /= e0;
        for (int i = 0; i < N; i += SYNTH_BLOCK)
            delay_process(&d, inL + i, inR + i, oL + i, oR + i, SYNTH_BLOCK);
        for (int side = 0; side < 2; side++) { /* each echo: the window around its peak, its energy as a level */
            const float *o = side ? oR : oL;
            for (int k = 1; k <= 8; k++) {
                const double t = (double)sets[s][0] * (double)k * (sets[s][3] > 0.5f || !side ? 1.0 : (double)sets[s][1]);
                const int c = (int)lround(t * (double)SR); /* from a little before it */
                if (c + 700 >= N)
                    break;
                double e = 0.0, ct = 0.0;
                for (int i = c; i < c + 480 + 200; i++)
                    e += (double)o[i] * (double)o[i], ct += (double)o[i] * (double)o[i] * (double)(i - c);
                const double at = (double)(c - 100) + (e > 0.0 ? ct / e : 0.0) - c0; /* the echo's centroid re the burst's */
                printf("%s{\"set\":%d,\"side\":%d,\"k\":%d,\"t\":%.5f,\"db\":%.3f}", first ? "" : ",", s, side, k,
                       at / (double)SR, 10.0 * log10(e / e0 + 1e-20)), first = 0;
            }
        }
    }
    printf("]\n");
    free(mem);
    return 0;
}
