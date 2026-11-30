/* piano.h — a modal piano: each note's strings are a bank of resonators (one per transverse mode, inharmonic, each
 * with its own decay) struck by a nonlinear felt hammer that is solved against them sample by sample while it
 * touches the string, so the tone follows the blow (harder: shorter contact, brighter, louder in a nonlinear way).
 * The unison strings and the second polarization are a smaller secondary bank driven by the same hammer: detuned and
 * losing less energy through the bridge than the in-phase motion, they give the beating and the double decay.
 * Loud notes stretch the string: the tension follows the squared transverse motion, and the products of pairs of
 * transverse modes drive the first longitudinal modes; both push on the bridge (the phantom partials at the sums and
 * differences of the partials, the metallic bass of a piano).
 * References: B. Bank, S. Zambon & F. Fontana, "A modal-based real-time piano synthesizer" (IEEE TASLP 2010, the
 * equation numbers below); B. Bank & J. Chabassier, "Model-based digital pianos: from physics to sound synthesis"
 * (IEEE SPM 2019); A. Chaigne & A. Askenfelt, "Numerical simulations of piano strings" (JASA 1994, hammer and string
 * values); G. Weinreich, "Coupled piano strings" (JASA 1977); H. Fletcher (JASA 1964) and H. A. Conklin (JASA 1996)
 * for the stiffness along the keyboard. */
#ifndef ENGINE_PIANO_H
#define ENGINE_PIANO_H

#include "../core/fastmath.h"
#include "../filter/resonator.h"
#include "engine.h"

/* a target with little fast memory lowers them (the board: target/h745/app/app_cm7.cmake) */
#ifndef PIANO_VOICES
#define PIANO_VOICES 16 /* notes held by the sustain pedal ring on: more than a synth's */
#endif
#ifndef PIANO_MODES
#define PIANO_MODES 96  /* transverse modes of a note at most (fewer in the treble: up to 14 kHz) */
#endif
#ifndef PIANO_SEC
#define PIANO_SEC 32    /* modes of the secondary bank (the unison and the second polarization) */
#endif
#ifndef PIANO_EXC
#define PIANO_EXC 40    /* transverse modes whose products drive the longitudinal motion (below fs/4 and 8 kHz) */
#endif
#define PIANO_LONG 8    /* longitudinal modes at most (below 0.4 fs) */

enum {
    PIANO_P_HARDNESS = 0, PIANO_P_STRIKE, PIANO_P_DECAY, PIANO_P_DAMPING, PIANO_P_INHARMONICITY,
    PIANO_P_UNISON, PIANO_P_AFTERSOUND, PIANO_P_PARTIALS, PIANO_P_DAMPER, PIANO_P_VOLUME, PIANO_P_WIDTH,
    PIANO_P_BEND_RANGE,
    /* appended: the longitudinal motion, its push on the bridge (phantom partials) */
    PIANO_P_PHANTOM,
    PIANO_P_COUNT
};
extern const param_desc_t piano_params[PIANO_P_COUNT];
extern const engine_ops_t piano_engine;

typedef struct {
    reso_t mode[PIANO_MODES];     /* the in-phase transverse modes; state scaled to the bridge force (eq. 9) */
    reso_t sec[PIANO_SEC];        /* the secondary bank */
    float g[PIANO_MODES];         /* each mode's gain from the hammer force (eqs. 5b, 14, 16 lumped) */
    float h[PIANO_MODES];         /* its weight in the string's displacement under the hammer (eq. 15 / eq. 16) */
    float ratio[PIANO_MODES], radius[PIANO_MODES]; /* frequency / f0 and decay per sample (kept to retune) */
    float g2[PIANO_SEC], ratio2[PIANO_SEC], radius2[PIANO_SEC];
    int nmodes, nsec;             /* modes built */
    int nact, nsec_act;           /* modes still sounding: the higher ones die first and stop being computed */
    /* the hammer (eqs. 12-13): position now and before (m), last force (N), mass term T^2 / m, felt K and p */
    float yh1, yh2, fh, kh, felt_k, felt_p;
    int hammer, contact_left, quiet;
    /* the longitudinal motion (Sec. V): the tension's gain on sum zi^2, the dynamic force's on sum zi_j zi_(j+s), the
     * longitudinal modes (driven by the odd force for odd k, the even one for even k; their static part removed) */
    reso_t lon[PIANO_LONG];
    float lon_g[PIANO_LONG], lon_dc[PIANO_LONG], lon_w[PIANO_LONG];
    float c_ten, c_dyn, hp_x, hp_y;
    int nexc, nlon, lon_on;
    float e_ref;
    float f0, vm_pitch;
    int released, damped;
    float pan_l, pan_r, energy;
} piano_voice_t;

typedef struct {
    float sr;
    float p[PIANO_P_COUNT];
    float bend, vol_prev, hp_r;
    uint32_t version;
    vpoly_t poly;
    piano_voice_t v[PIANO_VOICES];
} piano_t;

#endif /* ENGINE_PIANO_H */
