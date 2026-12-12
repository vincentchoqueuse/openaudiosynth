/* duck.h — a ducker (volume shaper) for the kick's pump: each trigger draws the same gain curve, whatever the
 * levels: down by `depth` dB in `attack`, held for `hold`, back up over `release` along a curve. The trigger is an
 * onset of a key signal (the kick's part, through the mixer's key; without a key, the sound itself), or a division
 * of the tempo. A compressor keyed by the kick only approximates this (its depth follows the kick's level and the
 * threshold); production music draws the curve, as here.
 * Reference: the "volume shaper" or "sidechain envelope" of production tools, described in the sidechain pumping
 * literature (e.g. Sound On Sound, "Sidechain compression: part 2", 2014); no code is copied. */
#ifndef DUCK_H
#define DUCK_H

#include "../core/dsp.h"

typedef struct {
    float sr;
    float env;          /* 0 (no reduction) .. 1 (full depth), the curve's value */
    float t;            /* seconds since the trigger (the curve's clock) */
    float from;         /* env at the trigger: the attack starts from there (no click on a quick retrigger) */
    float key_env;      /* the key's peak follower */
    float key_pk;       /* the key's peak since the last trigger (re-arming: 12 dB under it) */
    float key_floor;    /* the key's lowest level since re-arming (a new hit jumps 12 dB over it) */
    float last_grid;    /* the tempo grid's phase last sample (a wrap = a trigger) */
    float gain_prev;    /* linear gain of the last sample, for a meter */
    int armed, running;
    /* settings */
    float depth, attack, hold, release, curve, sens, k_key;
} duck_t;

void duck_init(duck_t *d, float sample_rate);
void duck_reset(duck_t *d);
/* depth_db 0 (off) .. 48; attack 0.5..50 ms, hold 0..250 ms, release 20 ms..1 s, all in seconds; curve -1..1 (the
 * release: -1 comes back quickly then slowly, 0 straight in dB, 1 stays down then comes back late); sens_db: the
 * key's level (dBFS) that counts as a hit. */
void duck_set(duck_t *d, float depth_db, float attack_s, float hold_s, float release_s, float curve, float sens_db);
/* In place. keyL / keyR: the trigger's key (NULL: the sound itself). grid: the tempo grid's phase at the block's
 * first sample and its step per sample (grid0 < 0: trigger by the key). */
void duck_process(duck_t *d, float *L, float *R, const float *keyL, const float *keyR, int n, float grid0,
                  float grid_step);
/* Reduction applied on the last sample, in dB (0 none .. negative), for a meter. */
float duck_reduction_db(const duck_t *d);

#endif /* DUCK_H */
