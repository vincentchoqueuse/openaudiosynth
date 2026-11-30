/* eq.h — a four-band parametric equalizer on the whole signal (an effect of the rack): a low shelf, two bells (peak
 * or dip, their width by Q) and a high shelf, each a state variable filter in TPT form whose outputs are mixed into the
 * band's response, so it stays stable and quiet while its settings move. Frequencies, gains and Qs glide (about 5 ms,
 * at control rate); a band at 0 dB is skipped. Switched on and off through a cross-fade over a block; off, the signal
 * passes untouched.
 * Reference: A. Simper, "Linear trapezoidal integrated state variable filter with low noise optimisation" (Cytomic
 * technical paper, 2013: bell and shelf responses from the SVF's low, band and high outputs); V. Zavalishin, "The
 * Art of VA Filter Design" (TPT). */
#ifndef EQ_H
#define EQ_H

#include "../core/dsp.h"
#include "../filter/svf_tpt.h"

#define EQ_BANDS 4 /* low shelf, bell 1, bell 2, high shelf */
#define EQ_SHELF_Q 0.7071f

typedef struct {
    svf_coef_t s;                 /* the SVF's coefficients */
    float m0, m1, m2;             /* the mix of its outputs (input, band, low) */
} eq_coef_t;

typedef struct {
    float sr, inv_sr;
    float freq[EQ_BANDS], gain[EQ_BANDS], q[EQ_BANDS]; /* targets: Hz, dB, Q */
    float lf[EQ_BANDS], g[EQ_BANDS], lq[EQ_BANDS];     /* where they are: log2 Hz, dB, log2 Q */
    float k;                                          /* the glide's one-pole coefficient, per block */
    eq_coef_t c[EQ_BANDS];
    float ic[2][EQ_BANDS][2]; /* integrator states, per channel and band */
    int on, snap;
    float mix_prev; /* 1 on, 0 off, ramped per block */
} eq_t;

void eq_init(eq_t *e, float sample_rate);
void eq_reset(eq_t *e);
void eq_set_on(eq_t *e, int on);
/* band 0..3: centre or corner frequency in Hz (clamped below 0.45 SR), gain in dB, Q (the bells' width; the shelves
 * keep EQ_SHELF_Q) */
void eq_set_band(eq_t *e, int band, float freq_hz, float gain_db, float q);
/* in place, n <= SYNTH_BLOCK */
void eq_process(eq_t *e, float *L, float *R, int n);

#endif /* EQ_H */
