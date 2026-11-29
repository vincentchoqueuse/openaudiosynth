/* eq_measure.c — the rack's equalizer (dsp/fx/eq) measured with sines: for five settings of its four bands, at 48 and
 * 44.1 kHz, its gain in dB at 30 frequencies from 25 Hz to 20 kHz, as JSON on stdout. web/test_eq_curve.mjs checks
 * the page's drawn response (web/ui/src/lib/eqcurve.js) against it. A host tool: doubles for the measurement. */
#include <math.h>
#include <stdio.h>

#include "fx/eq.h"

#define N 96000
static float L[N], R[N];

/* gain in dB of the equalizer set to `set` ({freq, gain, q} per band) on a sine at f */
static double measure(const float set[4][3], double f, double sr)
{
    static eq_t e;
    eq_init(&e, (float)sr);
    eq_set_on(&e, 1);
    for (int b = 0; b < 4; b++)
        eq_set_band(&e, b, set[b][0], set[b][1], set[b][2]);
    for (int i = 0; i < N; i++)
        L[i] = R[i] = (float)(0.1 * sin(6.283185307179586 * f * (double)i / sr));
    for (int i = 0; i < N; i += SYNTH_BLOCK)
        eq_process(&e, L + i, R + i, SYNTH_BLOCK);
    double a = 0.0, b = 0.0;
    for (int i = N / 2; i < N; i++) { /* correlation with a sine and a cosine over the settled half */
        const double ph = 6.283185307179586 * f * (double)i / sr;
        a += (double)L[i] * sin(ph);
        b += (double)L[i] * cos(ph);
    }
    return 20.0 * log10(2.0 * sqrt(a * a + b * b) / (double)(N / 2) / 0.1);
}

int main(void)
{
    /* the same five settings as web/test_eq_curve.mjs: {freq, gain, q} per band */
    static const float sets[5][4][3] = {
        {{100, 6, 0.7f}, {1000, 12, 1}, {2500, 0, 1}, {8000, 0, 1}},
        {{200, -9, 0.7f}, {400, 6, 0.5f}, {3000, -12, 8}, {6000, 9, 1}},
        {{60, 12, 0.7f}, {150, -18, 3}, {12000, 18, 2}, {16000, -6, 1}},
        {{900, 18, 0.7f}, {30, 10, 0.3f}, {15000, -10, 12}, {1200, 4, 1}},
        {{20, -18, 0.7f}, {5000, 0.005f, 1}, {800, 3, 0.7f}, {20000, -18, 1}},
    };
    static const double srs[2] = {48000.0, 44100.0};
    int first = 1;
    printf("[");
    for (int k = 0; k < 5; k++)
        for (int r = 0; r < 2; r++)
            for (int i = 0; i < 30; i++) {
                const double f = 25.0 * pow(800.0, (double)i / 29.0);
                if (f > 0.47 * srs[r])
                    continue;
                printf("%s{\"set\":%d,\"sr\":%g,\"f\":%g,\"db\":%.4f}", first ? "" : ",", k, srs[r], f,
                       measure(sets[k], f, srs[r]));
                first = 0;
            }
    printf("]\n");
    return 0;
}
