/* comp.h — a stereo compressor for a mix: feed-forward, working on the level in decibels. The level of a key signal
 * (the sound itself, or another one: a kick ducking a bass) is taken through a high-pass (so that the lows do not
 * pump the whole sound), as its peak or its RMS over 10 ms, the louder of the two sides (the stereo image does not
 * move). A gain computer with a soft knee gives the reduction; it is smoothed in decibels with an attack and a
 * release. With the automatic release two followers run together, a quick one for the transients and a slow one for
 * what lasts, and the deeper of the two is applied: a peak is let go at once, a dense passage is held without
 * breathing. Make-up gain (set, or computed from the threshold and the ratio), and a mix for parallel compression.
 * Untouched while its mix is and was 0.
 * Reference: D. Giannoulis, M. Massberg & J. Reiss, "Digital dynamic range compressor design: a tutorial and
 * analysis" (JAES 2012): the log-domain detector, the soft knee, the smooth decoupled ballistics. */
#ifndef COMP_H
#define COMP_H

#include "../core/dsp.h"

enum { COMP_PEAK = 0, COMP_RMS };

typedef struct {
    float sr;
    float hp[2], hp_x[2]; /* the key's high-pass, per side: state and last input */
    float ms;             /* RMS detector: the mean square */
    float pk;             /* peak detector: the peak held (it falls back in 20 ms), so a wave's own cycle is not followed */
    float fast, slow;     /* the reduction followed (dB, <= 0): the quick follower, the slow one (auto release) */
    float gr;             /* reduction applied on the last sample (dB, <= 0), for a meter */
    float mix_prev, makeup_prev;
    /* settings */
    float mix, threshold, slope, knee, makeup; /* slope: 1/ratio - 1 */
    float k_att, k_rel, k_slow_att, k_slow_rel, k_hp, k_ms, k_pk;
    int detector, auto_release;
} comp_t;

void comp_init(comp_t *c, float sample_rate);
void comp_reset(comp_t *c);
/* mix 0..1 (0 off: untouched; 1 all compressed; between: parallel compression); threshold in dBFS; ratio >= 1;
 * knee: width in dB of the soft knee centred on the threshold (0 hard); attack and release in seconds: the time the
 * reduction takes to cover 63 % of a step; auto_release: the two followers described above (the release is then
 * the quick one's; the slow one builds up in four times that and lets go in ten times that); makeup_db added after the reduction, plus, when
 * auto_makeup, half of the reduction a full-scale signal would get; detector COMP_PEAK or COMP_RMS; sidechain_hz:
 * the key's high-pass (20 Hz: none to speak of). */
void comp_set(comp_t *c, float mix, float threshold_db, float ratio, float knee_db, float attack_s, float release_s,
              int auto_release, float makeup_db, int auto_makeup, int detector, float sidechain_hz);
/* In place. keyL / keyR: the signal whose level drives the reduction (NULL: L and R themselves). */
void comp_process(comp_t *c, float *L, float *R, const float *keyL, const float *keyR, int n);
/* Reduction being applied, in dB (0 none .. negative), for a meter. */
static inline float comp_reduction_db(const comp_t *c) { return c->gr; }

#endif /* COMP_H */
