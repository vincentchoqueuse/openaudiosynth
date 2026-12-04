/* env_rl.c — rate/level envelope (see env_rl.h). The operators' law is the instrument's documented one; the
 * plain line's rate curve (pitch envelope) was chosen by ear. */
#include "env_rl.h"
#include "../core/fastmath.h"

float env_rl_time(float rate) { return 60.0f * fm_exp2(-dsp_clampf(rate, 0.0f, 99.0f) * (1.0f / 7.3f)); }

float env_rl_slope(float rate)
{
    const float q = dsp_clampf(rate, 0.0f, 99.0f) * (41.0f / 256.0f); /* a quarter of the instrument's 0..63 rate */
    const int oct = (int)q;
    return 0.2819f * (float)(1u << oct) * (1.0f + (q - (float)oct));
}

/* Target reached: the next stage. Stage 2 holds until key-off. */
static void arrive(env_rl_t *e, float target)
{
    if (e->level != target)
        return;
    if (e->stage < 2)
        e->stage++;
    else if (e->stage == 3)
        e->stage = ENV_RL_IDLE;
}

void env_rl_step(env_rl_t *e, const float rates[4], const float levels[4], float rate_add, float full_scale, float dt)
{
    if (e->stage > 3)
        return;
    const float target = levels[e->stage];
    const float slope = full_scale / env_rl_time(rates[e->stage] + rate_add) * dt;
    if (e->level < target)
        e->level = dsp_minf(target, e->level + slope);
    else
        e->level = dsp_maxf(target, e->level - slope);
    arrive(e, target);
}

void env_rl_step_db(env_rl_t *e, const float rates[4], const float levels[4], float rate_add, float offset_db, float dt)
{
    if (e->stage > 3)
        return;
    const float target = levels[e->stage];
    const float step = env_rl_slope(rates[e->stage] + rate_add) * dt;
    if (e->level < target) {
        /* band by band (the factor is constant inside 6.02 dB), so the result does not depend on dt */
        float lv = dsp_minf(target, dsp_maxf(e->level, ENV_RL_JUMP_DB - offset_db)), left = step;
        for (int i = 0; i < 20 && left > 0.0f && lv < target; i++) {
            const float below = dsp_maxf(0.0f, -(lv + offset_db) - 1.0e-3f); /* dB under full scale */
            const int band = (int)(below * (1.0f / 6.0206f));
            const float factor = (float)(2 + band);
            const float next = band > 0 ? dsp_minf(target, -offset_db - (float)band * 6.0206f) : target;
            const float need = (next - lv) / factor; /* (a division per band and per block, not per sample) */
            if (need <= left)
                lv = next, left -= need;
            else
                lv += left * factor, left = 0.0f;
        }
        e->level = lv;
    } else {
        e->level = dsp_maxf(target, e->level - step);
    }
    arrive(e, target);
}
