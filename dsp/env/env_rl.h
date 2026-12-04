/* env_rl.h — 4-rate / 4-level envelope of the classic digital FM instruments: from level 4, go to levels
 * 1, 2, 3 at rates 1, 2, 3, hold level 3 until key-off, then go to level 4 at rate 4. Stepped once per block.
 * Two laws: env_rl_step_db for an operator's level in dB, which follows the instrument's documented envelope
 * (a falling segment is a line in dB, a rising one jumps above the floor then slows down as it nears full
 * scale); env_rl_step, a plain line in the caller's unit, for the pitch envelope (semitones).
 * Reference: published documentation of the 1983 6-operator FM instrument (rate/level envelopes). */
#ifndef ENV_RL_H
#define ENV_RL_H

#include "../core/dsp.h"

#define ENV_RL_IDLE 4 /* stage after the release has reached level 4 */

typedef struct {
    float level; /* current level (caller's unit) */
    int stage;   /* 0..2 attack/decays (2 holds as sustain), 3 release, ENV_RL_IDLE */
} env_rl_t;

#define ENV_RL_FLOOR_DB (-89.9f) /* the instrument's floor: 3824 steps of 6.02 / 256 dB under full scale */
#define ENV_RL_JUMP_DB (-49.9f)  /* a rising segment starts no lower than 1700 steps above the floor */

/* Plain line. Seconds for a full-scale sweep at rate 0..99: 99 ~ 5 ms, 50 ~ 0.5 s, 30 ~ 3.5 s, 0 ~ 60 s. */
float env_rl_time(float rate);

/* Advances by dt seconds along a line. rate_add is added to every rate; full_scale: the sweep that env_rl_time
 * refers to. */
void env_rl_step(env_rl_t *e, const float rates[4], const float levels[4], float rate_add, float full_scale, float dt);

/* The documented law. dB per second of a falling segment at rate 0..99 (fractions allowed):
 * 0.2819 x 2^floor(q / 4) x (1 + (q mod 4) / 4), q = rate x 41 / 64. 99: 96 dB in 6 ms; 50: 1.3 s; 0: 340 s. */
float env_rl_slope(float rate);

/* Advances an operator's level (dB, 0 = full) by dt seconds. rate_add: keyboard rate scaling, added to every
 * rate. offset_db: what the caller adds to the level to get the operator's output (output level, keyboard
 * scaling, velocity); a rising segment is shaped on that sum, as on the instrument: it starts no lower than
 * ENV_RL_JUMP_DB, then climbs at the falling slope times 2 + floor(distance to full scale / 6.02 dB), which
 * is nearly a line in amplitude and about ten times faster than the fall at the same rate. */
void env_rl_step_db(env_rl_t *e, const float rates[4], const float levels[4], float rate_add, float offset_db, float dt);

/* Key-on restarts from the current level (no click); key-off goes to the release stage. */
static inline void env_rl_gate(env_rl_t *e, int on)
{
    if (on)
        e->stage = 0;
    else if (e->stage < ENV_RL_IDLE)
        e->stage = 3;
}

#endif /* ENV_RL_H */
