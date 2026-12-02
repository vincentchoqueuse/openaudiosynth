/* modal.c — modal synthesis engine (see modal.h).
 * Mode k: complex one-pole z <- z * r e^{jw} + excitation, output Im(z) (exact frequency and decay,
 * unconditionally stable, cheap: 4 mul + 4 add per sample). Coefficients are rebuilt per block only
 * when a parameter, the bend or the release state changes (pitch moves in block steps; the phasor
 * keeps the phase continuous). Bow excitation per mode is scaled by sqrt(1 - r^2) so its steady level
 * does not depend on the decay time. */
#include "modal.h"
#include "../core/fastmath.h"

#define MODAL_VOICE_GAIN 0.125f /* -18 dBFS per voice */

enum { M_HARMONIC = 0, M_STRING, M_BAR, M_MARIMBA, M_BELL, M_MEMBRANE, M_BOWL, M_TUBE, M_COUNT };

static const char *const model_labels[] = {"harmonic", "string", "bar", "marimba", "bell",
                                            "membrane", "bowl", "tube", NULL};

#define TABLE_MODES 16

/* Measured/theoretical mode ratios for the table-based models (bar .. bowl, in enum order).
 * harmonic, string and tube are computed (any number of modes). Physical sources in modal.h. */
static const float ratio_table[M_BOWL - M_BAR + 1][TABLE_MODES] = {
    /* free-free uniform bar (glockenspiel, vibraphone without tuning) */
    {1.0f, 2.757f, 5.404f, 8.933f, 13.344f, 18.638f, 24.814f, 31.872f, 39.812f, 48.635f, 58.34f, 68.927f,
     80.397f, 92.748f, 105.982f, 120.1f},
    /* tuned (undercut) marimba bar: first overtones tuned near 4 and 10 */
    {1.0f, 3.99f, 9.95f, 17.3f, 26.7f, 37.9f, 50.9f, 65.6f, 82.1f, 100.3f, 120.4f, 142.0f, 165.5f, 190.7f,
     217.6f, 246.3f},
    /* church bell partials: hum, prime, tierce (minor third), quint, nominal, then upper partials */
    {0.5f, 1.0f, 1.2f, 1.5f, 2.0f, 2.5f, 2.667f, 3.0f, 4.0f, 5.333f, 6.0f, 6.667f, 8.0f, 9.333f, 10.667f, 12.0f},
    /* ideal circular membrane: zeros of the Bessel functions */
    {1.0f, 1.594f, 2.136f, 2.296f, 2.653f, 2.918f, 3.156f, 3.501f, 3.6f, 3.652f, 4.06f, 4.154f, 4.229f, 4.601f,
     4.832f, 4.903f},
    /* bowl / glass (circular-plate-like, widely spaced partials) */
    {1.0f, 2.71f, 5.15f, 8.43f, 12.5f, 17.4f, 23.0f, 29.4f, 36.6f, 44.5f, 53.2f, 62.6f, 72.8f, 83.7f, 95.4f,
     107.8f},
};

/* Ratio of partial j (0-based) to the note frequency, or 0 if the model has no such partial.
 * Stiff string: f_j = (j+1) f0 sqrt((1 + B (j+1)^2) / (1 + B)), normalized so partial 1 is in tune. */
static float model_ratio(int model, int j, float B)
{
    const float k = (float)(j + 1);
    switch (model) {
    case M_HARMONIC: return k;
    case M_STRING: return k * fm_exp2(0.5f * (fm_log2(1.0f + B * k * k) - fm_log2(1.0f + B)));
    case M_TUBE: return 2.0f * k - 1.0f;
    default: return j < TABLE_MODES ? ratio_table[model - M_BAR][j] : 0.0f;
    }
}

static const char *const strings_labels[] = {"piano", "1", "2", "3", NULL};

const param_desc_t modal_params[MODAL_P_COUNT] = {
    PARAM(MODAL_P_MODEL, "model", "resonator.model", 0.0f, 7.0f, 4.0f, PARAM_INT, "", 0, model_labels,
          "resonator: harmonic = ideal string, string = stiff string (piano; see inharmonicity), bar = glockenspiel, "
          "marimba, bell = church bell (minor-third tierce, low hum), membrane = drum/gong, bowl = singing bowl/glass, "
          "tube = hollow odd harmonics"),
    PARAM(MODAL_P_MODES, "modes", "resonator.modes", 1.0f, 32.0f, 12.0f, PARAM_INT, "", 0, NULL,
          "number of resonant modes (more = richer and costlier): 6-8 for bars and bells, 24-32 for a piano; "
          "table models (bar..bowl) use at most 16"),
    PARAM(MODAL_P_STRETCH, "stretch", "resonator.stretch", -0.3f, 0.3f, 0.0f, PARAM_LIN, "", 1, NULL,
          "bends the mode ratios (ratio^(1+stretch)): invents new, unheard materials; 0 = the physical model"),
    PARAM(MODAL_P_DECAY, "decay", "resonator.decay", 0.05f, 30.0f, 4.0f, PARAM_EXP, "s", 1, NULL,
          "ring time (T60) of the fundamental: 0.3 s wood, 2-4 s metal bar, 10+ s bell or bowl"),
    PARAM(MODAL_P_DAMPING, "damping", "resonator.damping", 0.0f, 4.0f, 1.0f, PARAM_LIN, "", 1, NULL,
          "how much faster high modes die (0 = all equal, metallic shimmer; 2+ = soft, wooden)"),
    PARAM(MODAL_P_RELEASE, "release", "resonator.release", 0.01f, 20.0f, 2.0f, PARAM_EXP, "s", 1, NULL,
          "ring time after note-off (a damper); set >= decay to let notes ring freely"),
    PARAM(MODAL_P_BRIGHTNESS, "brightness", "resonator.brightness", 0.0f, 1.0f, 0.6f, PARAM_LIN, "", 1, NULL,
          "level of high modes vs low ones: 0 = dark and round, 1 = bright and glassy"),
    PARAM(MODAL_P_POSITION, "position", "exciter.position", 0.0f, 0.5f, 0.0f, PARAM_LIN, "", 1, NULL,
          "strike position (0 = off): 0.5 hits the middle and cancels even modes, 0.1-0.2 = edge, hollow comb"),
    PARAM(MODAL_P_HARDNESS, "hardness", "exciter.hardness", 0.0f, 1.0f, 0.6f, PARAM_LIN, "", 1, NULL,
          "mallet hardness: 0 = felt (5 ms contact, dull), 1 = metal (0.15 ms, sharp attack)"),
    PARAM(MODAL_P_NOISE, "noise", "exciter.noise", 0.0f, 1.0f, 0.1f, PARAM_LIN, "", 1, NULL,
          "noise burst in the strike: scrape, breath, chiff"),
    PARAM(MODAL_P_VEL_BRIGHT, "vel_brightness", "exciter.velocity_brightness", 0.0f, 1.0f, 0.5f, PARAM_LIN, "", 0, NULL,
          "soft notes are darker (like a real mallet)"),
    PARAM(MODAL_P_BOW, "bow", "exciter.bow", 0.0f, 1.0f, 0.0f, PARAM_LIN, "", 1, NULL,
          "continuous noise excitation while the key is held: bowed glass, singing bowls, endless drones"),
    PARAM(MODAL_P_BOW_ATTACK, "bow_attack", "exciter.bow_attack", 0.01f, 10.0f, 1.0f, PARAM_EXP, "s", 1, NULL,
          "time for the bow to reach full level"),
    PARAM(MODAL_P_VARIATION, "variation", "resonator.variation", 0.0f, 30.0f, 4.0f, PARAM_LIN, "cent", 0, NULL,
          "random per-note detune of each mode: every strike is slightly different, beating partials"),
    PARAM(MODAL_P_VOLUME, "volume", "output.volume", -60.0f, 24.0f, 0.0f, PARAM_DB, "dB", 1, NULL, "engine volume in dB"),
    PARAM(MODAL_P_SPREAD, "pan_spread", "voice.pan_spread", 0.0f, 1.0f, 0.5f, PARAM_LIN, "", 0, NULL,
          "random stereo position per note (0 = centre)"),
    PARAM(MODAL_P_BEND_RANGE, "bend_range", "voice.bend_range", 0.0f, 24.0f, 2.0f, PARAM_INT, "st", 0, NULL, "pitch-bend range in semitones"),
    PARAM(MODAL_P_INHARMONICITY, "inharmonicity", "resonator.inharmonicity", 0.00001f, 0.02f, 0.0004f, PARAM_EXP, "", 1, NULL,
          "string stiffness B (model string): partials sharpen as k*sqrt(1+B k^2); 1e-4 bass strings, "
          "3e-4..1e-3 piano middle, 5e-3+ bright treble / bell-like"),
    PARAM(MODAL_P_UNISON, "unison", "resonator.unison", 0.0f, 10.0f, 0.0f, PARAM_LIN, "cent", 1, NULL,
          "2 strings per partial (first 8 partials) detuned by this many cents, one decaying faster: piano "
          "beating and double decay (prompt sound + long aftersound); 0.5-2 cents for a piano"),
    PARAM(MODAL_P_DECAY_KEYTRACK, "decay_keytrack", "resonator.decay_keytrack", 0.0f, 1.0f, 0.0f, PARAM_LIN, "", 1, NULL,
          "high notes ring shorter: decay x 2^(-keytrack x octaves above C4); ~0.8-1 for a piano"),
    PARAM(MODAL_P_AFTERSOUND, "aftersound", "resonator.aftersound", 0.0f, 1.0f, 1.0f, PARAM_LIN, "", 1, NULL,
          "unison double decay contrast: 0 = two similar strings (soft, even ring), 1 = a loud fast-decaying "
          "string plus a quiet long one (marked piano attack then long aftersound)"),
    PARAM(MODAL_P_TENSION, "tension", "resonator.tension", 0.0f, 1.0f, 0.0f, PARAM_LIN, "", 1, NULL,
          "string nonlinearity: a loud note stretches the string and raises its tension, mostly through the low "
          "partials: every partial starts sharp and glides down together as the note decays (the fundamental's "
          "envelope drives the others' pitch). 0 = linear; 0.3-0.6 = piano (a few cents), 1 = gong-like"),
    PARAM(MODAL_P_INHARM_KEYTRACK, "inharmonicity_keytrack", "resonator.inharmonicity_keytrack", 0.0f, 1.0f, 0.0f,
          PARAM_LIN, "", 0, NULL,
          "the stiffness follows the keyboard as on a piano: inharmonicity is its value at C4, rising about 25 times "
          "up to C7 (glassy, bell-like trebles) and a little again in the low bass; 0 = the same everywhere, 1 = a piano"),
    PARAM(MODAL_P_STRINGS, "strings", "resonator.strings", 0.0f, 3.0f, 2.0f, PARAM_INT, "", 0, strings_labels,
          "strings per note with unison on: piano = as a piano (one in the low bass, two in the low middle, three "
          "above), or 1, 2, 3 everywhere; with three, the in-phase motion dies fast (the attack) and the two others "
          "stay (the long aftersound), beating against each other"),
    PARAM(MODAL_P_HAMMER, "hammer", "exciter.hammer", 0.0f, 1.0f, 0.0f, PARAM_LIN, "", 0, NULL,
          "a piano's felt hammer: its contact gets shorter the harder the key is struck (the felt stiffens: brighter, "
          "a sharper attack) and the higher the note (lighter hammers), on top of the hardness; 0 = a fixed contact"),
    PARAM(MODAL_P_SOUNDBOARD, "soundboard", "resonator.soundboard", 0.0f, 1.0f, 0.0f, PARAM_LIN, "", 1, NULL,
          "the body under the strings: a set of damped resonances (90 Hz-2.8 kHz) every note drives, the wood and "
          "the case of a piano, a little width; 0 = the strings alone, 0.3-0.5 a piano"),
    PARAM_SEED(MODAL_P_SEED, "modal.seed", "its body's resonances, its notes' small mistunings"),
    PARAM_DEVIATION(MODAL_P_DEVIATION, "modal.deviation",
                    "every partial of every key moves off its place (up to 60 cents) and gets its own level (up to "
                    "6 dB), the stretch and the damping follow other laws"),
};

/* ---------------- coefficients ---------------- */

static void build_coeffs(modal_t *e, modal_voice_t *v, int note)
{
    const float *p = e->p;
    const int model = dsp_clampi((int)p[MODAL_P_MODEL], 0, M_COUNT - 1);
    const int nm = dsp_clampi((int)p[MODAL_P_MODES], 1, MODAL_MODES);
    const float f0 = fm_mtof((float)note + e->bend * p[MODAL_P_BEND_RANGE] + v->vm_pitch);
    const float fmax = 0.45f * e->sr, inv_sr = 1.0f / e->sr;
    const float stretch = p[MODAL_P_STRETCH], B = p[MODAL_P_INHARMONICITY] * modal_b_scale(p[MODAL_P_INHARM_KEYTRACK], (float)note);
    const float bright = dsp_clampf(p[MODAL_P_BRIGHTNESS] - (1.0f - v->vel) * p[MODAL_P_VEL_BRIGHT] * 0.6f + 0.25f * v->vm_bright,
                                    0.0f, 1.0f);
    const float tilt = 2.0f * (1.0f - bright); /* gain ~ ratio^-tilt */
    const float pos = v->vm_timbre != 0.0f ? dsp_clampf(p[MODAL_P_POSITION] + 0.5f * v->vm_timbre, 0.0f, 1.0f) : p[MODAL_P_POSITION];
    const float t_rel = p[MODAL_P_RELEASE];
    /* pitch-dependent decay: x 2^(-keytrack * octaves above C4) */
    const float t_base = p[MODAL_P_DECAY] * fm_exp2(-p[MODAL_P_DECAY_KEYTRACK] * ((float)note - 60.0f) * (1.0f / 12.0f));
    /* unison: the first `pairs` partials get 2 modes each (strings detuned by +/- unison/2 cents,
     * one decaying faster: prompt sound, the other slower: aftersound); the rest are single */
    const float uni = p[MODAL_P_UNISON];
    const int nstr = uni > 0.0f ? ((int)p[MODAL_P_STRINGS] ? (int)p[MODAL_P_STRINGS] : modal_piano_strings(note)) : 1;
    const int pairs = nstr > 1 ? dsp_clampi(nm / nstr, 0, 8) : 0; /* the partials on several strings */
    float sum2 = 0.0f;
    int slot = 0;
    v->last_ratio = v->cut_ratio = 0.0f;
    /* the deviation: this instrument's own laws and partials, from its seed (none at 0) */
    const float dev = p[MODAL_P_DEVIATION];
    const uint32_t seed = (uint32_t)p[MODAL_P_SEED];
    const float ex_s = dev > 0.0f ? 0.15f * dev * dsp_deviate(seed, 1u) : 0.0f;
    const float ex_d = dev > 0.0f ? fm_exp2(dev * dsp_deviate(seed, 2u)) : 1.0f;

    for (int j = 0; slot < nm; j++) {
        const float ratio0 = model_ratio(model, j, B);
        if (ratio0 <= 0.0f)
            break; /* the model has no more partials */
        float ratio_p = fm_pow(ratio0, (1.0f + stretch + ex_s));
        if (dev > 0.0f && j > 0) /* each partial of each key up to 60 cents off */
            ratio_p *= fm_exp2(dev * (60.0f / 1200.0f) * dsp_deviate(seed, 64u + (uint32_t)j + 128u * (uint32_t)note));
        if (f0 * ratio_p >= fmax) {
            v->cut_ratio = ratio_p;
            break; /* partials are increasing: all the next ones are above Nyquist too */
        }
        v->last_ratio = ratio_p;
        float g = fm_pow(ratio_p, -tilt);
        if (dev > 0.0f) /* its own level, up to 6 dB either way */
            g *= fm_exp2(dev * dsp_deviate(seed, 32u + (uint32_t)j));
        if (pos > 0.0f)
            g *= dsp_absf(fm_sin(0.5f * pos * (float)(j + 1))); /* sin(pi * (j+1) * pos) */
        const int strings = (j < pairs && slot + nstr - 1 < nm) ? nstr : 1;
        /* three strings: one a little flat, one a little sharp, one between (a tuner's unison is never exact) */
        static const float spread3[3] = {-0.5f, 0.5f, 0.12f};
        for (int u = 0; u < strings; u++, slot++) {
            const float cents = strings == 2 ? (u ? 0.5f : -0.5f) * uni : strings == 3 ? spread3[u] * uni : 0.0f;
            const float ratio = ratio_p * v->jitter[slot] * fm_exp2(cents * (1.0f / 1200.0f));
            const float f = dsp_minf(f0 * ratio, fmax);
            /* decay: high modes die faster with damping; the hum of a bell (ratio < 1) lasts longer */
            float t60 = t_base / dsp_maxf(0.2f, 1.0f + p[MODAL_P_DAMPING] * ex_d * (ratio - 1.0f) * 0.25f);
            /* double decay: aftersound 0 -> strings x0.45 / x1.6, equal levels; 1 -> x0.3 / x2.0, levels
             * 0.8 / 0.6 (the fast string carries the attack, the slow one the long aftersound) */
            const float as = p[MODAL_P_AFTERSOUND];
            if (strings == 2)
                t60 *= u ? 1.6f + 0.4f * as : 0.45f - 0.15f * as;
            else if (strings == 3) /* the in-phase motion (the first) dies fast, the two others ring on */
                t60 *= u == 0 ? 0.45f - 0.15f * as : u == 1 ? 1.6f + 0.4f * as : 1.3f + 0.3f * as;
            if (v->released)
                t60 = dsp_minf(t60, t_rel);
            const float r = fm_exp2(-FM_LOG2_1000 * inv_sr / t60);
            v->ratio[slot] = ratio;
            v->decay[slot] = r;
            float cs = fm_cos(f * inv_sr), sn = fm_sin(f * inv_sr);
            const float m2 = cs * cs + sn * sn;
            const float inv = 1.5f - 0.5f * m2; /* one Newton step: |(cs, sn)| = 1 to ~1e-12 */
            v->mode[slot].c = v->c0[slot] = r * cs * inv;
            v->mode[slot].s = v->s0[slot] = r * sn * inv;
            v->inc[slot] = f * inv_sr;
            v->w[slot] = (f / f0) * (f / f0);
            static const float g3[3][2] = {{0.62f, 0.08f}, {0.52f, -0.08f}, {0.46f, -0.08f}}; /* level, + x aftersound */
            const float gs = strings == 2   ? g * (u ? 0.70710678f - 0.10710678f * as : 0.70710678f + 0.09289322f * as)
                             : strings == 3 ? g * (g3[u][0] + g3[u][1] * as)
                                            : g;
            v->g_strike[slot] = gs;
            /* bow: steady level independent of decay, sqrt(1 - r^2) */
            v->g_bow[slot] = gs * fm_sqrt(dsp_maxf(1.0f - r * r, 1e-12f));
            sum2 += gs * gs;
        }
    }
    /* unused / above-Nyquist modes are dropped, their state cleared */
    for (int k = slot; k < MODAL_MODES; k++) {
        reso_clear(&v->mode[k]);
        v->g_strike[k] = v->g_bow[k] = 0.0f;
    }
    v->nmodes = slot;
    /* normalize the strike so the mode bank has unit power */
    const float norm = sum2 > 0.0f ? fm_rsqrt(sum2) : 0.0f;
    for (int k = 0; k < slot; k++) {
        v->g_strike[k] *= norm;
        v->g_bow[k] *= norm;
    }
    v->version = e->version;
    v->coeffs_released = v->released;
}

/* Only the pitch moved (per-note LFO, drift, bend of the voice): the gains and decays stay, the frequencies
 * are recomputed with the same expressions as build_coeffs (same result to the bit). Returns 0 when the set
 * of partials below 0.45 SR changes, which needs build_coeffs. */
static int retune_coeffs(modal_t *e, modal_voice_t *v, int note)
{
    const float *p = e->p;
    const float f0 = fm_mtof((float)note + e->bend * p[MODAL_P_BEND_RANGE] + v->vm_pitch);
    const float fmax = 0.45f * e->sr, inv_sr = 1.0f / e->sr;
    if (!(f0 * v->last_ratio < fmax) || (v->cut_ratio > 0.0f && !(f0 * v->cut_ratio >= fmax)))
        return 0;
    for (int k = 0; k < v->nmodes; k++) {
        const float f = dsp_minf(f0 * v->ratio[k], fmax), r = v->decay[k];
        float cs = fm_cos(f * inv_sr), sn = fm_sin(f * inv_sr);
        const float m2 = cs * cs + sn * sn;
        const float inv = 1.5f - 0.5f * m2;
        v->mode[k].c = v->c0[k] = r * cs * inv;
        v->mode[k].s = v->s0[k] = r * sn * inv;
        v->inc[k] = f * inv_sr;
        v->w[k] = (f / f0) * (f / f0);
    }
    return 1;
}

static void body_init(modal_t *e);

/* ---------------- vpoly callbacks ---------------- */

static void voice_start(void *eng, int vi, int note, float vel, int hard)
{
    modal_t *e = eng;
    modal_voice_t *v = &e->v[vi];
    v->vel = dsp_clampf(vel, 0.0f, 1.0f);
    /* a harder blow compresses the felt: harder, brighter hammer at high velocity */
    const float hardness =
        dsp_clampf(e->p[MODAL_P_HARDNESS] + (v->vel - 0.7f) * 0.6f * e->p[MODAL_P_VEL_BRIGHT], 0.0f, 1.0f);
    if (hard) {
        for (int k = 0; k < MODAL_MODES; k++) {
            reso_rest(&v->mode[k]);
            /* +/- variation cents per mode, fixed for this note */
            v->jitter[k] = fm_exp2(dsp_rand_bipolar(&e->rng) * e->p[MODAL_P_VARIATION] * (1.0f / 1200.0f));
        }
        v->jitter[0] = 1.0f; /* keep the reference mode in tune */
        v->vm_pitch = v->vm_bright = v->vm_timbre = 0.0f;
        const float pos = e->p[MODAL_P_SPREAD] * dsp_rand_bipolar(&e->rng);
        voice_pan(pos, &v->pan_l, &v->pan_r);
        v->bow_env = 0.0f;
        v->lp = 0.0f;
        v->rng = dsp_seed((uint32_t)note * 7919u + (uint32_t)vi + dsp_seed_offset(e->p[MODAL_P_SEED]));
    }
    v->released = 0;
    /* strike: raised-cosine pulse of unit area, 5 ms (felt) .. 0.15 ms (metal); a piano's hammer (hammer > 0): the
     * contact shortens as v^-0.43 with the velocity (the felt's force law F ~ x^2.5) and halves every two octaves up */
    const float hk = e->p[MODAL_P_HAMMER];
    const float hscale = hk > 0.0f ? fm_exp2(hk * (-0.43f * fm_log2(dsp_maxf(v->vel, 0.05f) / 0.7f) -
                                                    ((float)note - 60.0f) * (1.0f / 24.0f)))
                                   : 1.0f;
    const float contact = dsp_clampf((0.005f + (0.00015f - 0.005f) * hardness) * hscale, 0.0001f, 0.008f);
    v->strike_len = (int)(contact * e->sr) + 2;
    v->strike_pos = 0;
    v->strike_amp = 2.0f * v->vel / (float)v->strike_len; /* area = 2 x velocity: ~-18 dBFS per voice */
    v->noise_env = v->vel * e->p[MODAL_P_NOISE];
    v->noise_decay = fm_exp2(-FM_LOG2E / ((0.0005f + 0.004f * (1.0f - hardness)) * e->sr));
    v->gain_prev = MODAL_VOICE_GAIN * e->vol_prev;
    build_coeffs(e, v, note);
}

static void voice_release(void *eng, int vi) { ((modal_t *)eng)->v[vi].released = 1; }

static float voice_level(const void *eng, int vi) { return ((const modal_t *)eng)->v[vi].energy; }

static void voice_silence(void *eng, int vi)
{
    modal_voice_t *v = &((modal_t *)eng)->v[vi];
    for (int k = 0; k < MODAL_MODES; k++)
        reso_rest(&v->mode[k]);
    v->bow_env = 0.0f;
    v->strike_pos = v->strike_len;
    v->noise_env = 0.0f;
    v->energy = 0.0f;
}

static const vpoly_ops_t modal_poly_ops = {voice_start, voice_release, voice_level, voice_silence, NULL};

/* ---------------- engine_ops ---------------- */

static void modal_init(void *st, float sample_rate)
{
    modal_t *e = st;
    e->sr = sample_rate;
    for (int i = 0; i < MODAL_P_COUNT; i++)
        e->p[i] = modal_params[i].def;
    e->version = 1;
    e->bend = 0.0f;
    e->vol_prev = fm_db2lin(e->p[MODAL_P_VOLUME]); /* the volume glides in partmod; here, a ramp per block */
    body_init(e);
    e->rng = dsp_seed(0x30DA1u);
    vpoly_init(&e->poly, MODAL_VOICES, sample_rate, &modal_poly_ops, e);
    for (int i = 0; i < MODAL_VOICES; i++) {
        modal_voice_t *v = &e->v[i];
        for (int k = 0; k < MODAL_MODES; k++)
            v->jitter[k] = 1.0f;
        v->vel = 0.0f;
        v->released = 0;
        v->vm_pitch = v->vm_bright = v->vm_timbre = 0.0f;
        voice_silence(e, i);
    }
}

static vpoly_t *modal_poly(void *st) { return &((modal_t *)st)->poly; }

static void modal_set_param(void *st, int id, float norm)
{
    modal_t *e = st;
    if (id < 0 || id >= MODAL_P_COUNT)
        return;
    const float before = e->p[id];
    e->p[id] = param_from_norm(&modal_params[id], norm);
    e->version++;
    if (id == MODAL_P_SEED && e->p[id] != before) { /* another instrument: its own draws, its own body */
        e->rng = dsp_seed(0x30DA1u + dsp_seed_offset(e->p[id]));
        body_init(e);
    }
    if (vpoly_active_count(&e->poly) == 0)
        e->vol_prev = fm_db2lin(e->p[MODAL_P_VOLUME]); /* silent: the next note starts at the new volume (no ramp) */
}

static void modal_pitch_bend(void *st, float bend)
{
    modal_t *e = st;
    e->bend = dsp_clampf(bend, -1.0f, 1.0f);
    e->version++;
}

/* The string nonlinearity (tension modulation). The vibration stretches the string: the tension rises by
 * T = sum_k w_k y_k^2 (w_k = (f_k / f0)^2, y_k the mode's displacement), and every mode turns faster by a factor
 * 1 + g T: a loud note starts sharp and every partial glides down with the energy (driven mostly by the low
 * partials). Its fast components also frequency-modulate the modes slightly; the strong phantom partials of a
 * real piano come from longitudinal waves, not modelled here. A rotation keeps the modulus: stable whatever the
 * settings. The extra
 * angle d is small: cos d ~ 1 - d^2/2, sin d ~ d - d^3/6, whose modulus is just below 1 (never adds energy). */
#define TENSION_GAIN 0.004f     /* fractional speed-up per unit of tension, at tension 1 */
#define TENSION_MAX_SPEEDUP 0.06f

static DSP_FAST_CODE void voice_tension(modal_t *e, modal_voice_t *v, const float *es, const float *eb, float *y, int n)
{
    const float g = e->p[MODAL_P_TENSION] * TENSION_GAIN;
    const int nm = v->nmodes;
    /* the tension of the next sample is summed while the modes turn (one pass over them instead of two;
     * same terms in the same order, so the same result to the bit) */
    float T = 0.0f;
    for (int m = 0; m < nm; m++)
        T += v->w[m] * v->mode[m].zi * v->mode[m].zi;
    for (int i = 0; i < n; i++) {
        const float up = FM_TWO_PI * dsp_minf(g * T, TENSION_MAX_SPEEDUP);
        float out = 0.0f;
        T = 0.0f;
        /* two modes per pass: their independent chains of operations overlap in the FPU's pipeline; the sums
         * take the same terms in the same order, so the same result to the bit */
        int m = 0;
        for (; m + 1 < nm; m += 2) {
            reso_t *ra = &v->mode[m], *rb = &v->mode[m + 1];
            const float da = up * v->inc[m], db = up * v->inc[m + 1];
            const float da2 = da * da, db2 = db * db;
            const float cda = 1.0f - 0.5f * da2, sda = da * (1.0f - da2 * (1.0f / 6.0f));
            const float cdb = 1.0f - 0.5f * db2, sdb = db * (1.0f - db2 * (1.0f / 6.0f));
            const float ca = v->c0[m] * cda - v->s0[m] * sda, sa = v->s0[m] * cda + v->c0[m] * sda;
            const float cb = v->c0[m + 1] * cdb - v->s0[m + 1] * sdb, sb = v->s0[m + 1] * cdb + v->c0[m + 1] * sdb;
            const float ina = (es ? v->g_strike[m] * es[i] : 0.0f) + (eb ? v->g_bow[m] * eb[i] : 0.0f);
            const float inb = (es ? v->g_strike[m + 1] * es[i] : 0.0f) + (eb ? v->g_bow[m + 1] * eb[i] : 0.0f);
            const float nra = ca * ra->zr - sa * ra->zi + ina, nrb = cb * rb->zr - sb * rb->zi + inb;
            const float zia = sa * ra->zr + ca * ra->zi, zib = sb * rb->zr + cb * rb->zi;
            ra->zi = zia, ra->zr = nra;
            rb->zi = zib, rb->zr = nrb;
            out += zia;
            out += zib;
            T += v->w[m] * zia * zia;
            T += v->w[m + 1] * zib * zib;
        }
        for (; m < nm; m++) {
            reso_t *r = &v->mode[m];
            const float d = up * v->inc[m], d2 = d * d;
            const float cd = 1.0f - 0.5f * d2, sd = d * (1.0f - d2 * (1.0f / 6.0f));
            const float c = v->c0[m] * cd - v->s0[m] * sd, s = v->s0[m] * cd + v->c0[m] * sd;
            const float in = (es ? v->g_strike[m] * es[i] : 0.0f) + (eb ? v->g_bow[m] * eb[i] : 0.0f);
            const float nr = c * r->zr - s * r->zi + in;
            r->zi = s * r->zr + c * r->zi;
            r->zr = nr;
            out += r->zi;
            T += v->w[m] * r->zi * r->zi;
        }
        y[i] += out;
    }
}

static DSP_FAST_CODE void voice_render(modal_t *e, int vi, float vol0, float vol1, float *L, float *R)
{
    const int n = SYNTH_BLOCK;
    modal_voice_t *v = &e->v[vi];
    float es[SYNTH_BLOCK], eb[SYNTH_BLOCK], y[SYNTH_BLOCK];

    const float *vm = vpoly_vmod(&e->poly, vi); /* per-voice modulation, microtuning, MPE: rebuild when it moves */
    const int pitch_moved = vm[VM_PITCH] != v->vm_pitch;
    const int full = vm[VM_BRIGHT] != v->vm_bright || vm[VM_TIMBRE] != v->vm_timbre || v->version != e->version ||
                     v->coeffs_released != v->released;
    v->vm_pitch = vm[VM_PITCH], v->vm_bright = vm[VM_BRIGHT], v->vm_timbre = vm[VM_TIMBRE];
    if (full || (pitch_moved && !retune_coeffs(e, v, vpoly_note(&e->poly, vi))))
        build_coeffs(e, v, vpoly_note(&e->poly, vi));

    /* excitation: strike pulse + noise burst, and the bow. The modes take the burst per sample, so it is divided by
     * the rate gain to ring as loud at every rate (the bow's gains already hold its power: g_bow) */
    const float noise_g = 0.25f / fm_rate_gain(e->sr), rosin_k = fm_rate_coef(0.3f, e->sr);
    int strike = 0;
    for (int i = 0; i < n; i++) {
        float x = 0.0f;
        if (v->strike_pos < v->strike_len) {
            const float ph = (float)v->strike_pos / (float)v->strike_len;
            x = v->strike_amp * (1.0f - fm_cos(ph));
            v->strike_pos++;
            strike = 1;
        }
        if (v->noise_env > 1e-5f) {
            x += v->noise_env * dsp_rand_bipolar(&v->rng) * noise_g;
            v->noise_env *= v->noise_decay;
            strike = 1;
        }
        es[i] = x;
    }
    const float bow_target = v->released ? 0.0f : e->p[MODAL_P_BOW];
    const int bowing = bow_target > 0.0f || v->bow_env > 1e-5f;
    if (bowing) {
        const float t = v->released ? e->p[MODAL_P_RELEASE] : e->p[MODAL_P_BOW_ATTACK];
        const float k = fm_onepole((float)n / (t * e->sr));
        const float b0 = v->bow_env, b1 = b0 + (bow_target - b0) * k;
        v->bow_env = b1;
        for (int i = 0; i < n; i++) {
            v->lp += (dsp_rand_bipolar(&v->rng) - v->lp) * rosin_k; /* soft, rosin-like noise */
            eb[i] = v->lp * (b0 + (b1 - b0) * (float)(i + 1) / (float)n) * 2.0f;
        }
    }

    /* resonator bank: modes outer, samples inner */
    for (int i = 0; i < n; i++)
        y[i] = 0.0f;
    float energy = 0.0f;
    if (e->p[MODAL_P_TENSION] > 0.0f) {
        voice_tension(e, v, strike ? es : 0, bowing ? eb : 0, y, n);
        for (int k = 0; k < v->nmodes; k++)
            energy += reso_energy(&v->mode[k]);
    } else {
        /* the modes two at a time (reso_pair: the same sums, in the same order, as one by one), the odd one alone */
        const float *x1 = strike ? es : bowing ? eb : NULL, *x2 = strike && bowing ? eb : NULL;
        const float *g1 = strike ? v->g_strike : v->g_bow, *g2 = v->g_bow;
        int k = 0;
        for (; k + 1 < v->nmodes; k += 2)
            reso_pair(&v->mode[k], &v->mode[k + 1], x1, x1 ? g1[k] : 0.0f, x1 ? g1[k + 1] : 0.0f,
                      x2, x2 ? g2[k] : 0.0f, x2 ? g2[k + 1] : 0.0f, y, n);
        if (k < v->nmodes) {
            reso_t *m = &v->mode[k];
            if (x2)
                reso_drive2(m, x1, g1[k], x2, g2[k], y, n);
            else if (x1)
                reso_drive(m, x1, g1[k], y, n);
            else
                reso_ring(m, y, n);
        }
        for (k = 0; k < v->nmodes; k++)
            energy += reso_energy(&v->mode[k]);
    }
    v->energy = energy;

    /* gain (volume ramp) and steal fade */
    dsp_ramp_mul(y, MODAL_VOICE_GAIN * vol0, MODAL_VOICE_GAIN * vol1, n);
    voice_out(&e->poly, vi, y, n, v->pan_l, v->pan_r, L, R);
    /* silent: -100 dB of mode energy, strike over, no bow */
    const int sounding = energy > 1e-10f || v->strike_pos < v->strike_len || v->bow_env > 1e-5f || bow_target > 0.0f;
    vpoly_end_block(&e->poly, vi, sounding);
}

/* the soundboard's modes: fixed frequencies spread from 90 Hz to 2.8 kHz a little unevenly (a real board's are),
 * damped (40-130 ms), each with a gain that keeps its peak near 2 and falls slowly with the frequency */
static void body_init(modal_t *e)
{
    static const float spread[MODAL_BODY_MODES] = {0.0f, 0.37f, -0.21f, 0.18f, -0.33f, 0.29f, -0.12f, 0.41f,
                                                   -0.27f, 0.09f, -0.38f, 0.23f, -0.06f, 0.34f, -0.19f, 0.14f};
    for (int k = 0; k < MODAL_BODY_MODES; k++) {
        const uint32_t seed = (uint32_t)e->p[MODAL_P_SEED];
        const float sp = seed > 1u ? 0.8f * dsp_deviate(seed, 200u + (uint32_t)k) : spread[k]; /* another body */
        const float x = ((float)k + 0.5f * sp) / (float)(MODAL_BODY_MODES - 1);
        const float f = 90.0f * fm_exp2(x * 4.96f); /* 90 Hz .. 2.8 kHz */
        const float t60 = 0.13f - 0.09f * x;
        reso_clear(&e->body[k]);
        reso_tune(&e->body[k], f, t60, e->sr);
        const float r = fm_exp2(-FM_LOG2_1000 / (t60 * e->sr));
        e->body_g[k] = 2.0f * (1.0f - r) * (1.0f - 0.5f * x) * 0.35f;
    }
    e->board_prev = 0.0f;
}

static DSP_FAST_CODE void modal_render(void *st, float *L, float *R)
{
    modal_t *e = st;
    const float vol0 = e->vol_prev, vol1 = fm_db2lin(e->p[MODAL_P_VOLUME]);
    e->vol_prev = vol1;
    for (int vi = 0; vi < MODAL_VOICES; vi++)
        if (vpoly_active(&e->poly, vi))
            voice_render(e, vi, vol0, vol1, L, R);
    /* the soundboard: its modes driven by the voices' sum, the even ones on the left, the odd ones on the right */
    const float b0 = e->board_prev, b1 = e->p[MODAL_P_SOUNDBOARD];
    e->board_prev = b1;
    if (b0 <= 0.0f && b1 <= 0.0f)
        return;
    float m[SYNTH_BLOCK], bl[SYNTH_BLOCK] = {0.0f}, br[SYNTH_BLOCK] = {0.0f};
    for (int i = 0; i < SYNTH_BLOCK; i++)
        m[i] = 0.5f * (L[i] + R[i]);
    for (int k = 0; k < MODAL_BODY_MODES; k++)
        reso_drive(&e->body[k], m, e->body_g[k], k & 1 ? br : bl, SYNTH_BLOCK);
    const float d = (b1 - b0) / (float)SYNTH_BLOCK;
    for (int i = 0; i < SYNTH_BLOCK; i++) {
        const float w = b0 + d * (float)(i + 1);
        L[i] += w * bl[i];
        R[i] += w * br[i];
    }
}

/* the signal chain for interfaces (engine_stage_t): sources, then filter and amp, modulators below */
static const engine_stage_t modal_stages[] = {
    {"character", "Character", "source", "seed deviation", "", NULL, NULL, 0.0f, 0.0f},
    {"exciter", "Exciter", "source", "hardness hammer position noise bow bow_attack vel_brightness", "", NULL, NULL, 0.0f, 0.0f},
    {"resonator", "Resonator", "filter", "model modes stretch inharmonicity inharmonicity_keytrack decay damping brightness decay_keytrack tension unison strings aftersound soundboard",
     "exciter", NULL, NULL, 0.0f, 0.0f},
    {"amp", "Amp", "amp", "release volume pan_spread", "resonator", NULL, NULL, 0.0f, 0.0f},
    {"motion", "Motion", "mod", "variation", "", "resonator", NULL, 0.0f, 0.0f},
    {"voice", "Voice", "voice", "bend_range", "", NULL, NULL, 0.0f, 0.0f},
};

const engine_ops_t modal_engine = {
    .name = "modal",
    .description = "modal synthesis: banks of up to 32 resonators per note, struck (hammer/mallet + noise) or bowed (noise), "
                       "with stiff string (piano: inharmonicity, unison strings, double decay), bar, marimba, bell, membrane, bowl "
                       "and tube models (12 voices)",
    .params = modal_params,
    .param_count = MODAL_P_COUNT,
    .voices = MODAL_VOICES,
    .init = modal_init,
    .poly = modal_poly,
    .set_param = modal_set_param,
    .pitch_bend = modal_pitch_bend,
    .mod_wheel = NULL,
    .render = modal_render,
    .stages = modal_stages,
    .stage_count = (int)(sizeof modal_stages / sizeof modal_stages[0]),
};
