/* piano.c — the modal piano engine (see piano.h). A mode is the complex one-pole of resonator.h: z <- p z + g x,
 * output Im(z), whose impulse response is the sampled impulse response of the string mode with its leading zero
 * (eqs. 10-11): the string displacement under the hammer at sample n does not depend on the hammer force at n, so
 * the hammer and the string are solved one after the other with no delay-free loop (Sec. IV). While the hammer
 * touches the string every mode is turned sample by sample; then the modes ring by themselves, two at a time, and
 * those that have died away (the high ones first) are no longer computed. The low modes that drive the longitudinal
 * motion (phantom partials) turn sample by sample too, since their products are needed at every sample: the
 * tension (eq. 26) and one dynamic force for the odd longitudinal modes and one for the even ones (Sec. V-B2). */
#include "piano.h"
#include "../osc/tines_measured.h"
#include "../core/fastmath.h"

#define PIANO_BOARD_HP 80.0f      /* the board radiates little below (Hz, second order): a bass note is heard by its partials */
#define PIANO_BOARD_SHELF 300.0f   /* the body's lows over its mids: the transfer two recorded grands ask of the bare */
#define PIANO_BOARD_LOW 6.0f       /* bridge force, +6 dB under ~150 Hz ... */
#define PIANO_BOARD_MID -4.0f      /* ... and -4 dB above ~600 Hz (dB) */
#define PIANO_BOARD_TRIM 0.6f      /* its level, so that a middle note keeps the bare strings' */
#define PIANO_BOARD_Q 13.5f        /* the resonances' Q in the middle: with their signs alternate, they join without notches */
#define PIANO_GAIN 0.018f          /* bridge force (N) to output: about -18 dBFS for a forte C4 */
#define PIANO_FMAX 14000.0f        /* no mode above (and never above 0.45 SR) */
#define PIANO_SILENT 1e-12f        /* a mode's |z|^2 under this no longer counts (-120 dB) */
#define PIANO_NO_DAMPER 89         /* the top strings have no dampers (from F6 up) */
#define PIANO_CONTACT_GAP 0.001f   /* with no force for this long (s), the hammer has left (it was 48 samples at any rate) */
#define PIANO_CONTACT_MAX 0.025f   /* the hammer leaves for good after 25 ms at most */
#define PIANO_BM_ETA 0.02f         /* the board's loss factor (Ege et al. 2013: 1-3 %) */
#define PIANO_JIT_X 0.08f          /* at full variation, a blow's strike point varies by this fraction */
#define PIANO_JIT_K 0.16f          /* and its felt's stiffness */
/* what the deviation draws (dsp_deviate), one id each */
enum { DEV_STIFF_LAW = 1, DEV_LOSS_LAW, DEV_FELT_P, DEV_STRIKE, DEV_BOARD_SIZE, DEV_BOARD_TONE, DEV_TINE_BELL,
       DEV_TINE_BEAT = DEV_TINE_BELL + 3, DEV_TINE_PICKUP, DEV_PARTIAL = 64 };
#define PIANO_PHANTOM_TRIM 0.4f    /* the longitudinal part's level: ff G1 at full coupling near the note's level (0.4 since
                                      * the heavier bass hammers: they move the strings more, and the bass must not
                                      * turn metallic) */
/* optimized: what the ear cannot tell apart is not computed */
#define PIANO_OPT_REL 1e-7f        /* a partial 70 dB under the note's energy after the blow (masked by the others) */
#define PIANO_OPT_LON 1e-2f        /* the longitudinal part stops 20 dB down instead of 30 (it is then 40 dB down) */
#define PIANO_RADIATION 1.0f      /* the board's fine structure on the partials' levels, at board_grain 1: 1 = a dense
                                    * response's own spread (5.6 dB), as two recorded grands' partials show above 600 Hz */
#define PIANO_SPREAD 0.04f         /* the strike point's spread (felt width, unison strings), fraction of length */

static const char *const model_labels[] = {"acoustic", "tines", "measured", "reed", NULL};
static const char *const off_on_labels[] = {"off", "on", NULL};

const param_desc_t piano_params[PIANO_P_COUNT] = {
    PARAM(PIANO_P_HARDNESS, "hardness", "exciter.hardness", 0.0f, 1.0f, 0.5f, PARAM_LIN, "", 1, NULL,
          "felt of the hammers: 0 = soft and worn (darker, rounder), 1 = hard and voiced bright; the blow always "
          "matters: a harder blow squeezes the felt, which stiffens"),
    PARAM(PIANO_P_STRIKE, "strike", "exciter.position", 0.06f, 0.25f, 0.12f, PARAM_LIN, "", 1, NULL,
          "where the hammer strikes the string, as a fraction of its length: about 1/8 on a piano; nearer the end "
          "is brighter and thinner, further in is rounder (the partials with a node there are not struck)"),
    PARAM(PIANO_P_DECAY, "decay", "resonator.decay", 1.0f, 30.0f, 7.5f, PARAM_EXP, "s", 1, NULL,
          "how long the strings ring (T60 of C4's fundamental); lower notes ring longer, higher ones shorter"),
    PARAM(PIANO_P_DAMPING, "damping", "resonator.damping", 0.0f, 4.0f, 1.0f, PARAM_LIN, "", 1, NULL,
          "how much faster the high partials die than the low ones (the string's internal losses): 0 = all the "
          "same, metallic; 0.15 = a grand as measured (its middle's partials ring on); 1 and above = dull, a felt "
          "or worn piano (too much makes the middle sound plucked)"),
    PARAM(PIANO_P_INHARMONICITY, "inharmonicity", "resonator.inharmonicity", 0.0f, 4.0f, 1.0f, PARAM_LIN, "", 1, NULL,
          "string stiffness relative to a concert grand's (its partials sharpen as k sqrt(1 + B k^2), more in the "
          "treble): 0 = harmonic, 1 = a grand, 2-4 = a small upright's short strings"),
    PARAM(PIANO_P_UNISON, "unison", "resonator.unison", 0.0f, 6.0f, 1.0f, PARAM_LIN, "cent", 1, NULL,
          "mistuning of the strings of a note (beating in the aftersound): 0.5-1 a tuned grand, 3-6 honky-tonk"),
    PARAM(PIANO_P_AFTERSOUND, "aftersound", "resonator.aftersound", 0.0f, 1.0f, 0.5f, PARAM_LIN, "", 1, NULL,
          "the double decay: the strings moving together lose energy fast through the bridge (the prompt sound), "
          "those out of phase ring on quietly (the aftersound); 0 = one even decay, 1 = a marked attack, a long tail"),
    PARAM(PIANO_P_PARTIALS, "partials", "resonator.modes", 8.0f, 96.0f, 64.0f, PARAM_INT, "", 0, NULL,
          "string modes computed per note at most (the treble needs far fewer, up to 14 kHz): fewer = less CPU, a "
          "duller bass"),
    PARAM(PIANO_P_DAMPER, "damper", "resonator.release", 0.03f, 3.0f, 0.3f, PARAM_EXP, "s", 1, NULL,
          "how fast the felt dampers stop a released note (T60); the top notes have no dampers and ring on"),
    PARAM(PIANO_P_VOLUME, "volume", "output.volume", -60.0f, 24.0f, 0.0f, PARAM_DB, "dB", 1, NULL, "engine volume in dB"),
    PARAM(PIANO_P_WIDTH, "width", "piano.width", 0.0f, 1.0f, 0.5f, PARAM_LIN, "", 1, NULL,
          "stereo along the keyboard, as heard from the pianist's seat: the bass on the left, the treble on the right"),
    PARAM(PIANO_P_BEND_RANGE, "bend_range", "voice.bend_range", 0.0f, 24.0f, 2.0f, PARAM_INT, "st", 0, NULL,
          "pitch-bend range in semitones"),
    PARAM(PIANO_P_PHANTOM, "phantom", "piano.phantom", 0.0f, 1.0f, 0.3f, PARAM_LIN, "", 1, NULL,
          "the longitudinal motion of loud strings reaching the soundboard: the phantom partials at the sums of the "
          "partials, the metallic, growling bass of a piano played hard (it grows with the square of the blow); "
          "0 = none, saves CPU"),
    PARAM(PIANO_P_SOUNDBOARD, "soundboard", "resonator.soundboard", 0.0f, 1.0f, 0.8f, PARAM_LIN, "", 1, NULL,
          "how much of the sound comes through the soundboard: the wood's knock at the attack, the body's colour and "
          "ring, the width between the two channels; 0 = the strings' bare force on the bridge (thin, plucked)"),
    PARAM(PIANO_P_BOARD_SIZE, "board_size", "piano.board_size", 0.5f, 2.0f, 1.0f, PARAM_EXP, "", 1, NULL,
          "size of the soundboard and case: larger = lower, deeper body resonances (a concert grand), smaller = a "
          "boxier upright or a toy"),
    PARAM(PIANO_P_BRIDGE, "bridge", "piano.bridge", 0.0f, 8.0f, 2.0f, PARAM_LIN, "", 1, NULL,
          "how fast the strings moving together lose their energy through the bridge, at C4 (1/s, times the "
          "aftersound): the prompt sound's decay; 0 = it rings as long as the aftersound, 4-8 = a dry, percussive attack"),
    PARAM(PIANO_P_BASS_SUSTAIN, "bass_sustain", "piano.bass_sustain", 0.0f, 2.0f, 0.6666667f, PARAM_LIN, "", 1, NULL,
          "how much longer the bass's prompt sound rings: the bridge loss halves this many times an octave down from "
          "C4; 0 = the bass dies as fast as the middle (plucked), 1-2 = long, singing bass notes"),
    PARAM(PIANO_P_DECAY_TRACK, "decay_track", "piano.decay_track", 0.0f, 2.0f, 0.9f, PARAM_LIN, "", 1, NULL,
          "how much longer low notes ring than high ones: octaves of ringing time per octave of keyboard; 0 = every "
          "note rings as long, 0.9 = a piano, 2 = short treble, endless bass"),
    PARAM(PIANO_P_HAMMER_MASS, "hammer_mass", "piano.hammer_mass", 0.25f, 4.0f, 1.0f, PARAM_EXP, "", 1, NULL,
          "weight of the hammers relative to a grand's: heavier ones stay longer on the string (rounder, darker, "
          "louder), lighter ones bounce off quickly (brighter, thinner)"),
    PARAM(PIANO_P_VELOCITY_CURVE, "velocity_curve", "piano.velocity_curve", 0.5f, 3.0f, 1.1f, PARAM_EXP, "", 1, NULL,
          "how the velocity sets the hammer's speed (speed = velocity^curve): below 1 even a light touch is loud, "
          "1.1 = a recorded grand (its level within 1.3 dB from velocity 30 to 124), 3 = a wide range, soft notes "
          "very soft"),
    PARAM(PIANO_P_BOARD_DAMPING, "board_damping", "piano.board_damping", 0.25f, 4.0f, 1.0f, PARAM_EXP, "", 1, NULL,
          "damping of the soundboard's resonances: low = a case that rings and booms, high = a dry, tight body"),
    PARAM(PIANO_P_BOARD_TONE, "board_tone", "piano.board_tone", -6.0f, 6.0f, 0.0f, PARAM_LIN, "dB", 1, NULL,
          "tilt of the soundboard's resonances around 1 kHz, in dB an octave: negative = a dark, woody body, "
          "positive = a bright, airy one"),
    PARAM(PIANO_P_MODEL, "model", "piano.model", 0.0f, 3.0f, 0.0f, PARAM_INT, "", 0, model_labels,
          "the instrument: acoustic (strings, hammers of felt, a soundboard), tines (an electric piano modelled: a "
          "struck tine and its tone bar before an electromagnetic pickup) or measured (a recorded tine piano's modes, "
          "every note and blow as measured; bark, bell, decay, tone and the dampers still act) or reed (a reed electric "
          "piano: a struck steel reed in the slot of an electrostatic pickup, nasal and barking when pushed); a note "
          "keeps the model it was struck with"),
    PARAM(PIANO_P_BELL, "bell", "piano.bell", 0.0f, 2.0f, 0.6f, PARAM_LIN, "", 1, NULL,
          "tines: level of the tine's higher modes, the bell of the attack (0 = none, 2 = a glassy chime)"),
    PARAM(PIANO_P_BELL_DECAY, "bell_decay", "piano.bell_decay", 0.01f, 2.0f, 0.08f, PARAM_EXP, "s", 1, NULL,
          "tines: how long the bell rings (T60 at C4, shorter above): a real tine is nearly a sine within tens of ms"),
    PARAM(PIANO_P_TONEBAR, "tonebar", "piano.tonebar", 0.0f, 1.0f, 0.4f, PARAM_LIN, "", 1, NULL,
          "tines: how much the tone bar rings with the tine (its slower decay, the beat with the tine); 0 = the tine "
          "alone, one even decay"),
    PARAM(PIANO_P_BEAT, "beat", "piano.beat", 0.0f, 6.0f, 1.5f, PARAM_LIN, "cent", 1, NULL,
          "tines: the tine and its tone bar a few cents apart: a slow beat in the sustain"),
    PARAM(PIANO_P_VOICING, "voicing", "piano.voicing", 0.0f, 1.5f, 0.5f, PARAM_LIN, "", 1, NULL,
          "tines: where the tine swings in front of the pickup's pole, in widths of its field: 0 = centred (hollow, "
          "the octave above), 0.3-0.7 = round and full, more = thinner and cleaner"),
    PARAM(PIANO_P_BARK, "bark", "piano.bark", 0.25f, 4.0f, 1.0f, PARAM_EXP, "", 1, NULL,
          "tines: how far the tine swings across the pickup's field (the tine closer to the pickup): more = it "
          "growls and barks sooner when played hard; the level stays about the same"),
    PARAM(PIANO_P_TONE, "tone", "piano.tone", 500.0f, 16000.0f, 5000.0f, PARAM_EXP, "Hz", 1, NULL,
          "tines: the pickup's coil and the amplifier, a gentle low-pass: lower = darker, warmer"),
    PARAM(PIANO_P_BOARD_GRAIN, "board_grain", "piano.board_grain", 0.0f, 2.0f, 1.0f, PARAM_LIN, "", 1, NULL,
          "how unevenly the partials ring: each loses its energy into the soundboard as the board's modes lie near it "
          "or not, so some die fast and others ring on, differently on every key; 0 = smooth (synthetic), 1 = as "
          "measured on recorded grands"),
    PARAM(PIANO_P_UNISON_SCATTER, "unison_scatter", "piano.unison_scatter", 0.0f, 1.0f, 0.6f, PARAM_LIN, "", 1, NULL,
          "how much the strings' mistuning differs from partial to partial: the beats come irregular, partial by "
          "partial; 0 = every partial beats alike (the chorus of two detuned oscillators)"),
    PARAM(PIANO_P_VARIATION, "variation", "piano.variation", 0.0f, 1.0f, 0.5f, PARAM_LIN, "", 1, NULL,
          "how much each blow differs from the last: the strike point and the felt move a little, so a repeated note "
          "is never a copy; 0 = every blow identical"),
    PARAM(PIANO_P_KEY_SCATTER, "key_scatter", "piano.key_scatter", 0.0f, 2.0f, 1.0f, PARAM_LIN, "", 1, NULL,
          "tines: how unevenly the keys are voiced, as on a real instrument: each key's pickup a little off, its tine "
          "a little closer or further, its tone bar tuned a little apart, its decay its own (fixed per key); 0 = "
          "every key alike, 1 = as measured on a recorded instrument"),
    PARAM_SEED(PIANO_P_SEED, "piano.seed", "its soundboard, its keys and their tuning"),
    PARAM_DEVIATION(PIANO_P_DEVIATION, "piano.deviation",
                    "the strings' stiffness and losses follow other laws, the partials move off their places, the "
                    "hammer's felt, the soundboard, the tines' bell, tone bar and pickup change"),
    PARAM(PIANO_P_SYMPATHY, "sympathy", "piano.sympathy", 0.0f, 1.0f, 0.5f, PARAM_LIN, "", 1, NULL,
          "the undamped strings ringing with the ones struck: under the sustain pedal every string answers the "
          "partials it shares (the halo of a pedalled piano), and the top strings, which have no dampers, always; "
          "0 = none"),
    PARAM(PIANO_P_OPTIMIZED, "optimized", "piano.optimized", 0.0f, 1.0f, 0.0f, PARAM_INT, "", 0, off_on_labels,
          "a lighter piano (about a third less work): what cannot be heard is no longer computed, the partials once "
          "70 dB under the note's blow and the phantom partials once 40 dB down; the same sound, for the boards' budget"),
    PARAM(PIANO_P_STRETCH, "stretch", "piano.stretch", 0.0f, 1.0f, 1.0f, PARAM_LIN, "", 0, NULL,
          "the tuner's stretch (acoustic model): octaves tuned on the strings' own stretched partials, so the bass sits "
          "a few cents low and the treble a few cents high, as on every piano (about -6 cents at A1, +5 at C6); "
          "0 = strict equal temperament, as a synth beside it"),
};

/* ---------------- a piano's strings and hammers along the keyboard ---------------- */

/* a value given at a few notes, interpolated in log between them (clamped at the ends) */
typedef struct { float note, value; } key_point_t;
static float along_keys(const key_point_t *t, int n, float note)
{
    if (note <= t[0].note)
        return t[0].value;
    for (int i = 1; i < n; i++)
        if (note < t[i].note) {
            const float x = (note - t[i - 1].note) / (t[i].note - t[i - 1].note);
            return fm_exp2(fm_log2(t[i - 1].value) + x * (fm_log2(t[i].value) - fm_log2(t[i - 1].value)));
        }
    return t[n - 1].value;
}

/* linear mass of the strings (kg/m): copper-wound in the bass, plain steel above (Chaigne & Askenfelt; Conklin) */
static const key_point_t MASS[] = {{21.0f, 0.06f}, {40.0f, 0.012f}, {52.0f, 0.0045f}, {108.0f, 0.0039f}};
/* hammer mass (kg) and felt stiffness K (N/m^p): heavy, soft hammers in the bass, light and hard in the treble */
static const key_point_t HAMMER_M[] = {{21.0f, 0.011f}, {36.0f, 0.008f}, {60.0f, 0.00297f}, {96.0f, 0.0022f}, {108.0f, 0.002f}};
static const key_point_t FELT_K[] = {{21.0f, 1.5e8f}, {36.0f, 4e8f}, {60.0f, 4.5e9f}, {96.0f, 1e11f}, {108.0f, 2e11f}};
static const key_point_t FELT_P[] = {{21.0f, 2.2f}, {36.0f, 2.3f}, {60.0f, 2.5f}, {96.0f, 3.0f}, {108.0f, 3.0f}};
#define KEYS(t) t, (int)(sizeof t / sizeof t[0])

/* the stiffness B along the keyboard (Fletcher 1964, Conklin 1996): log10 B rises 0.039 a semitone above C3; the
 * wound strings keep it level from C3 down to A1 (two recorded grands: 0.9 to 1.2e-4 at A1, 1.1 to 1.7e-4 at C3), and it
 * rises again in the last octave, where the strings cannot be made longer */
static float piano_b(float note)
{
    const float n = dsp_clampf(note, 21.0f, 108.0f);
    const float lg = n >= 48.0f ? 0.039f * (n - 60.0f) : -0.468f + (n < 33.0f ? 0.022f * (33.0f - n) : 0.0f);
    return 3.5e-4f * fm_exp2(3.32192809f * lg);
}
static int piano_strings(int note) { return note < 29 ? 1 : note < 44 ? 2 : 3; }

/* The tuner's stretch at a key, in semitones from equal temperament (A4 stays). An octave is tuned beatless on a pair
 * of partials, the upper note's m-th on the lower's 2m-th: with partials at k f sqrt(1 + B k^2) it comes out wider
 * than 2 by 1200 log2 sqrt((1 + 4 m^2 B) / (1 + m^2 B)), about 2597 m^2 B cents. Octaves 2:1 from C4 up, 4:2 down to
 * E2, 6:3 below, summed key by key from A4 with the engine's own stiffness (Railsback's curve; Rigaud, David & Daudet
 * 2013; Giordano 2015). Against two recorded grands' fundamentals (cents from A4): A1 -5.6 for -9.1 and -6.0,
 * A2 -3.4 for -6.9 and -3.1, C5 +0.6 for +3.6 and +2.1, C6 +5.1 for +5.6 and +6.7, A6 +13.8 for +10.1 and +8.2. */
static float piano_stretch(const piano_t *e, int note)
{
    const float amount = e->p[PIANO_P_STRETCH] * e->p[PIANO_P_INHARMONICITY];
    if (amount <= 0.0f)
        return 0.0f;
    const int n = dsp_clampi(note, 21, 108);
    float c = 0.0f;
    for (int j = 69; j < n; j++)
        c += piano_b((float)j);
    for (int j = n; j < 69; j++) {
        const float m = j >= 60 ? 1.0f : j >= 40 ? 2.0f : 3.0f;
        c -= m * m * piano_b((float)j);
    }
    return dsp_clampf(amount * (2597.0f / 1200.0f) * c, -0.35f, 0.35f);
}

/* ---------------- a note's modes ---------------- */

static void mode_set(reso_t *r, float f, float radius, float inv_sr)
{
    float cs = fm_cos(f * inv_sr), sn = fm_sin(f * inv_sr);
    const float inv = 1.5f - 0.5f * (cs * cs + sn * sn); /* one Newton step: |(cs, sn)| = 1 */
    r->c = radius * cs * inv;
    r->s = radius * sn * inv;
}

static float radius_of(float sigma, float sr) { return fm_exp2(-FM_LOG2E * sigma / sr); }

/* ---------------- the bridge's admittance (Ege, Boutillon & Rebillat 2013; Bank et al. 2010) ----------------
 * The soundboard seen from the bridge: modes of an orthotropic plate, about 20 Hz apart up to 1 kHz, then further
 * apart (the ribs) with a loss factor of 2 %, so that they overlap by about one. A string partial loses energy into
 * the board as the conductance Re Y at its frequency and at its key's place on the bridge: near a board mode it dies
 * fast, between two it rings on. Each mode's shape along the bridge is a sine whose wavenumber grows as sqrt(f)
 * (bending waves). The draws are fixed: every key of the piano has its own, always the same, uneven partials. */
static float bm_spacing(float f) { return dsp_maxf(20.0f, 0.022f * f); }

/* The board at f (Hz, on a board of size 1) seen from the place x (0..1) along the bridge, from its modes near f.
 * Returns the conductance there, times the mode spacing; *rad gets the power of the transfer from the bridge to a
 * listener, |sum phi_m(x) psi_m / (w_m^2 - w^2 + i eta w_m w)|^2 with psi_m = +-1 each mode's share of the radiated
 * sound (a fixed draw): where the modes add or cancel at that frequency. */
static float bridge_response(const piano_t *e, float f, float x, float *rad)
{
    int lo = 0, hi = e->nbm;
    while (lo < hi) { /* the first mode above 0.85 f */
        const int mid = (lo + hi) >> 1;
        if (e->bm_f[mid] < 0.85f * f)
            lo = mid + 1;
        else
            hi = mid;
    }
    float g = 1e-9f, hr = 0.0f, hi2 = 0.0f;
    for (int m = lo; m < e->nbm && e->bm_f[m] < 1.18f * f; m++) {
        const float fm = e->bm_f[m], phi = fm_sin(e->bm_kx[m] * x + e->bm_ph[m]);
        const float d = fm * fm - f * f, b = PIANO_BM_ETA * fm * f;
        const float den = 1.0f / (d * d + b * b);
        g += phi * phi * b * f * den / fm; /* Re of i w / (w_m^2 - w^2 + i eta w_m w), per mode mass */
        const float psi = ((uint32_t)(e->bm_ph[m] * 65536.0f) & 1u) ? phi : -phi;
        hr += psi * d * den, hi2 += psi * b * den;
    }
    const float sp = bm_spacing(f);
    *rad = (hr * hr + hi2 * hi2) * f * f * sp * sp + 1e-12f;
    return g * sp;
}

/* a partial against the board's trend, in octaves: its loss into the board (where the board's modes lie, at most
 * +-2), and in *rad the power it is radiated with (-4 .. +2: the notches of a dense response are deeper than its peaks
 * are high) */
static float bridge_grain(const piano_t *e, float f, float x, float *rad)
{
    const float o = dsp_clampf(fm_log2(f * (1.0f / 25.0f)), 0.0f, (float)(PIANO_BM_OCT - 1) - 0.001f);
    const int i = (int)o;
    const float t = o - (float)i;
    float r;
    const float g = bridge_response(e, f, x, &r);
    *rad = dsp_clampf(fm_log2(r) - (e->bm_rtrend[i] + t * (e->bm_rtrend[i + 1] - e->bm_rtrend[i])), -4.0f, 2.0f);
    return dsp_clampf(fm_log2(g) - (e->bm_trend[i] + t * (e->bm_trend[i + 1] - e->bm_trend[i])), -2.0f, 2.0f);
}

static void bridge_build(piano_t *e)
{
    uint32_t rng = dsp_seed(0x5B0A7Du + dsp_seed_offset(e->p[PIANO_P_SEED]));
    int n = 0;
    for (float f = 40.0f; f < 16000.0f && n < PIANO_BRIDGE_MODES; n++) {
        e->bm_f[n] = f;
        e->bm_kx[n] = 7.0f * fm_sqrt(f * (1.0f / 1000.0f)) * (0.8f + 0.4f * dsp_rand_unipolar(&rng));
        e->bm_ph[n] = dsp_rand_unipolar(&rng);
        f += bm_spacing(f) * (0.5f + dsp_rand_unipolar(&rng));
    }
    e->nbm = n;
    /* the trends: the mean of log2 conductance and of log2 radiated power in each octave, over the octave and along
     * the bridge */
    for (int o = 0; o < PIANO_BM_OCT; o++) {
        float sum = 0.0f, rsum = 0.0f;
        for (int i = 0; i < 24; i++)
            for (int j = 0; j < 8; j++) {
                float r;
                sum += fm_log2(bridge_response(e, 25.0f * fm_exp2((float)o + ((float)i - 11.5f) / 24.0f),
                                               ((float)j + 0.5f) * 0.125f, &r));
                rsum += fm_log2(r);
            }
        e->bm_trend[o] = sum * (1.0f / 192.0f);
        e->bm_rtrend[o] = rsum * (1.0f / 192.0f);
    }
}

/* The secondary bank of a note, on its k transverse modes built above: the strings out of phase (several strings:
 * mistuned, no extra bridge loss) or the second polarization (one string: a hair apart, a little less lossy), driven
 * quietly by the same hammer. b1, b2: the string's own losses. Returns its number of modes. */
static int build_secondary(piano_t *e, piano_voice_t *v, int note, int k, float b1, float b2)
{
    const float *p = e->p, sr = e->sr, inv_sr = 1.0f / sr;
    const float f0 = v->f0, as = p[PIANO_P_AFTERSOUND];
    const int nstr = piano_strings(note);
    const int ns = k < PIANO_SEC ? k : PIANO_SEC;
    const float cents = nstr > 1 ? p[PIANO_P_UNISON] : 0.4f * p[PIANO_P_UNISON];
    uint32_t tune = dsp_seed(0x7E11u + 977u * (uint32_t)note + dsp_seed_offset(p[PIANO_P_SEED])); /* a key's tuning: the same each time it is played */
    const float level = nstr > 1 ? 0.03f + 0.12f * as : 0.04f;
    const float loss = nstr > 1 ? 1.0f : 0.7f;
    for (int j = 0; j < ns; j++) {
        /* the strings' mistuning differs from partial to partial (their stiffness and terminations differ): the
         * beats are irregular, not the even chorus of two detuned oscillators */
        const float det = fm_exp2(cents * (1.0f + p[PIANO_P_UNISON_SCATTER] * dsp_rand_bipolar(&tune)) * (1.0f / 1200.0f));
        const float f = f0 * v->ratio[j] * det;
        v->ratio2[j] = v->ratio[j] * det;
        v->radius2[j] = radius_of(loss * (b1 + b2 * f * f), sr);
        mode_set(&v->sec[j], dsp_minf(f, 0.45f * sr), v->radius2[j], inv_sr);
        v->g2[j] = v->g[j] * level;
    }
    return ns;
}

/* The longitudinal motion of a note (Sec. V): its first mode 15 times the note in the wound bass, c / 2L above (steel:
 * c = 5.1 km/s), ES from it (eq. 21); the tension (eq. 26) and the dynamic forces (eq. 22b) over the transverse modes
 * below fs/4 (no aliasing of their sums) and 8 kHz, with the states in bridge-force units (n y_n = z L / (pi T0));
 * each longitudinal mode loses its static part (eq. 28), Q 300. L, mu, T0: the string's length, mass and tension. */
static void build_longitudinal(piano_t *e, piano_voice_t *v, int note, int k, float L, float mu, float T0)
{
    const float sr = e->sr, inv_sr = 1.0f / sr, n = (float)note, f0 = v->f0;
    const int nstr = piano_strings(note);
    const float fl = n < 40.0f ? 15.0f * f0 : 2550.0f / L;
    const float ES = mu * (2.0f * L * fl) * (2.0f * L * fl);
    const float inv_t2 = 1.0f / (T0 * T0);
    /* each of the nstr strings moves 1/nstr of the bank: the squares summed over the strings are 1/nstr of the bank's */
    v->c_ten = 0.25f * ES * inv_t2 / (float)nstr;
    v->c_dyn = -0.78539816f * ES * inv_t2 / (float)nstr; /* -ES pi / (4 T0^2), times the mode shift */
    const float fexc = dsp_minf(8000.0f, 0.25f * sr);
    int ne = 0;
    while (ne < k && ne < PIANO_EXC && f0 * v->ratio[ne] < fexc)
        ne++;
    v->nexc = ne;
    int nl = 0;
    for (; nl < PIANO_LONG && (float)(nl + 1) * fl < 0.4f * sr; nl++) {
        const float f = (float)(nl + 1) * fl, r = radius_of(3.14159265f * f / 300.0f, sr);
        reso_t *m = &v->lon[nl];
        mode_set(m, f, r, inv_sr);
        v->lon_g[nl] = 1.0f / (3.14159265f * L * mu * f * sr);                 /* A / fs (eq. 20c) */
        const float re = 1.0f - m->c, im = m->s;
        v->lon_dc[nl] = v->lon_g[nl] * im / (re * re + im * im);               /* the filter's DC gain */
        v->lon_w[nl] = ES * 3.14159265f * (float)(nl + 1) / L;                 /* eq. 27 */
    }
    v->nlon = nl;
}

/* the modes of a note struck at velocity vel (eqs. 4-7, 14-16): frequencies f_k = k f0 sqrt(1 + B k^2), losses
 * 1/tau_k = b1 + b2 f_k^2, the hammer's force reaching mode k as sin(k pi x_h) (eq. 14) and the mode reaching
 * the bridge as k pi T0 / L (eq. 16); the state of each mode is kept in bridge-force units */
static void build(piano_t *e, piano_voice_t *v, int note, int keep)
{
    const float *p = e->p, sr = e->sr, inv_sr = 1.0f / sr, n = (float)note;
    const float f0 = v->f0;
    const float L = dsp_minf(1.95f, 0.62f * fm_exp2(-(n - 60.0f) * (0.92f / 12.0f))); /* speaking length (m) */
    const float mu = along_keys(KEYS(MASS), n);
    const float T0 = 4.0f * L * L * f0 * f0 * mu;                                        /* tension from the pitch (eq. 6) */
    const float B = p[PIANO_P_INHARMONICITY] * piano_b(n);
    const float t60 = dsp_clampf(p[PIANO_P_DECAY] * fm_exp2(-(n - 60.0f) * (p[PIANO_P_DECAY_TRACK] / 12.0f)), 0.3f, 40.0f);
    const float b1 = 6.9077553f / t60, b2 = p[PIANO_P_DAMPING] * 6e-7f;
    /* the deviation: this instrument's own laws (stiffness as k^(2 + e), losses as f^(2 + e')), its partials a little
     * off their places, its strike point (all from its seed; none at deviation 0) */
    const float dev = p[PIANO_P_DEVIATION];
    const uint32_t seed = (uint32_t)p[PIANO_P_SEED];
    const float ex_b = dev * 0.8f * dsp_deviate(seed, DEV_STIFF_LAW), ex_l = dev * 0.8f * dsp_deviate(seed, DEV_LOSS_LAW);
    const int nstr = piano_strings(note);
    const float as = p[PIANO_P_AFTERSOUND];
    /* the in-phase motion loses more through the bridge, and not only in proportion to the string's own losses (which
     * are tiny in the bass): the prompt sound of a bass note dies within a few seconds too, but more slowly than in
     * the middle (heavy strings against the same bridge: a C2 losing it at the middle's rate sounded plucked) */
    const float halvings = p[PIANO_P_BASS_SUSTAIN]; /* an octave down */
    const float per_st = halvings > 0.0f ? 1.0f / (12.0f / halvings) : 0.0f;
    const float bridge = p[PIANO_P_BRIDGE] * fm_exp2(dsp_minf(0.0f, (n - 60.0f) * per_st));
    const float extra = nstr > 1 ? as * (bridge + b1) : 0.0f;
    const float fmax = dsp_minf(PIANO_FMAX, 0.45f * sr);
    float xh = p[PIANO_P_STRIKE] * (1.0f + PIANO_JIT_X * p[PIANO_P_VARIATION] * v->jit_x);
    if (dev > 0.0f)
        xh = dsp_clampf(xh * fm_exp2(0.5f * dev * dsp_deviate(seed, DEV_STRIKE)), 0.04f, 0.35f);
    const float xb = dsp_clampf((n - 21.0f) * (1.0f / 87.0f), 0.0f, 1.0f), fb = p[PIANO_P_BOARD_SIZE];
    const float grain = p[PIANO_P_BOARD_GRAIN];
    float qk[PIANO_MODES]; /* each partial's share of the bridge loss */
    float ck[PIANO_MODES]; /* and how loud the board radiates it, against the trend */
    const int nmax = keep > 0 ? keep : dsp_clampi((int)p[PIANO_P_PARTIALS], 1, PIANO_MODES); /* a live rebuild keeps them */
    const float norm = 1.0f / (1.0f + B);
    int k = 0;
    for (; k < nmax; k++) {
        const float kk = (float)(k + 1);
        float ratio = kk * fm_sqrt((1.0f + B * kk * kk) * norm);
        if (dev > 0.0f) {
            ratio = kk * fm_sqrt((1.0f + B * kk * kk * fm_pow(kk, ex_b)) * norm);
            if (k > 0) /* up to 40 cents off, each partial of each key */
                ratio *= fm_exp2(dev * (40.0f / 1200.0f) * dsp_deviate(seed, DEV_PARTIAL + 128u * (uint32_t)note + (uint32_t)k));
        }
        const float f = f0 * ratio;
        if (f >= fmax)
            break;
        const float w = FM_TWO_PI * f;
        /* sin(k pi x_h) averaged in power over the felt's width and the unison strings' spread (x_h +- PIANO_SPREAD):
         * a point strike leaves the partials with a node there silent, the comb of a plucked string; the hammer's
         * breadth fills those notches in (a recorded grand shows none at its 8th partial) */
        const float sp = kk * PIANO_SPREAD; /* in turns: fm_sin / fm_cos take turns */
        const float p2 = 0.5f - 0.5f * fm_cos(kk * xh) * fm_sin(sp) / (FM_TWO_PI * sp);
        const float win = (fm_sin(0.5f * kk * xh) < 0.0f ? -1.0f : 1.0f) * fm_sqrt(p2); /* its sign */
        const float W = kk * 3.14159265f * T0 / L;                       /* eq. 16 */
        const float gdisp = 2.0f / (mu * L * w * sr);                   /* A_k / fs (eq. 5b, 10) */
        v->ratio[k] = ratio;
        /* the bridge's share of the losses follows the board's conductance there (its fine structure) */
        float rad = 0.0f;
        qk[k] = grain > 0.0f ? fm_exp2(grain * bridge_grain(e, f * fb, xb, &rad)) : 1.0f;
        /* (a board's modes overlap more and more with frequency: below ~300 Hz its response between them is smooth,
         * and two recorded grands' partials differ by 3.5 dB there, against 6.5 dB above 600 Hz) */
        const float dense = 0.5f + 0.5f * dsp_clampf(fm_log2(f * fb * (1.0f / 300.0f)) * (1.0f / 1.585f), 0.0f, 1.0f);
        ck[k] = fm_exp2(0.5f * PIANO_RADIATION * dense * grain * rad);
        v->g[k] = gdisp * win * W;
        v->h[k] = win / (W * (float)nstr); /* the bank is the sum of the strings; the hammer meets each one's share */
    }
    v->nmodes = k;
    float qs = 0.0f; /* the mean share of the first partials (those heard) stays 1: the note decays as set */
    const int kq = k < 16 ? k : 16;
    for (int j = 0; j < kq; j++)
        qs += qk[j];
    const float qn = kq > 0 ? (float)kq / qs : 1.0f;
    /* The board's fine structure on the partials' levels: its hundreds of modes add or cancel at each partial's
     * frequency, so a note's partials come out uneven, each key its own way (the levels of a recorded grand's
     * partials spread by 5 to 6 dB around their trend; ours by under 4 without this). The sound of a ringing partial
     * through a linear board is the partial times the board's response there: it is given to the mode itself, its
     * state scaled by c (g c, h / c: the hammer meets the same string), at no cost per sample. The mean power of the
     * first partials stays 1. The longitudinal part, made of the states' products, takes the same unevenness. */
    float cs = 0.0f;
    for (int j = 0; j < kq; j++)
        cs += ck[j] * ck[j];
    const float cn = kq > 0 ? fm_sqrt((float)kq / cs) : 1.0f;
    for (int j = 0; j < k; j++) {
        v->g[j] *= ck[j] * cn;
        v->h[j] /= ck[j] * cn;
    }
    for (int j = 0; j < k; j++) {
        const float f = f0 * v->ratio[j];
        qk[j] *= qn;
        const float law = dev > 0.0f ? fm_pow(f * (1.0f / 1000.0f), ex_l) : 1.0f;
        v->radius[j] = radius_of(b2 * f * f * law + (b1 + extra) * qk[j], sr);
        mode_set(&v->mode[j], f, v->radius[j], inv_sr);
    }
    const int ns = build_secondary(e, v, note, k, b1, b2);
    v->nsec = ns;

    build_longitudinal(e, v, note, k, L, mu, T0);
    for (int j = k; j < PIANO_MODES; j++)
        reso_clear(&v->mode[j]);
    for (int j = ns; j < PIANO_SEC; j++)
        reso_clear(&v->sec[j]);
    v->damped = 0;
}

/* the pitch moved (bend, per-note modulation): the same modes at new frequencies, their state kept */
static void retune(piano_t *e, piano_voice_t *v)
{
    const float inv_sr = 1.0f / e->sr, fm = 0.45f * e->sr;
    for (int k = 0; k < v->nmodes; k++)
        mode_set(&v->mode[k], dsp_minf(v->f0 * v->ratio[k], fm), v->radius[k], inv_sr);
    for (int j = 0; j < v->nsec; j++)
        mode_set(&v->sec[j], dsp_minf(v->f0 * v->ratio2[j], fm), v->radius2[j], inv_sr);
}

/* the dampers fall on the strings: every mode dies within the damper's time at most */
static void damp(piano_t *e, piano_voice_t *v)
{
    const float rd = radius_of(6.9077553f / e->p[PIANO_P_DAMPER], e->sr);
    const float inv_sr = 1.0f / e->sr, fm = 0.45f * e->sr;
    for (int k = 0; k < v->nmodes; k++)
        if (rd < v->radius[k]) {
            v->radius[k] = rd;
            mode_set(&v->mode[k], dsp_minf(v->f0 * v->ratio[k], fm), rd, inv_sr);
        }
    for (int j = 0; j < v->nsec; j++)
        if (rd < v->radius2[j]) {
            v->radius2[j] = rd;
            mode_set(&v->sec[j], dsp_minf(v->f0 * v->ratio2[j], fm), rd, inv_sr);
        }
    v->damped = 1;
}

/* the note's place between the speakers, along the keyboard */
static void place(const piano_t *e, piano_voice_t *v, int note)
{
    const float pos = e->p[PIANO_P_WIDTH] * dsp_clampf(((float)note - 64.0f) * (1.0f / 40.0f), -1.0f, 1.0f);
    voice_pan(pos, &v->pan_l, &v->pan_r);
}

static float note_f0(const piano_t *e, const piano_voice_t *v, int note, float vm_pitch)
{
    return fm_mtof((float)note + v->stretch + e->bend * e->p[PIANO_P_BEND_RANGE] + vm_pitch);
}

/* ---------------- the soundboard ---------------- */

/* the board's resonances: PIANO_BOARD per channel on a log scale from 45 Hz to 11 kHz (times the size's inverse), each
 * moved a little within its step, the second channel's half a step from the first's (two microphones: the same colour,
 * another detail); their bandwidth f / Q, Q 13.5 in the middle and up to x2.5 below 300 Hz (the first modes ring
 * longer). Their signs alternate: between two neighbours of opposite signs the tails add, so the bank follows its
 * target curve within about 2 dB instead of the +-10 dB lumps random signs gave (a whole group of partials louder or
 * fainter from one key to the next, which no recorded grand shows). The target is the transfer from the bare bridge
 * force to two recorded grands' partials (tools/piano_board.py): little below ~80 Hz, the lows 10 dB over the mids,
 * falling above 6 kHz. A resonance peaks at g / (1 - r), so g is set from the peak wanted; normalized so that white
 * noise keeps its power. The draws are fixed (the same board every time); a new size rebuilds the frequencies and
 * keeps the states. The fine structure a real board's hundreds of modes add is given per partial when a note is
 * built (radiation_grain). */
static void board_build(piano_t *e)
{
    const float dev = e->p[PIANO_P_DEVIATION];
    const uint32_t seed = (uint32_t)e->p[PIANO_P_SEED];
    const float size = e->p[PIANO_P_BOARD_SIZE] * (dev > 0.0f ? fm_exp2(0.6f * dev * dsp_deviate(seed, DEV_BOARD_SIZE)) : 1.0f);
    const float sr = e->sr, inv_sr = 1.0f / sr;
    const float tone = (e->p[PIANO_P_BOARD_TONE] + (dev > 0.0f ? 3.0f * dev * dsp_deviate(seed, DEV_BOARD_TONE) : 0.0f)) *
                       (1.0f / 6.0206f); /* dB to x2 */
    const float damping = e->p[PIANO_P_BOARD_DAMPING];
    const float lo = 45.0f / size, hi = dsp_minf(11000.0f / size, 0.42f * sr);
    const float step = fm_log2(hi / lo) / (float)(PIANO_BOARD - 1);
    for (int ch = 0; ch < 2; ch++) {
        uint32_t rng = dsp_seed(0xB0A2Du + 7919u * (uint32_t)ch + dsp_seed_offset(e->p[PIANO_P_SEED]));
        float power = 0.0f;
        for (int k = 0; k < PIANO_BOARD; k++) {
            const float f = lo * fm_exp2(step * ((float)k + 0.5f * (float)ch + 0.2f * dsp_rand_bipolar(&rng)));
            const float q = PIANO_BOARD_Q * dsp_clampf(fm_pow(300.0f / f, 0.4f), 0.7f, 2.5f) / damping;
            const float r = radius_of(3.14159265f * f / q, sr);
            mode_set(&e->board[ch][k], dsp_minf(f, 0.45f * sr), r, inv_sr);
            const float x = f / PIANO_BOARD_HP, y = f / 6000.0f, z = f / PIANO_BOARD_SHELF;
            const float shelf_db = PIANO_BOARD_MID + (PIANO_BOARD_LOW - PIANO_BOARD_MID) / (1.0f + z * z);
            float tilt = x * x * fm_rsqrt(1.0f + x * x * x * x) * fm_rsqrt(1.0f + y * y) * fm_db2lin(shelf_db);
            if (tone != 0.0f)
                tilt *= fm_pow(f * (1.0f / 1000.0f), tone);
            const float sign = (k & 1) ? -1.0f : 1.0f;
            const float g = sign * (0.8f + 0.4f * dsp_rand_unipolar(&rng)) * tilt * (1.0f - r); /* its peak */
            e->board_g[ch][k] = g;
            power += g * g / (2.0f * (1.0f - r * r)); /* the resonance's power gain on white noise */
        }
        /* (white noise spreads over the whole band, the strings do not: at another rate the same noise gain is another
         * gain on the strings, so the noise gain is taken at the reference rate) */
        /* (the board's lows are where the strings' energy is: with the noise gain at 1 a note would come out about
         * 4 dB over its bridge force; PIANO_BOARD_TRIM keeps a C4 at the strings' level) */
        const float norm = PIANO_BOARD_TRIM * fm_rsqrt(power * (sr / DSP_REF_SR));
        for (int k = 0; k < PIANO_BOARD; k++)
            e->board_g[ch][k] *= norm;
    }
    e->board_size = e->p[PIANO_P_BOARD_SIZE];
    e->board_damping = damping;
    e->board_tone = e->p[PIANO_P_BOARD_TONE];
    e->board_built = e->blocks;
}

static void sym_build(piano_t *e);
static void sym_clear(piano_t *e);

/* the instrument its seed and deviation make: its soundboard and its bridge */
static void instrument_build(piano_t *e)
{
    board_build(e);
    bridge_build(e);
    e->inst_seed = e->p[PIANO_P_SEED];
    e->inst_dev = e->p[PIANO_P_DEVIATION];
}

/* the voices' sum through the board, the dry part kept as 1 - amount; skipped once silent with no note */
static DSP_FAST_CODE void board_render(piano_t *e, float *L, float *R)
{
    const int n = SYNTH_BLOCK;
    const float a0 = e->board_prev, a1 = e->p[PIANO_P_MODEL] > 0.5f ? 0.0f : e->p[PIANO_P_SOUNDBOARD];
    e->board_prev = a1;
    if (a0 <= 0.0f && a1 <= 0.0f)
        return;
    const int changed = e->board_size != e->p[PIANO_P_BOARD_SIZE] || e->board_damping != e->p[PIANO_P_BOARD_DAMPING] ||
                        e->board_tone != e->p[PIANO_P_BOARD_TONE];
    if (changed && e->blocks - e->board_built >= 8u)
        board_build(e); /* a new size, damping or tone: at most every 8 blocks while it moves */
    const int playing = vpoly_active_count(&e->poly) > 0;
    if (!playing && !e->board_on)
        return;
    float out[2][SYNTH_BLOCK] = {{0.0f}};
    float *in[2] = {L, R};
    float energy = 0.0f;
    for (int ch = 0; ch < 2; ch++) {
        reso_t *b = e->board[ch];
        const float *g = e->board_g[ch];
        int k = 0;
        for (; k + 1 < PIANO_BOARD; k += 2)
            reso_pair(&b[k], &b[k + 1], in[ch], g[k], g[k + 1], NULL, 0.0f, 0.0f, out[ch], n);
        if (k < PIANO_BOARD)
            reso_drive(&b[k], in[ch], g[k], out[ch], n);
        for (k = 0; k < PIANO_BOARD; k++)
            energy += reso_energy(&b[k]);
    }
    e->board_on = playing || energy > PIANO_SILENT;
    /* the two boards partly shared (each channel hears some of the other's), as two microphones over one board: a
     * width, not two unrelated instruments */
    const float m = 0.35f, k = 0.94346635f; /* 1 / sqrt(1 + m^2) */
    const float d = (a1 - a0) / (float)n;
    for (int i = 0; i < n; i++) {
        const float a = a0 + d * (float)(i + 1);
        const float bl = k * (out[0][i] + m * out[1][i]), br = k * (out[1][i] + m * out[0][i]);
        L[i] += a * (bl - L[i]);
        R[i] += a * (br - R[i]);
    }
}


/* ---------------- the tine model ---------------- */

/* a cantilever clamped at x = 0 (Euler-Bernoulli): beta_n L and sigma_n of its first modes; its shape
 * phi(x) = cosh bx - cos bx - sigma (sinh bx - sin bx) has a mean square of 1 and is +-2 at the free end */
static const float CANT_BETA[4] = {1.87510407f, 4.69409113f, 7.85475744f, 10.99554073f};
static const float CANT_SIGMA[4] = {0.734095514f, 1.018467319f, 0.999224497f, 1.000033553f};
#define TINE_FIELD 0.012f   /* width of the pickup's field across the tine's path (m) */
#define TINE_GAIN 0.5f       /* the pickup's voltage to output: about -18 dBFS for a forte C4 */
#define TINE_NEOPRENE_K 1.5e11f /* the hammer tip (Hunt-Crossley, Sonderbo 2024 Table 3.2): K (N/m^p) at C4 */
#define TINE_NEOPRENE_P 2.8f    /* its exponent */
#define TINE_NEOPRENE_MU 0.6f   /* its losses lambda / K (s/m): the tip squeezes back less than it was pressed */
#define TINE_HAMMER_M 0.011f    /* the hammer's mass (kg) at C4, lighter above */

/* the reed piano as recorded (calibrated on an EP200's notes, tools/reed_measure.py): its decay, its law along the
 * keys, the swing's tilt (the bass barks far more), the pickup's high-pass (the plate's bias resistor against the
 * pickup's capacitance: the bass's fundamental weak under its harmonics) */
#ifndef REED_T60
#define REED_T60 1.15f
#define REED_TRACK 1.0f
#define REED_TILT 0.15f
#define REED_TILT_HI 1.0f
#define REED_HP 500.0f
#endif

/* the two struck cantilevers: a tine (round, its tuning spring near the tip) with its tone bar before a magnetic
 * pickup, the flux exp(-u^2) of the magnet across its path; or a reed (flat spring steel, tuned by the solder on its
 * tip), no tone bar, in the slot of a plate held at 170 V: the current is V dC/dt, the capacitance falling as the
 * reed leaves the plate's plane, inversely as the distance (Pfeifle, DAFx 2017, eqs. 10-11), 1 / (1 + u^2) here.
 * Their decay along the keys: a tine piano's tines die about as fast everywhere (half a piano's slope, measured on a
 * recorded one), a reed piano's short treble reeds die soon, its bass rings on (a piano's slope). */
typedef struct {
    float ratio[3];                 /* the higher modes over the fundamental (the tip's mass raises them) */
    float bar;                      /* 1: the tone bar's partner mode */
    float field;                    /* the pickup's field, across the motion (m) */
    float hammer_m, tip_k, tip_p, tip_mu, speed; /* the hammer at C4: mass (kg), tip K, exponent, losses; top speed */
    float strike_lo, strike_hi;     /* where it strikes, a fraction of the length, lowest .. highest key (strike 0.12) */
    float t60, track;               /* the decay against the decay setting, and its law against decay_track */
    float gain;
    float tilt, tilt_hi;            /* the swing across the field along the keys (octaves of bark per octave, down):
                                     * below C4, and above (the short treble reeds swing far less) */
    float hp_hz;                    /* the pickup's own high-pass (0: none) */
    int capacitive;                 /* the pickup: 0 magnetic flux exp(-u^2), 1 capacitance 1 / (1 + u^2) */
} cantilever_t;
static const cantilever_t CANT_TINE = {{7.11f, 20.25f, 39.8f}, 1.0f, TINE_FIELD, TINE_HAMMER_M, TINE_NEOPRENE_K,
                                       TINE_NEOPRENE_P, TINE_NEOPRENE_MU, 4.0f, 0.4f, 0.2f, 1.0f, 0.5f, TINE_GAIN, 0.0f,
                                       0.0f, 0.0f, 0};
/* the reed: a felt hammer, softer and lossier than the tine's neoprene, striking nearer the reed's middle; a smaller
 * swing across a narrower field (the slot); the solder raises the higher modes a little less than a tuning spring */
static const cantilever_t CANT_REED = {{6.6f, 19.0f, 37.5f}, 0.0f, 0.0029f, 0.008f, 4e9f, 2.5f, 1.2f, 3.0f,
                                       0.35f, 0.25f, REED_T60, REED_TRACK, 0.35f, REED_TILT, REED_TILT_HI, REED_HP, 1};
static const cantilever_t *cant_of(int model) { return model == PIANO_MODEL_REED ? &CANT_REED : &CANT_TINE; }
static int struck_cantilever(int model) { return model == PIANO_MODEL_TINE || model == PIANO_MODEL_REED; }
/* the pickup's response to the place u (in widths of its field): the flux, or the capacitance */
static inline float pickup_curve(int capacitive, float u)
{
    return capacitive ? fm_exp2(-fm_log2(1.0f + u * u)) : fm_exp2(-FM_LOG2E * u * u);
}

static float cantilever(int k, float x)
{
    const float bx = CANT_BETA[k] * x, e = fm_exp(bx), ei = fm_exp(-bx);
    const float t = bx * 0.15915494f; /* turns */
    return 0.5f * (e + ei) - fm_cos(t) - CANT_SIGMA[k] * (0.5f * (e - ei) - fm_sin(t));
}

/* the modes of a tine: the first cantilever mode as two close normal modes (the tine with its tone bar: the
 * partner, beat cents apart, rings longer and as loud as the tone bar is coupled), then three higher modes (short,
 * the bell); M the tine's mass, heavier and longer in the bass. The tuning spring, a mass near the free end, raises
 * the higher modes above a uniform beam's (6.27, 17.5): measured 7.11 and 20.25 (Gabrielli et al. 2020, via
 * Sonderbo 2024 p. 22), the third extrapolated alike. A real tine's motion is nearly a sine soon after the blow
 * (Pfeifle 2017; Munster et al. 2014): the higher modes die within tens of ms and the pickup makes the harmonics.
 * The hammer strikes the long bass tines near their middle, the short treble ones nearer the base (0.4 L .. 0.2 L,
 * Sonderbo p. 14); strike scales that (0.12 = as built). */
/* a key of the tine piano as it was voiced: its pickup's place (voicing, in widths of the field), its distance (bark),
 * its tone bar's tuning (beat) and its decay; key_scatter spreads them around the settings, fixed per key (measured
 * on a recorded instrument: its timbre, h2 against h1, varies by about 6.5 dB from key to key) */
#define TINE_SCATTER_U 0.22f  /* voicing, in widths of the field */
#define TINE_SCATTER_B 0.35f  /* bark, in octaves */
#define TINE_SCATTER_D 0.4f   /* decay, in octaves */
#define TINE_SCATTER_T 0.5f   /* beat, as a fraction */
typedef struct { float u0, bark, decay, beat; } tine_key_t;
static tine_key_t tine_key(const piano_t *e, int note)
{
    const float *p = e->p, s = p[PIANO_P_KEY_SCATTER];
    uint32_t r = dsp_seed(0x71E5u + 131u * (uint32_t)note + dsp_seed_offset(p[PIANO_P_SEED]));
    tine_key_t k;
    k.u0 = p[PIANO_P_VOICING] + s * TINE_SCATTER_U * dsp_rand_bipolar(&r);
    k.bark = p[PIANO_P_BARK] * fm_exp2(s * TINE_SCATTER_B * dsp_rand_bipolar(&r));
    k.decay = fm_exp2(s * TINE_SCATTER_D * dsp_rand_bipolar(&r));
    k.beat = p[PIANO_P_BEAT] * (1.0f + s * TINE_SCATTER_T * dsp_rand_bipolar(&r));
    if (p[PIANO_P_DEVIATION] > 0.0f)
        k.beat += 3.0f * p[PIANO_P_DEVIATION] * dsp_deviate((uint32_t)p[PIANO_P_SEED], DEV_TINE_BEAT);
    return k;
}

static void tine_build(piano_t *e, piano_voice_t *v, int note)
{
    const float *p = e->p, sr = e->sr, inv_sr = 1.0f / sr, n = (float)note, f0 = v->f0;
    const float M = 0.003f * fm_exp2(-(n - 60.0f) * (1.0f / 12.0f)); /* about one swing along the keys */
    const tine_key_t key = tine_key(e, note);
    v->tine_u0 = key.u0;
    const cantilever_t *ct = cant_of(v->model);
    v->tine_bark = key.bark * fm_exp2(-(n - 60.0f) * ((n < 60.0f ? ct->tilt : ct->tilt_hi) / 12.0f));
    const float t60 = dsp_clampf(key.decay * ct->t60 * p[PIANO_P_DECAY] *
                                     fm_exp2(-(n - 60.0f) * (ct->track * p[PIANO_P_DECAY_TRACK] / 12.0f)), 0.2f, 40.0f);
    const float tb = ct->bar * p[PIANO_P_TONEBAR], bell = p[PIANO_P_BELL];
    const float bell_t60 = p[PIANO_P_BELL_DECAY] * fm_exp2(-(n - 60.0f) * (1.0f / 24.0f));
    const float xh = dsp_clampf((ct->strike_lo + (ct->strike_hi - ct->strike_lo) * (n - 28.0f) * (1.0f / 68.0f)) *
                                    p[PIANO_P_STRIKE] * (1.0f / 0.12f) *
                                    (1.0f + PIANO_JIT_X * p[PIANO_P_VARIATION] * v->jit_x),
                                0.05f, 0.7f);
    const float ratio[PIANO_TINE_MODES] = {1.0f, 1.0f, ct->ratio[0], ct->ratio[1], ct->ratio[2]};
    const float fmax = 0.42f * sr;
    int k = 0;
    for (; k < PIANO_TINE_MODES; k++) {
        const int shape = k < 2 ? 0 : k - 1;
        float r = k == 1 ? fm_exp2(key.beat * (1.0f / 1200.0f)) : ratio[k];
        if (k >= 2 && p[PIANO_P_DEVIATION] > 0.0f) /* the bell: up to half an octave off, more or less inharmonic */
            r *= fm_exp2(0.5f * p[PIANO_P_DEVIATION] * dsp_deviate((uint32_t)p[PIANO_P_SEED], DEV_TINE_BELL + (uint32_t)k - 2u));
        const float f = f0 * r;
        if (f >= fmax)
            break;
        const float level = k == 0 ? 1.0f : k == 1 ? tb : bell;
        const float t = k == 0 ? t60 : k == 1 ? 2.0f * t60 : dsp_maxf(0.005f, bell_t60 * fm_sqrt(7.11f / r));
        const float phi = cantilever(shape, xh), w = FM_TWO_PI * f;
        v->ratio[k] = r;
        v->radius[k] = radius_of(6.9077553f / t, sr);
        mode_set(&v->mode[k], f, v->radius[k], inv_sr);
        v->g[k] = (k == 1 ? tb : 1.0f) * phi / (M * w * sr);
        v->h[k] = phi;
        v->tip[k] = (shape & 1 ? -2.0f : 2.0f) * (k == 1 ? 1.0f : level);
    }
    v->nmodes = v->nact = k;
    v->nsec = v->nsec_act = 0;
    v->nexc = v->nlon = 0;
    for (int j = k; j < PIANO_TINE_MODES; j++)
        reso_clear(&v->mode[j]);
    v->damped = 0;
}

/* ---------------- the measured tine piano ---------------- */

#define MEASURED_GAIN 0.12f /* the modes' normalized sum to the output: about -18 dBFS for a forte note */

/* the voice's modes from the measured table (tines_measured.h): frequency and decay; struck: their amplitude and
 * phase too (a rebuild for new settings keeps what is ringing). The defaults of bell (0.6) and decay (7.5 s) play
 * the recording as it is. */
static void measured_build(piano_t *e, piano_voice_t *v, int note, int strike)
{
    tines_measured_mode_t m[TINES_MEASURED_MAX];
    const float *p = e->p;
    const int n = tines_measured_modes((float)note, v->vel, p[PIANO_P_BARK], p[PIANO_P_BELL] * (1.0f / 0.6f),
                                       p[PIANO_P_DECAY] * (1.0f / 7.5f), m);
    const float vv = dsp_clampf(v->vel, 0.0f, 1.0f);
    const float level = MEASURED_GAIN * (vv > 0.0f ? fm_pow(vv, p[PIANO_P_VELOCITY_CURVE]) : 0.0f);
    const float inv_sr = 1.0f / e->sr, fmax = 0.45f * e->sr;
    int k = 0;
    for (int j = 0; j < n && k < PIANO_MODES; j++) {
        const float f = v->f0 * m[j].ratio;
        if (f >= fmax)
            continue;
        v->ratio[k] = m[j].ratio;
        v->radius[k] = radius_of(m[j].decay, e->sr);
        mode_set(&v->mode[k], f, v->radius[k], inv_sr);
        if (strike) { /* a sine of this phase: the resonator gives Im(z) */
            const float a = level * m[j].amp, turns = (m[j].phase + 1.5707963f) * (1.0f / FM_TWO_PI);
            v->mode[k].zr = a * fm_cos(turns);
            v->mode[k].zi = a * fm_sin(turns);
        }
        k++;
    }
    for (int j = k; j < v->nmodes; j++)
        reso_clear(&v->mode[j]);
    v->nmodes = v->nact = k;
    v->nsec = v->nsec_act = 0;
    v->nexc = v->nlon = 0;
    v->damped = 0;
}

static DSP_FAST_CODE void measured_render(piano_t *e, int vi, float vol0, float vol1, float *L, float *R)
{
    const int n = SYNTH_BLOCK;
    piano_voice_t *v = &e->v[vi];
    const int note = vpoly_note(&e->poly, vi);
    const float *vm = vpoly_vmod(&e->poly, vi);
    const float f0 = note_f0(e, v, note, vm[VM_PITCH]);
    if (f0 != v->f0) {
        v->vm_pitch = vm[VM_PITCH];
        v->f0 = f0;
        retune(e, v);
    }
    if (v->version != e->version && e->blocks - v->built_at >= 8u) {
        const int damped = v->damped;
        measured_build(e, v, note, 0);
        place(e, v, note);
        if (damped)
            damp(e, v);
        v->version = e->version;
        v->built_at = e->blocks;
    }
    if (v->released && !v->damped)
        damp(e, v);
    float y[SYNTH_BLOCK] = {0.0f}, energy = 0.0f;
    for (int k = 0; k < v->nmodes; k++) {
        reso_ring(&v->mode[k], y, n);
        energy += reso_energy(&v->mode[k]);
    }
    v->energy = energy;
    dsp_ramp_mul(y, vol0, vol1, n);
    voice_out(&e->poly, vi, y, n, v->pan_l, v->pan_r, L, R);
    vpoly_end_block(&e->poly, vi, energy > PIANO_SILENT);
}

/* ---------------- vpoly callbacks ---------------- */

static void voice_start(void *eng, int vi, int note, float vel, int hard)
{
    piano_t *e = eng;
    piano_voice_t *v = &e->v[vi];
    const float n = (float)note;
    const int model = (int)e->p[PIANO_P_MODEL];
    if (hard || model != v->model) { /* a new note, or the other instrument: its modes mean something else */
        for (int k = 0; k < PIANO_MODES; k++)
            reso_rest(&v->mode[k]);
        for (int j = 0; j < PIANO_SEC; j++)
            reso_rest(&v->sec[j]);
        for (int j = 0; j < PIANO_LONG; j++)
            reso_rest(&v->lon[j]);
        v->hp_x = v->hp_y = 0.0f;
        v->vm_pitch = 0.0f;
        const float u0 = struck_cantilever(model) ? tine_key(e, note).u0 : e->p[PIANO_P_VOICING];
        v->phi_prev = pickup_curve(model == PIANO_MODEL_REED, u0); /* the pickup with the tine or reed at rest */
    }
    v->model = model;
    place(e, v, note);
    v->stretch = model == PIANO_MODEL_ACOUSTIC ? piano_stretch(e, note) : 0.0f;
    v->f0 = note_f0(e, v, note, v->vm_pitch);
    v->released = 0;
    v->vel = vel;
    v->jit_x = dsp_rand_bipolar(&e->rng); /* a pianist never strikes twice alike: the same key, a slightly other blow */
    v->jit_k = dsp_rand_bipolar(&e->rng);
    if (model == PIANO_MODEL_MEASURED) { /* the modes ring from the blow: no hammer to solve */
        measured_build(e, v, note, 1);
        v->version = e->version;
        v->built_at = e->blocks;
        v->hammer = 0;
        v->quiet = 0;
        return;
    }
    if (struck_cantilever(model))
        tine_build(e, v, note);
    else
        build(e, v, note, 0);
    v->version = e->version;
    v->built_at = e->blocks;
    v->nact = v->nmodes;
    v->nsec_act = v->nsec;
    /* the hammer: its mass and felt; it arrives at 0.1 .. 5 m/s (pp .. ff) on the string where it is now (a restrike
     * meets a moving string) */
    const float hard_k = fm_exp2((e->p[PIANO_P_HARDNESS] - 0.5f) * 4.0f); /* felt K x 0.25 .. 4 */
    const float vv = dsp_clampf(vel, 0.0f, 1.0f);
    const float blow = vv > 0.0f ? fm_pow(vv, e->p[PIANO_P_VELOCITY_CURVE]) : 0.0f;
    float mh, speed;
    if (struck_cantilever(model)) {
        /* a hammer with a neoprene (tine) or felt (reed) tip, stiffer for the higher (shorter) ones: 0.05 m/s up */
        const cantilever_t *ct = cant_of(model);
        mh = ct->hammer_m * fm_exp2(-(n - 60.0f) * (1.0f / 48.0f)) * e->p[PIANO_P_HAMMER_MASS];
        v->felt_k = ct->tip_k * fm_exp2((n - 60.0f) * (1.0f / 24.0f)) * hard_k *
                    (1.0f + PIANO_JIT_K * e->p[PIANO_P_VARIATION] * v->jit_k);
        v->felt_p = ct->tip_p;
        speed = dsp_maxf(0.05f, ct->speed * blow);
    } else {
        mh = along_keys(KEYS(HAMMER_M), n) * e->p[PIANO_P_HAMMER_MASS];
        v->felt_k = along_keys(KEYS(FELT_K), n) * hard_k * (1.0f + PIANO_JIT_K * e->p[PIANO_P_VARIATION] * v->jit_k);
        v->felt_p = along_keys(KEYS(FELT_P), n);
        if (e->p[PIANO_P_DEVIATION] > 0.0f)
            v->felt_p = dsp_maxf(1.5f, v->felt_p + 0.6f * e->p[PIANO_P_DEVIATION] *
                                                 dsp_deviate((uint32_t)e->p[PIANO_P_SEED], DEV_FELT_P));
        speed = dsp_maxf(0.1f, 5.0f * blow);
    }
    v->kh = 1.0f / (mh * e->sr * e->sr);
    /* The contact is integrated explicitly: a force F moves the hammer back by F kh and the string forward by F times
     * sum g_k h_k in one sample. A felt so stiff for this note and this rate that it would give back more than the
     * squeeze itself (F (kh + sum) > d: a hard hammer on a note far above the keyboard, a low rate) would make the
     * squeeze grow without end; the force is held under that line, which no note of the keyboard comes near. */
    float give = v->kh;
    for (int k = 0; k < v->nmodes; k++)
        give += v->g[k] * v->h[k];
    v->f_cap = 1.0f / give;
    float ys = 0.0f;
    for (int k = 0; k < v->nmodes; k++)
        ys += v->h[k] * v->mode[k].zi;
    v->yh1 = ys;
    v->yh2 = ys - speed / e->sr;
    if (struck_cantilever(model))
        v->hp_x = 0.0f; /* the hammer's last squeeze (Hunt-Crossley): it arrives touching */
    v->fh = 0.0f;
    v->hammer = 1;
    v->lon_on = 1;
    v->e_ref = 0.0f;
    v->e_floor = PIANO_SILENT;
    v->contact_left = (int)(PIANO_CONTACT_MAX * e->sr);
    v->quiet = 0;
}

static void voice_release(void *eng, int vi) { ((piano_t *)eng)->v[vi].released = 1; }

static float voice_level(const void *eng, int vi) { return ((const piano_t *)eng)->v[vi].energy; }

static void voice_silence(void *eng, int vi)
{
    piano_voice_t *v = &((piano_t *)eng)->v[vi];
    for (int k = 0; k < PIANO_MODES; k++)
        reso_rest(&v->mode[k]);
    for (int j = 0; j < PIANO_SEC; j++)
        reso_rest(&v->sec[j]);
    for (int j = 0; j < PIANO_LONG; j++)
        reso_rest(&v->lon[j]);
    v->hp_x = v->hp_y = 0.0f;
    v->phi_prev = pickup_curve(v->model == PIANO_MODEL_REED, v->tine_u0);
    v->hammer = 0;
    v->energy = 0.0f;
}

static const vpoly_ops_t piano_poly_ops = {voice_start, voice_release, voice_level, voice_silence, NULL};

/* ---------------- rendering ---------------- */

static float longitudinal(piano_voice_t *v, int m, float hp_r);

/* the hammer against the string (eqs. 12-13), sample by sample: the modes turn, the string's displacement under the
 * hammer is read from them (eq. 15), the felt's force F = K d^p pushes every mode (eq. 14) and the hammer back */
static DSP_FAST_CODE void strike(piano_voice_t *v, float *y, float *force, float *lon, float hp_r, int gap, int n)
{
    const int nm = v->nmodes, ne = v->nexc < nm ? v->nexc : nm;
    for (int i = 0; i < n; i++) {
        float ys = 0.0f, out = 0.0f;
        for (int k = 0; k < nm; k++) {
            const float z = reso_step(&v->mode[k]);
            ys += v->h[k] * z;
            out += z;
        }
        if (lon)
            lon[i] = longitudinal(v, ne, hp_r);
        const float yh = 2.0f * v->yh1 - v->yh2 - v->fh * v->kh;
        const float d = yh - ys;
        const float F = d > 0.0f ? dsp_minf(v->felt_k * fm_pow(d, v->felt_p), v->f_cap * d) : 0.0f;
        for (int k = 0; k < nm; k++)
            v->mode[k].zr += v->g[k] * F;
        v->yh2 = v->yh1, v->yh1 = yh, v->fh = F;
        force[i] = F;
        y[i] += out;
        v->quiet = F > 0.0f ? 0 : v->quiet + 1;
        if (--v->contact_left <= 0 || v->quiet > gap) /* it has left the string */
            v->hammer = 0;
    }
}

/* the longitudinal force on the bridge from the sums of one sample (eqs. 22b, 26-28): t = sum z_j^2 (the tension),
 * a = sum z_j z_(j+3) and b = sum z_j z_(j+4) (the dynamic forces) over the modes that drive it; a DC blocker takes
 * away the slow stretching, which does not radiate */
static DSP_FAST_CODE float lon_force(piano_voice_t *v, float t, float a, float b, float hp_r)
{
    const float fo = v->c_dyn * a, fe = v->c_dyn * b;
    float out = v->c_ten * t;
    for (int k = 0; k < v->nlon; k++) {
        /* mode k + 1: the odd modes driven by the products three modes apart, the even ones four apart (their spectra
         * are alike: Sec. V-B2), each with its own factor k of eq. 22b */
        const float F = (float)(k + 1) * (k & 1 ? fe : fo);
        out += v->lon_w[k] * (reso_step_in(&v->lon[k], v->lon_g[k] * F) - v->lon_dc[k] * F);
    }
    const float y = out - v->hp_x + hp_r * v->hp_y;
    v->hp_x = out, v->hp_y = y;
    return y;
}

/* the same from the first m modes as they are now (during the hammer's contact, sample by sample) */
static DSP_FAST_CODE float longitudinal(piano_voice_t *v, int m, float hp_r)
{
    const reso_t *md = v->mode;
    float t = 0.0f, a = 0.0f, b = 0.0f;
    for (int j = 0; j < m; j++)
        t += md[j].zi * md[j].zi;
    for (int j = 0; j + 3 < m; j++)
        a += md[j].zi * md[j + 3].zi;
    for (int j = 0; j + 4 < m; j++)
        b += md[j].zi * md[j + 4].zi;
    return lon_force(v, t, a, b, hp_r);
}

/* the first m modes ringing for a block, each mode's samples kept, then their squares and products summed mode by
 * mode (loops over the block, which vectorize), then the longitudinal force of each sample into lon */
static DSP_FAST_CODE void ring_exc(piano_voice_t *v, int m, float hp_r, float *y, float *lon, int n)
{
    float zb[PIANO_EXC][SYNTH_BLOCK];
    float t[SYNTH_BLOCK] = {0.0f}, a[SYNTH_BLOCK] = {0.0f}, b[SYNTH_BLOCK] = {0.0f};
    for (int k = 0; k < m; k++) {
        reso_t *r = &v->mode[k];
        const float c = r->c, s = r->s;
        float zr = r->zr, zi = r->zi;
        float *z = zb[k];
        for (int i = 0; i < n; i++) {
            const float nr = c * zr - s * zi;
            zi = s * zr + c * zi;
            zr = nr;
            z[i] = zi;
            y[i] += zi;
        }
        r->zr = zr, r->zi = zi;
    }
    for (int k = 0; k < m; k++)
        for (int i = 0; i < n; i++)
            t[i] += zb[k][i] * zb[k][i];
    for (int k = 0; k + 3 < m; k++)
        for (int i = 0; i < n; i++)
            a[i] += zb[k][i] * zb[k + 3][i];
    for (int k = 0; k + 4 < m; k++)
        for (int i = 0; i < n; i++)
            b[i] += zb[k][i] * zb[k + 4][i];
    for (int i = 0; i < n; i++)
        lon[i] = lon_force(v, t[i], a[i], b[i], hp_r);
}

/* the modes ringing by themselves, two at a time */
static DSP_FAST_CODE void ring(reso_t *m, int nm, float *y, int n)
{
    int k = 0;
    for (; k + 1 < nm; k += 2)
        reso_pair(&m[k], &m[k + 1], NULL, 0.0f, 0.0f, NULL, 0.0f, 0.0f, y, n);
    if (k < nm)
        reso_ring(&m[k], y, n);
}

/* the highest modes that have died away (under floor) are left out from now on; returns the energy of those still
 * sounding */
static float trim(const reso_t *m, int16_t *nact, float floor)
{
    int k = *nact;
    while (k > 0 && reso_energy(&m[k - 1]) < floor)
        k--;
    *nact = (int16_t)k;
    float s = 0.0f;
    for (int j = 0; j < k; j++)
        s += reso_energy(&m[j]);
    return s;
}

static DSP_FAST_CODE void voice_render(piano_t *e, int vi, float vol0, float vol1, float *L, float *R)
{
    const int n = SYNTH_BLOCK;
    piano_voice_t *v = &e->v[vi];
    const int note = vpoly_note(&e->poly, vi);
    float y[SYNTH_BLOCK] = {0.0f};

    const float *vm = vpoly_vmod(&e->poly, vi);
    const float f0 = note_f0(e, v, note, vm[VM_PITCH]);
    if (f0 != v->f0) {
        v->vm_pitch = vm[VM_PITCH];
        v->f0 = f0;
        retune(e, v);
    }
    /* a setting moved (a macro, a modulation, a knob): the sounding strings take it, their state kept, at most every 8
     * blocks while it moves (5 ms at 48 kHz: smooth enough for decays and tunings, a fraction of the cost) */
    if (v->version != e->version && e->blocks - v->built_at >= 8u) {
        const int na = v->nact, ns = v->nsec_act;
        build(e, v, note, v->nmodes);
        v->nact = na < v->nmodes ? na : v->nmodes;
        v->nsec_act = ns < v->nsec ? ns : v->nsec;
        place(e, v, note);
        v->version = e->version;
        v->built_at = e->blocks;
    }
    if (v->released && !v->damped && note < PIANO_NO_DAMPER)
        damp(e, v);

    const float ph = PIANO_PHANTOM_TRIM * e->p[PIANO_P_PHANTOM];
    float lon[SYNTH_BLOCK];
    /* the longitudinal part goes as the square of the motion: 30 dB under the note's level after the blow it is 60 dB
     * down, and it is no longer computed (the longitudinal modes left die out within a block or two) */
    const int phantom = ph > 0.0f && v->nexc > 0 && v->nlon > 0 && v->lon_on;
    if (v->hammer) {
        float force[SYNTH_BLOCK];
        strike(v, y, force, phantom ? lon : NULL, e->hp_r, e->quiet_max, n);
        for (int j = 0; j < v->nsec; j++)
            reso_drive(&v->sec[j], force, v->g2[j], y, n);
    } else if (phantom) {
        const int m = v->nexc < v->nact ? v->nexc : v->nact;
        ring_exc(v, m, e->hp_r, y, lon, n);
        ring(v->mode + m, v->nact - m, y, n);
        ring(v->sec, v->nsec_act, y, n);
    } else {
        ring(v->mode, v->nact, y, n);
        ring(v->sec, v->nsec_act, y, n);
    }
    if (phantom)
        for (int i = 0; i < n; i++)
            y[i] += ph * lon[i];
    float energy = 0.0f;
    if (!v->hammer) {
        energy = trim(v->mode, &v->nact, v->e_floor) + trim(v->sec, &v->nsec_act, v->e_floor);
    } else {
        for (int k = 0; k < v->nmodes; k++)
            energy += reso_energy(&v->mode[k]);
    }
    v->energy = energy;
    if (!v->hammer) {
        const int opt = e->p[PIANO_P_OPTIMIZED] > 0.5f;
        if (v->e_ref <= 0.0f) {
            v->e_ref = energy; /* the level the blow left */
            v->e_floor = opt ? dsp_maxf(PIANO_SILENT, PIANO_OPT_REL * energy) : PIANO_SILENT;
        } else if (energy < (opt ? PIANO_OPT_LON : 1e-3f) * v->e_ref) {
            v->lon_on = 0;
        }
    }

    dsp_ramp_mul(y, PIANO_GAIN * vol0, PIANO_GAIN * vol1, n);
    voice_out(&e->poly, vi, y, n, v->pan_l, v->pan_r, L, R);
    vpoly_end_block(&e->poly, vi, v->hammer || energy > 0.0f);
}


/* ---------------- rendering the tine model ---------------- */

/* the hammer against the tine, sample by sample (as the felt against a string): q gets the tip's displacement */
static DSP_FAST_CODE void tine_strike(piano_voice_t *v, float *q, int n, float sr)
{
    const int nm = v->nmodes;
    const float mu = cant_of(v->model)->tip_mu;
    for (int i = 0; i < n; i++) {
        float ys = 0.0f, tip = 0.0f;
        for (int k = 0; k < nm; k++) {
            const float z = reso_step(&v->mode[k]);
            ys += v->h[k] * z;
            tip += v->tip[k] * z;
        }
        const float yh = 2.0f * v->yh1 - v->yh2 - v->fh * v->kh;
        const float d = yh - ys;
        /* Hunt-Crossley: K d^p (1 + mu dd/dt), never pulling */
        const float F = d > 0.0f ? dsp_clampf(v->felt_k * fm_pow(d, v->felt_p) * (1.0f + mu * (d - v->hp_x) * sr), 0.0f,
                                              v->f_cap * d) : 0.0f;
        v->hp_x = d; /* the last squeeze (the acoustic model's DC blocker state is free here) */
        for (int k = 0; k < nm; k++)
            v->mode[k].zr += v->g[k] * F;
        v->yh2 = v->yh1, v->yh1 = yh, v->fh = F;
        q[i] = tip;
        v->quiet = F > 0.0f ? 0 : v->quiet + 1;
        if (--v->contact_left <= 0 || v->quiet > (int)(PIANO_CONTACT_GAP * sr))
            v->hammer = 0;
    }
}

/* the tine ringing by itself: the tip's displacement into q */
static DSP_FAST_CODE void tine_ring(piano_voice_t *v, float *q, int n)
{
    for (int k = 0; k < v->nmodes; k++) {
        reso_t *r = &v->mode[k];
        const float c = r->c, s = r->s, w = v->tip[k];
        float zr = r->zr, zi = r->zi;
        for (int i = 0; i < n; i++) {
            const float nr = c * zr - s * zi;
            zi = s * zr + c * zi;
            zr = nr;
            q[i] += w * zi;
        }
        r->zr = zr, r->zi = zi;
    }
}

/* the pickup: the flux phi(u) = exp(-u^2) of the magnet across the tine's path, u = (tip / field) x bark + voicing;
 * the coil's voltage is its derivative (a difference from one sample to the next), scaled so that the fundamental of
 * a small swing keeps about one level whatever the bark (in widths of the field at bark 1). The Gaussian is smooth:
 * even a hard, offset C6 has its 12th harmonic 139 dB down, so nothing folds back at 48 kHz without oversampling */
static DSP_FAST_CODE void tine_pickup(piano_t *e, piano_voice_t *v, const float *q, float *y, int n)
{
    const cantilever_t *ct = cant_of(v->model);
    const int cap = ct->capacitive;
    const float c = v->tine_bark / ct->field, u0 = v->tine_u0;
    /* the voltage grows with the frequency; half of that is taken back (the bass's harmonics would be too loud) */
    const float k = ct->gain * e->sr / (FM_TWO_PI * fm_sqrt(v->f0 * 261.63f) * v->tine_bark);
    float prev = v->phi_prev;
    const float dev = e->p[PIANO_P_DEVIATION];
    if (dev > 0.0f) { /* the deviation: a pole that is not symmetric, the field bent to one side */
        const float a = 0.5f * dev * dsp_deviate((uint32_t)e->p[PIANO_P_SEED], DEV_TINE_PICKUP);
        for (int i = 0; i < n; i++) {
            const float x = q[i] * c, u = x + u0 + a * x * x, ph = pickup_curve(cap, u);
            y[i] = k * (ph - prev);
            prev = ph;
        }
        v->phi_prev = prev;
        return;
    }
    for (int i = 0; i < n; i++) {
        const float u = q[i] * c + u0, ph = pickup_curve(cap, u);
        y[i] = k * (ph - prev);
        prev = ph;
    }
    v->phi_prev = prev;
}

static DSP_FAST_CODE void tine_render(piano_t *e, int vi, float vol0, float vol1, float *L, float *R)
{
    const int n = SYNTH_BLOCK;
    piano_voice_t *v = &e->v[vi];
    const int note = vpoly_note(&e->poly, vi);
    const float *vm = vpoly_vmod(&e->poly, vi);
    const float f0 = note_f0(e, v, note, vm[VM_PITCH]);
    if (f0 != v->f0) {
        v->vm_pitch = vm[VM_PITCH];
        v->f0 = f0;
        retune(e, v);
    }
    if (v->version != e->version && e->blocks - v->built_at >= 8u) {
        const int damped = v->damped;
        tine_build(e, v, note);
        place(e, v, note);
        if (damped)
            damp(e, v);
        v->version = e->version;
        v->built_at = e->blocks;
    }
    if (v->released && !v->damped)
        damp(e, v);
    float q[SYNTH_BLOCK] = {0.0f}, y[SYNTH_BLOCK];
    if (v->hammer)
        tine_strike(v, q, n, e->sr);
    else
        tine_ring(v, q, n);
    tine_pickup(e, v, q, y, n);
    const float c = v->tine_bark / cant_of(v->model)->field;
    float energy = 0.0f;
    for (int k = 0; k < v->nmodes; k++)
        energy += reso_energy(&v->mode[k]);
    energy *= c * c; /* in widths of the pickup's field */
    v->energy = energy;
    dsp_ramp_mul(y, vol0, vol1, n);
    voice_out(&e->poly, vi, y, n, v->pan_l, v->pan_r, L, R);
    vpoly_end_block(&e->poly, vi, v->hammer || energy > PIANO_SILENT);
}

/* ---------------- engine_ops ---------------- */

static void piano_init(void *st, float sample_rate)
{
    piano_t *e = st;
    e->sr = sample_rate;
    e->quiet_max = (int)(PIANO_CONTACT_GAP * sample_rate);
    for (int i = 0; i < PIANO_P_COUNT; i++)
        e->p[i] = piano_params[i].def;
    e->bend = 0.0f;
    e->version = 1;
    e->blocks = 0;
    e->vol_prev = fm_db2lin(e->p[PIANO_P_VOLUME]);
    e->hp_r = 1.0f - FM_TWO_PI * 4.0f / sample_rate; /* the longitudinal force's DC blocker: 4 Hz */
    for (int ch = 0; ch < 2; ch++)
        for (int k = 0; k < PIANO_BOARD; k++)
            reso_clear(&e->board[ch][k]);
    instrument_build(e);
    sym_build(e);
    sym_clear(e);
    e->rng = dsp_seed(0xB10Bu);
    e->board_prev = e->p[PIANO_P_SOUNDBOARD];
    e->board_on = 0;
    e->lp_l = e->lp_r = e->rhp_l = e->rhp_r = 0.0f;
    vpoly_init(&e->poly, PIANO_VOICES, sample_rate, &piano_poly_ops, e);
    for (int i = 0; i < PIANO_VOICES; i++) {
        piano_voice_t *v = &e->v[i];
        v->nmodes = v->nsec = v->nact = v->nsec_act = v->nexc = v->nlon = 0;
        v->released = v->damped = 0;
        v->model = PIANO_MODEL_ACOUSTIC;
        v->vm_pitch = 0.0f;
        v->f0 = 0.0f;
        v->tine_u0 = e->p[PIANO_P_VOICING];
        v->tine_bark = e->p[PIANO_P_BARK];
        v->jit_x = v->jit_k = 0.0f;
        voice_silence(e, i);
    }
}

static vpoly_t *piano_poly(void *st) { return &((piano_t *)st)->poly; }

static void piano_set_param(void *st, int id, float norm)
{
    piano_t *e = st;
    if (id < 0 || id >= PIANO_P_COUNT)
        return;
    const float before = e->p[id];
    e->p[id] = param_from_norm(&piano_params[id], norm);
    /* the settings the sounding strings take (the others act at the next blow, or are read every block) */
    const int live = id == PIANO_P_DECAY || id == PIANO_P_DAMPING || id == PIANO_P_INHARMONICITY || id == PIANO_P_UNISON ||
                     id == PIANO_P_AFTERSOUND || id == PIANO_P_DAMPER || id == PIANO_P_WIDTH || id == PIANO_P_BRIDGE ||
                     id == PIANO_P_BASS_SUSTAIN || id == PIANO_P_DECAY_TRACK || id == PIANO_P_BELL ||
                     id == PIANO_P_BELL_DECAY || id == PIANO_P_TONEBAR || id == PIANO_P_BEAT;
    if (live && e->p[id] != before)
        e->version++;
    if (vpoly_active_count(&e->poly) == 0)
        e->vol_prev = fm_db2lin(e->p[PIANO_P_VOLUME]);
}

static void piano_pitch_bend(void *st, float bend) { ((piano_t *)st)->bend = dsp_clampf(bend, -1.0f, 1.0f); }

/* ---------------- the sympathetic strings ----------------
 * Every key has its strings, and those no hammer struck still sit on the bridge: when their dampers are off (the
 * sustain pedal, or the top keys that have none) they answer the partials of the struck notes that fall on theirs,
 * and ring on after them: the halo of a pedalled piano (Bank et al. 2010, Sec. VI; Zambon, Lehtonen & Bank, DAFx
 * 2008). A bank of resonators, one per partial kept (each key's fundamental, the 2nd partial up to B4, the 3rd up to
 * B3), driven by the voices' bridge force: at a quarter of the sample rate, the force low-passed then taken every 4th
 * sample, the output interpolated back. A resonator's input gain is 1 - r of its free radius, so that its answer at
 * resonance is the same whatever its decay; a damped one dies within the damper's time. */
#define PIANO_SYM_GAIN 0.2f /* the halo at sympathy 1: about -16 dB under a held note after a few seconds, 0.5 about -22 */

static void sym_build(piano_t *e)
{
    const float *p = e->p, sr4 = e->sr / (float)PIANO_SYM_DEC;
    int k = 0;
    for (int part = 1; part <= 3; part++)
        for (int key = 21; key <= (part == 1 ? 108 : part == 2 ? 71 : 59) && k < PIANO_SYM; key++, k++) {
            const float n = (float)key, B = p[PIANO_P_INHARMONICITY] * piano_b(n), kk = (float)part;
            const float f = fm_mtof(n + piano_stretch(e, key)) * kk * fm_sqrt((1.0f + B * kk * kk) / (1.0f + B));
            const float t60 = dsp_clampf(p[PIANO_P_DECAY] * fm_exp2(-(n - 60.0f) * (p[PIANO_P_DECAY_TRACK] / 12.0f)), 0.3f, 40.0f);
            const float r = radius_of(6.9077553f / t60 + p[PIANO_P_DAMPING] * 6e-7f * f * f, sr4);
            e->sym_key[k] = (uint8_t)key;
            e->sym_f[k] = dsp_minf(f, 0.45f * sr4);
            e->sym_rf[k] = r;
            e->sym_g[k] = 1.0f - r;
            const float pos = p[PIANO_P_WIDTH] * dsp_clampf((n - 64.0f) * (1.0f / 40.0f), -1.0f, 1.0f);
            voice_pan(pos, &e->sym_pl[k], &e->sym_pr[k]);
            e->sym_free[k] = -1;
        }
    const float built[7] = {p[PIANO_P_INHARMONICITY], p[PIANO_P_DECAY], p[PIANO_P_DECAY_TRACK], p[PIANO_P_DAMPING],
                            p[PIANO_P_WIDTH], p[PIANO_P_DAMPER], p[PIANO_P_STRETCH]};
    for (int i = 0; i < 7; i++)
        e->sym_built[i] = built[i];
}

static void sym_clear(piano_t *e)
{
    for (int k = 0; k < PIANO_SYM; k++)
        reso_rest(&e->sym[k]);
    e->sym_lp = 0.0f;
    for (int i = 0; i < 3; i++)
        e->sym_hl[i] = e->sym_hr[i] = 0.0f;
    e->sym_phase = 0;
}

/* the strings x (the voices' sum before the soundboard, l and r) drive the free strings; their answer is added */
static DSP_FAST_CODE void sym_render(piano_t *e, float *l, float *r)
{
    const float *p = e->p, amount = p[PIANO_P_SYMPATHY] * PIANO_SYM_GAIN;
    if (amount <= 0.0f || p[PIANO_P_MODEL] > 0.5f)
        return;
    const float built[7] = {p[PIANO_P_INHARMONICITY], p[PIANO_P_DECAY], p[PIANO_P_DECAY_TRACK], p[PIANO_P_DAMPING],
                            p[PIANO_P_WIDTH], p[PIANO_P_DAMPER], p[PIANO_P_STRETCH]};
    for (int i = 0; i < 7; i++)
        if (built[i] != e->sym_built[i]) {
            sym_build(e);
            break;
        }
    /* which strings are free: dampers off (the pedal, or none on the top keys), and not the struck key's own */
    uint8_t sounding[128] = {0};
    for (int vi = 0; vi < PIANO_VOICES; vi++)
        if (vpoly_active(&e->poly, vi))
            sounding[vpoly_note(&e->poly, vi) & 127] = 1;
    const int pedal = e->poly.sustain;
    const float sr4 = e->sr / (float)PIANO_SYM_DEC, inv_sr4 = 1.0f / sr4;
    const float rd = radius_of(6.9077553f / p[PIANO_P_DAMPER], sr4);
    /* the force, low-passed (one pole at 5 kHz) and taken every 4th sample */
    enum { M = SYNTH_BLOCK / PIANO_SYM_DEC };
    float u[M], ol[M] = {0.0f}, orr[M] = {0.0f}, tmp[M];
    const float a = fm_onepole(FM_TWO_PI * 5000.0f / e->sr);
    float lp = e->sym_lp;
    for (int i = 0, j = 0; i < SYNTH_BLOCK; i++) {
        lp += a * (l[i] + r[i] - lp);
        if ((i & (PIANO_SYM_DEC - 1)) == PIANO_SYM_DEC - 1)
            u[j++] = lp;
    }
    e->sym_lp = lp;
    for (int k = 0; k < PIANO_SYM; k++) {
        const int key = e->sym_key[k];
        const int8_t want = (int8_t)((pedal || key >= PIANO_NO_DAMPER) && !sounding[key]);
        reso_t *z = &e->sym[k];
        if (want != e->sym_free[k]) {
            mode_set(z, e->sym_f[k], want ? e->sym_rf[k] : rd, inv_sr4);
            e->sym_free[k] = want;
        }
        if (!want && reso_energy(z) < PIANO_SILENT) { /* damped and silent: nothing to compute */
            reso_rest(z);
            continue;
        }
        for (int j = 0; j < M; j++)
            tmp[j] = 0.0f;
        reso_drive(z, u, want ? e->sym_g[k] : 0.0f, tmp, M);
        for (int j = 0; j < M; j++)
            ol[j] += tmp[j] * e->sym_pl[k], orr[j] += tmp[j] * e->sym_pr[k];
    }
    /* back to the sample rate: a cubic through four outputs (one of them late), which leaves the images of a 4 kHz
     * string (at 8 and 16 kHz) about 30 dB under it where a line between two outputs left them 12 dB under */
    float *hl = e->sym_hl, *hr = e->sym_hr;
    for (int j = 0; j < M; j++) {
        for (int q = 0; q < PIANO_SYM_DEC; q++) {
            const float t = (float)(q + 1) * (1.0f / (float)PIANO_SYM_DEC);
            l[j * PIANO_SYM_DEC + q] += amount * dsp_hermite4(hl[0], hl[1], hl[2], ol[j], t);
            r[j * PIANO_SYM_DEC + q] += amount * dsp_hermite4(hr[0], hr[1], hr[2], orr[j], t);
        }
        hl[0] = hl[1], hl[1] = hl[2], hl[2] = ol[j];
        hr[0] = hr[1], hr[1] = hr[2], hr[2] = orr[j];
    }
}

static DSP_FAST_CODE void piano_render(void *st, float *L, float *R)
{
    piano_t *e = st;
    const float vol0 = e->vol_prev, vol1 = fm_db2lin(e->p[PIANO_P_VOLUME]);
    e->vol_prev = vol1;
    e->blocks++;
    float l[SYNTH_BLOCK] = {0.0f}, r[SYNTH_BLOCK] = {0.0f}; /* the strings alone, then through the board */
    float tl[SYNTH_BLOCK] = {0.0f}, tr[SYNTH_BLOCK] = {0.0f}; /* the tines, then through the low-pass */
    int tines = 0;
    for (int vi = 0; vi < PIANO_VOICES; vi++)
        if (vpoly_active(&e->poly, vi)) {
            if (struck_cantilever(e->v[vi].model)) {
                tine_render(e, vi, vol0, vol1, tl, tr);
                tines = 1;
            } else if (e->v[vi].model == PIANO_MODEL_MEASURED) {
                measured_render(e, vi, vol0, vol1, tl, tr);
                tines = 1;
            } else {
                voice_render(e, vi, vol0, vol1, l, r);
            }
        }
    sym_render(e, l, r);
    board_render(e, l, r);
    for (int i = 0; i < SYNTH_BLOCK; i++)
        L[i] += l[i], R[i] += r[i];
    if ((e->inst_seed != e->p[PIANO_P_SEED] || e->inst_dev != e->p[PIANO_P_DEVIATION]) && e->blocks - e->board_built >= 8u)
        instrument_build(e); /* another instrument: its board and bridge (the next notes are built on them) */
    if (tines) {
        const float hp = cant_of((int)e->p[PIANO_P_MODEL])->hp_hz;
        if (hp > 0.0f) { /* the reed pickup's high-pass: the input less its low-pass */
            const float h = fm_onepole(FM_TWO_PI * hp / e->sr);
            float ql = e->rhp_l, qr = e->rhp_r;
            for (int i = 0; i < SYNTH_BLOCK; i++) {
                ql += h * (tl[i] - ql), qr += h * (tr[i] - qr);
                tl[i] -= ql, tr[i] -= qr;
            }
            e->rhp_l = ql, e->rhp_r = qr;
        }
        const float a = fm_onepole(FM_TWO_PI * e->p[PIANO_P_TONE] / e->sr);
        float yl = e->lp_l, yr = e->lp_r;
        for (int i = 0; i < SYNTH_BLOCK; i++) {
            yl += a * (tl[i] - yl), yr += a * (tr[i] - yr);
            L[i] += yl, R[i] += yr;
        }
        e->lp_l = yl, e->lp_r = yr;
    } else {
        e->lp_l = e->lp_r = e->rhp_l = e->rhp_r = 0.0f;
    }
}

static const engine_stage_t piano_stages[] = {
    {"character", "Character", "source", "seed deviation", "", NULL, NULL, 0.0f, 0.0f},
    {"hammer", "Hammer", "source", "hardness strike hammer_mass velocity_curve variation", "", NULL, NULL, 0.0f, 0.0f},
    {"strings", "Strings", "filter", "decay damping inharmonicity stretch unison unison_scatter aftersound partials phantom bridge bass_sustain decay_track optimized", "hammer", NULL, NULL, 0.0f, 0.0f},
    {"board", "Soundboard", "filter", "soundboard board_size board_damping board_tone board_grain sympathy", "strings", NULL, NULL, 0.0f, 0.0f},
    {"tines", "Tines", "filter", "model bell bell_decay tonebar beat voicing bark key_scatter tone", "hammer", NULL, NULL, 0.0f, 0.0f},
    {"amp", "Amp", "amp", "damper volume width", "board", NULL, NULL, 0.0f, 0.0f},
    {"voice", "Voice", "voice", "bend_range", "", NULL, NULL, 0.0f, 0.0f},
};

const engine_ops_t piano_engine = {
    .name = "piano",
    .description = "modal piano: per note up to 96 inharmonic string modes struck by a nonlinear felt hammer (the tone "
                   "follows the blow), unison strings and two polarizations (beating, double decay), phantom partials from the longitudinal motion, dampers, a shared stereo soundboard; or (model tines) an electric "
                   "piano: struck tines and tone bars before a nonlinear electromagnetic pickup; or (model measured) a recorded "
                   "tine piano's modes (16 voices)",
    .params = piano_params,
    .param_count = PIANO_P_COUNT,
    .voices = PIANO_VOICES,
    .init = piano_init,
    .poly = piano_poly,
    .set_param = piano_set_param,
    .pitch_bend = piano_pitch_bend,
    .mod_wheel = NULL,
    .render = piano_render,
    .stages = piano_stages,
    .stage_count = (int)(sizeof piano_stages / sizeof piano_stages[0]),
};
