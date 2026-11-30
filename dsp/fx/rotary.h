/* rotary.h — a rotating-speaker cabinet: the sound (summed to mono, through an optional tube drive like the cabinet's
 * own amplifier) is split at 800 Hz (Linkwitz-Riley, 24 dB/oct) between a horn for the highs and a drum for the lows,
 * each turning at its own speed with its own inertia (the horn speeds up in about a second, the drum in several), and
 * heard by two microphones on either side. The horn's sound reaches a microphone straight from its mouth and once more
 * off the cabinet's walls (from the other side of its turn, later): the path lengths change as it turns (the Doppler
 * vibrato, on modulated delay lines), its directivity changes the level and the brightness (bright when it faces the
 * microphone, dull and quiet away); the drum's scoop throws the lows to one side too: a deep tremolo and its own
 * Doppler, what a piano with its energy below the crossover is heard through. Slow (chorale), fast (tremolo) or stopped.
 * The geometry is computed once per block and ramped across it. Untouched while its mix is and was 0.
 * References: J. Smith, S. Serafin, J. Abel & D. Berners, "Doppler simulation and the Leslie" (DAFx 2002); J. Pekonen,
 * T. Pihlajamaki & V. Valimaki, "Computationally efficient Hammond organ synthesis" (DAFx 2011, the rotor speeds and
 * their acceleration); S. Linkwitz, "Active crossover networks for noncoincident drivers" (JAES 1976). */
#ifndef ROTARY_H
#define ROTARY_H

#include "../core/dsp.h"
#include "../filter/svf_tpt.h"
#include "dist.h"

#define ROTARY_DRY 64   /* the dry signal's line (a power of two): above the drum's delay up to 96 kHz */
#define ROTARY_LINE 256 /* samples per rotor's delay line (a power of two): 5.3 ms at 48 kHz, 2.7 ms at 96 kHz */

enum { ROTARY_STOP = 0, ROTARY_SLOW, ROTARY_FAST };

typedef struct {
    float sr, inv_sr;
    float line[2][ROTARY_LINE]; /* the drum's (lows) and the horn's (highs) signal */
    int w;
    float xs[3][2];             /* the crossover: a shared first section, then the low and the high second sections */
    svf_coef_t xc;              /* its coefficients (800 Hz, Q 0.707) */
    float ap[2][2];             /* the dry signal's all-pass, per channel: the crossover's phase */
    float dry[2][ROTARY_DRY];   /* the dry signal delayed like the drum, per channel: in time with the cabinet */
    float ph[2], f[2];          /* each rotor's angle (cycles) and speed (Hz) */
    float d_prev[2][2][2], g_prev[2][2][2]; /* [rotor][microphone][direct, reflected]: delay (samples) and gain */
    float lp[2], k_prev[2];     /* the horn's brightness per microphone: one-pole low-pass state and coefficient */
    float mix_prev;
    float drive_x, glide_k;     /* the amplifier's fade, 0 bypassed .. 1 in, and its glide per block (5 ms) */
    int dry_live;               /* the dry signal's all-pass and line hold something */
    int primed;                 /* the per-block values above are valid (after the first block) */
    dist_t drive;
    /* settings */
    float mix, accel, drive_amt, balance, spread;
    float rate[2][2];           /* [slow, fast][drum, horn]: the speeds (Hz) */
    int speed;
} rotary_t;

void rotary_init(rotary_t *r, float sample_rate);
void rotary_reset(rotary_t *r);
/* mix 0..1 (0 off: untouched, 1 all through the cabinet); speed ROTARY_STOP / SLOW / FAST; accel 0.25..4 (how fast
 * the rotors reach a new speed, 1 as the cabinet); drive 0..1 (the amplifier's tube drive, 0 clean); balance -1..1
 * (-1 the drum only, 0 both, 1 the horn only); spread 0..1 (the microphones' angle apart: 0 one place, mono; 1 on
 * opposite sides); slow_hz, fast_hz: the horn's two speeds (the drum turns at the cabinet's ratio to it). */
void rotary_set(rotary_t *r, float mix, int speed, float accel, float drive, float balance, float spread, float slow_hz,
                float fast_hz);
/* in place */
void rotary_process(rotary_t *r, float *L, float *R, int n);

#endif /* ROTARY_H */
