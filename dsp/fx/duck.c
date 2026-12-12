/* duck.c — ducker, a gain curve drawn at each trigger (see duck.h). */
#include "duck.h"

#include "../core/fastmath.h"

#define DUCK_KEY_FALL_S 0.030f /* the key's peak follower falls back in 30 ms: it holds through a kick's cycles */
#define DUCK_REARM 0.25f       /* re-armed when the key is 12 dB under its peak since the trigger, and a new hit
                                * must jump 12 dB over the lowest level since: a kick's tail never retriggers */

void duck_reset(duck_t *d)
{
    d->env = d->from = 0.0f;
    d->t = 0.0f;
    d->key_env = d->key_pk = d->key_floor = 0.0f;
    d->last_grid = -1.0f;
    d->gain_prev = 1.0f;
    d->armed = 1, d->running = 0;
}

void duck_init(duck_t *d, float sample_rate)
{
    d->sr = sample_rate;
    duck_reset(d);
    duck_set(d, 0.0f, 0.002f, 0.01f, 0.2f, 0.0f, -30.0f);
}

void duck_set(duck_t *d, float depth_db, float attack_s, float hold_s, float release_s, float curve, float sens_db)
{
    d->depth = dsp_clampf(depth_db, 0.0f, 60.0f);
    d->attack = dsp_clampf(attack_s, 0.0002f, 0.1f);
    d->hold = dsp_clampf(hold_s, 0.0f, 1.0f);
    d->release = dsp_clampf(release_s, 0.005f, 4.0f);
    d->curve = dsp_clampf(curve, -1.0f, 1.0f);
    d->sens = fm_db2lin(dsp_clampf(sens_db, -90.0f, 0.0f));
    d->k_key = fm_exp(-1.0f / (DUCK_KEY_FALL_S * d->sr));
}

/* the release's shape, x 0..1 -> 1..0: straight, (1-x)^4 (quick, then slow), 1-x^4 (stays, then late) */
static inline float release_shape(float x, float c)
{
    const float y = 1.0f - x, x2 = x * x, y2 = y * y;
    return c < 0.0f ? y + (y2 * y2 - y) * -c : y + ((1.0f - x2 * x2) - y) * c;
}

static inline void trigger(duck_t *d)
{
    d->from = d->env;
    d->t = 0.0f;
    d->running = 1;
}

void duck_process(duck_t *d, float *L, float *R, const float *keyL, const float *keyR, int n, float grid0,
                  float grid_step)
{
    const float dt = 1.0f / d->sr, inv_att = 1.0f / d->attack, inv_rel = 1.0f / d->release;
    const float att_end = d->attack, rel_start = d->attack + d->hold;
    const float *kl = keyL ? keyL : L, *kr = keyR ? keyR : R;
    float g = d->gain_prev;
    for (int i = 0; i < n; i++) {
        if (grid0 >= 0.0f) { /* on the tempo's grid: a trigger at each wrap of the phase */
            const float ph = fm_frac(grid0 + grid_step * (float)i);
            if (d->last_grid >= 0.0f && ph < d->last_grid)
                trigger(d);
            d->last_grid = ph;
        } else { /* on the key's hits: a peak follower over the sensitivity, re-armed 12 dB under the hit */
            const float a = dsp_maxf(dsp_absf(kl[i]), dsp_absf(kr[i]));
            d->key_env = a > d->key_env ? a : d->key_env * d->k_key;
            if (d->armed) {
                d->key_floor = dsp_minf(d->key_floor, d->key_env);
                if (d->key_env >= d->sens && d->key_env * DUCK_REARM >= d->key_floor) {
                    trigger(d);
                    d->armed = 0, d->key_pk = d->key_env;
                }
            } else {
                d->key_pk = dsp_maxf(d->key_pk, d->key_env);
                if (d->key_env < d->key_pk * DUCK_REARM)
                    d->armed = 1, d->key_floor = d->key_env;
            }
        }
        if (d->running) {
            const float t = d->t;
            if (t < att_end)
                d->env = d->from + (1.0f - d->from) * t * inv_att;
            else if (t < rel_start)
                d->env = 1.0f;
            else if (t < rel_start + d->release)
                d->env = release_shape((t - rel_start) * inv_rel, d->curve);
            else
                d->env = 0.0f, d->running = 0;
            d->t = t + dt;
        }
        g = d->env > 0.0f ? fm_db2lin(-d->depth * d->env) : 1.0f;
        L[i] *= g;
        R[i] *= g;
    }
    d->gain_prev = g;
}

float duck_reduction_db(const duck_t *d) { return d->gain_prev < 1.0f ? fm_lin2db(d->gain_prev) : 0.0f; }
