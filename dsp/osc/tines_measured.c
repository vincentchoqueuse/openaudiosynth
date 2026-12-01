/* tines_measured.c — the measured tine piano's modes for a note (see tines_measured.h). Runs at a note's start (not
 * per sample): a few dozen modes looked up and scaled. */
#include "tines_measured.h"
#include "../core/fastmath.h"

/* the sampled note nearest to `note` */
static int nearest_note(float note)
{
    int best = 0;
    for (int i = 1; i < TINES_DATA_NOTES; i++)
        if (dsp_absf(tines_data_note[i] - note) < dsp_absf(tines_data_note[best] - note))
            best = i;
    return best;
}

/* is this mode the tine's own (the bell), not a harmonic the pickup makes? */
static int is_bell(float ratio)
{
    const float frac = ratio - (float)(int)(ratio + 0.5f);
    return ratio > 4.0f && dsp_absf(frac) > 0.05f;
}

int tines_measured_modes(float note, float velocity, float bark, float bell, float decay_scale,
                         tines_measured_mode_t *out)
{
    const int ni = nearest_note(note);
    /* the two layers around the velocity, and how far between them */
    const float v = dsp_clampf(velocity, tines_data_vel[0], tines_data_vel[TINES_DATA_LAYERS - 1]);
    int lo = 0;
    while (lo < TINES_DATA_LAYERS - 2 && v > tines_data_vel[lo + 1])
        lo++;
    const float w = (v - tines_data_vel[lo]) / (tines_data_vel[lo + 1] - tines_data_vel[lo]);
    const float inv_decay = 1.0f / dsp_maxf(decay_scale, 0.05f);
    const float log_bark = fm_log2(dsp_maxf(bark, 1e-3f));
    int n = 0;
    for (int side = 0; side < 2; side++) {
        const int layer = lo + side;
        const float weight = side ? w : 1.0f - w;
        if (weight <= 0.0f)
            continue;
        const tines_mode_t *m = tines_data[ni][layer];
        for (int k = 0; k < tines_data_count[ni][layer] && n < TINES_MEASURED_MAX; k++) {
            float a = m[k].amp * weight;
            if (m[k].ratio > 1.5f) /* the harmonics above the fundamental: the bark */
                a *= fm_exp2(log_bark * fm_log2(m[k].ratio));
            if (is_bell(m[k].ratio))
                a *= bell;
            out[n].ratio = m[k].ratio;
            out[n].decay = m[k].decay * inv_decay;
            out[n].amp = a;
            out[n].phase = m[k].phase;
            n++;
        }
    }
    return n;
}
