/* piano.h — a modal piano: each note's strings are a bank of resonators (one per transverse mode, inharmonic, each
 * with its own decay) struck by a nonlinear felt hammer that is solved against them sample by sample while it
 * touches the string, so the tone follows the blow (harder: shorter contact, brighter, louder in a nonlinear way).
 * The unison strings and the second polarization are a smaller secondary bank driven by the same hammer: detuned and
 * losing less energy through the bridge than the in-phase motion, they give the beating and the double decay.
 * Loud notes stretch the string: the tension follows the squared transverse motion, and the products of pairs of
 * transverse modes drive the first longitudinal modes; both push on the bridge (the phantom partials at the sums and
 * differences of the partials, the metallic bass of a piano).
 * Every note's bridge force goes through one soundboard shared by the engine: a set of damped resonances per channel on a
 * logarithmic frequency scale (Bank 2010, Sec. VII-B: fixed-pole parallel second-order filters), long below 300 Hz,
 * short and dense above, with gains of random sign that make the two channels differ (the wood's knock, its colour,
 * the width).
 * A second model, chosen by the setting model, is an electric piano with tines: the hammer strikes a thin cantilever
 * (the tine, clamped at one end: modes 1 : 6.27 : 17.5 : 34.4, the high ones short, the bell of the attack) coupled
 * to a heavier tone bar (two close normal modes: a slow beat, a double decay), and an electromagnetic pickup turns
 * the motion of the tine's free end into a voltage: the derivative of the flux of a magnet whose field falls off
 * across the tine's path, a smooth static nonlinearity of the tip's position (its harmonics fade long before
 * Nyquist: no oversampling). Where the tine
 * swings in front of the pole (voicing) and how far (the blow, bark) give its tone: hollow and all octaves when
 * centred, round when offset, barking when struck hard. No soundboard: the pickup's coil and the amplifier's
 * low-pass instead. A third model, measured, plays a recorded tine piano's modes (tines_measured.h): every note
 * and blow as the decaying sinusoids ESPRIT found in the recording, the player's bark, bell and decay on top.
 * References: B. Bank, S. Zambon & F. Fontana, "A modal-based real-time piano synthesizer" (IEEE TASLP 2010, the
 * equation numbers below); B. Bank & J. Chabassier, "Model-based digital pianos: from physics to sound synthesis"
 * (IEEE SPM 2019); A. Chaigne & A. Askenfelt, "Numerical simulations of piano strings" (JASA 1994, hammer and string
 * values); G. Weinreich, "Coupled piano strings" (JASA 1977); H. Fletcher (JASA 1964) and H. A. Conklin (JASA 1996)
 * for the stiffness along the keyboard. Tines: A. Falaize & T. Helie, "Passive simulation of the nonlinear
 * port-Hamiltonian modeling of a Rhodes piano" (J. Sound Vib. 2017); M. Munster, F. Pfeifle et al.,
 * "Nonlinearities and self-organization in the sound production of the Rhodes piano" (JASA 2014). */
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
#ifndef PIANO_BRIDGE_MODES
#define PIANO_BRIDGE_MODES 224 /* the soundboard's modes seen from the bridge (its admittance), 40 Hz .. 16 kHz */
#endif
#define PIANO_SYM 178   /* sympathetic strings: the 88 keys' fundamentals, the 2nd partials up to B4, the 3rd up to B3 */
#define PIANO_SYM_DEC 4 /* they ring at a quarter of the sample rate (their highest, C8, is still below its Nyquist) */
#define PIANO_BM_OCT 11 /* octaves of the conductance's trend, from 25 Hz */
#ifndef PIANO_BOARD
#define PIANO_BOARD 48  /* soundboard resonances per channel */
#endif

enum { PIANO_MODEL_ACOUSTIC = 0, PIANO_MODEL_TINE, PIANO_MODEL_MEASURED, PIANO_MODEL_REED };
#define PIANO_TINE_MODES 5 /* the tine's first mode and its tone-bar partner, then three higher tine modes */

enum {
    PIANO_P_HARDNESS = 0, PIANO_P_STRIKE, PIANO_P_DECAY, PIANO_P_DAMPING, PIANO_P_INHARMONICITY,
    PIANO_P_UNISON, PIANO_P_AFTERSOUND, PIANO_P_PARTIALS, PIANO_P_DAMPER, PIANO_P_VOLUME, PIANO_P_WIDTH,
    PIANO_P_BEND_RANGE,
    /* appended: the longitudinal motion, its push on the bridge (phantom partials) */
    PIANO_P_PHANTOM,
    /* appended: the soundboard, how much of the sound comes through it and its size */
    PIANO_P_SOUNDBOARD, PIANO_P_BOARD_SIZE,
    /* appended: what was fixed in the model, now set by ear (their defaults keep the sound as it was) */
    PIANO_P_BRIDGE, PIANO_P_BASS_SUSTAIN, PIANO_P_DECAY_TRACK, PIANO_P_HAMMER_MASS, PIANO_P_VELOCITY_CURVE,
    PIANO_P_BOARD_DAMPING, PIANO_P_BOARD_TONE,
    /* appended: the model (acoustic or tines) and the tine model's own settings */
    PIANO_P_MODEL, PIANO_P_BELL, PIANO_P_BELL_DECAY, PIANO_P_TONEBAR, PIANO_P_BEAT, PIANO_P_VOICING, PIANO_P_BARK,
    PIANO_P_TONE,
    /* appended: what makes each key and each blow its own (the board's fine structure, the strings' tuning) */
    PIANO_P_BOARD_GRAIN, PIANO_P_UNISON_SCATTER, PIANO_P_VARIATION,
    /* appended: the tine model's keys, each voiced a little differently */
    PIANO_P_KEY_SCATTER,
    /* appended: the instrument's serial number and how far it departs from the model */
    PIANO_P_SEED, PIANO_P_DEVIATION,
    /* appended: the undamped strings ringing with the others (the pedal's halo) */
    PIANO_P_SYMPATHY,
    /* appended: what cannot be heard is no longer computed (a lighter piano for the boards) */
    PIANO_P_OPTIMIZED,
    PIANO_P_STRETCH,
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
    int16_t nmodes, nsec;         /* modes built */
    int16_t nact, nsec_act;       /* modes still sounding: the higher ones die first and stop being computed */
    /* the hammer (eqs. 12-13): position now and before (m), last force (N), mass term T^2 / m, felt K and p */
    float yh1, yh2, fh, kh, felt_k, felt_p;
    float f_cap; /* the felt's force per metre of squeeze at most: where the explicit contact would run away */
    int hammer, contact_left, quiet;
    /* the longitudinal motion (Sec. V): the tension's gain on sum zi^2, the dynamic force's on sum zi_j zi_(j+s), the
     * longitudinal modes (driven by the odd force for odd k, the even one for even k; their static part removed) */
    reso_t lon[PIANO_LONG];
    float lon_g[PIANO_LONG], lon_dc[PIANO_LONG], lon_w[PIANO_LONG];
    float c_ten, c_dyn, hp_x, hp_y;
    int16_t nexc;      /* (small counts in small types: the board's fast memory is full to the byte) */
    int8_t nlon, lon_on;
    float e_ref;
    float e_floor;                /* a mode under this energy is no longer computed */
    /* the tine model (in mode[0 .. PIANO_TINE_MODES - 1]): each mode's displacement at the tip (bell included), the
     * pickup's flux at the last sample */
    float tip[PIANO_TINE_MODES];
    float phi_prev;
    float tine_u0, tine_bark;      /* this key's voicing and bark (its pickup's place, key_scatter) */
    int model;
    float vel;                     /* the blow (0..1): the measured model's layers, again at a rebuild */
    float jit_x, jit_k;            /* this blow's own strike point and felt (-1..1): no two blows alike */
    float f0, vm_pitch;
    float stretch;                /* the key's place in the stretched tuning (semitones; 0 off the acoustic model) */
    int released, damped;
    uint32_t version, built_at;      /* the settings it was built with, and when */
    float pan_l, pan_r, energy;
} piano_voice_t;

typedef struct {
    float sr;
    float p[PIANO_P_COUNT];
    float bend, vol_prev, hp_r;
    reso_t board[2][PIANO_BOARD];   /* the soundboard: left and right resonances */
    float board_g[2][PIANO_BOARD];   /* their gains (random signs, the board's tilt, normalized) */
    float board_prev, board_size;    /* amount of the last block, size the resonances were built for */
    float board_damping, board_tone; /* and their damping and tone */
    uint32_t board_built;            /* when */
    /* the board's modes at the bridge: frequency (Hz, for size 1), wavenumber along the bridge (turns) and phase;
     * the conductance's smooth trend (log2, an octave apart from 25 Hz: taken away, only the fine structure left) */
    float bm_f[PIANO_BRIDGE_MODES], bm_kx[PIANO_BRIDGE_MODES], bm_ph[PIANO_BRIDGE_MODES], bm_trend[PIANO_BM_OCT];
    float bm_rtrend[PIANO_BM_OCT];   /* the trend of the board's transfer to the listener (its fine structure: radiation_grain) */
    int nbm;
    uint32_t rng;                    /* the blows' variation */
    float inst_seed, inst_dev;       /* the seed and deviation the board and the bridge were built for */
    /* the sympathetic strings (each key's own, struck by no hammer): driven by the bridge, at SR / PIANO_SYM_DEC; free
     * (undamped) under the pedal and on the top keys, damped otherwise and while their key sounds itself */
    reso_t sym[PIANO_SYM];
    float sym_g[PIANO_SYM], sym_pl[PIANO_SYM], sym_pr[PIANO_SYM], sym_rf[PIANO_SYM], sym_f[PIANO_SYM];
    uint8_t sym_key[PIANO_SYM];
    int8_t sym_free[PIANO_SYM];      /* -1: to set */
    int quiet_max;                   /* samples without force after which a hammer has left its string */
    float sym_built[7];              /* the settings the strings were built for */
    float sym_lp, sym_hl[3], sym_hr[3]; /* the input's low-pass, the last three outputs (interpolated up) */
    int sym_phase;
    int board_on;                    /* 0 once it has fallen silent with no note (no longer computed) */
    float lp_l, lp_r;                /* the tine model's pickup coil and amplifier: a low-pass */
    float rhp_l, rhp_r;              /* the reed pickup's high-pass (the low-pass taken away) */
    uint32_t version, blocks;        /* settings changed / blocks rendered */
    vpoly_t poly;
    piano_voice_t v[PIANO_VOICES];
} piano_t;

#endif /* ENGINE_PIANO_H */
