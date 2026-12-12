/* comp.c — stereo compressor (see comp.h). */
#include "comp.h"

#include "../core/fastmath.h"

#define COMP_FLOOR 1e-6f     /* -120 dBFS: the level below which the key counts as silence */
#define COMP_RMS_S 0.010f    /* averaging time of the RMS detector */
#define COMP_PEAK_S 0.020f   /* fall-back time of the peak detector */
#define COMP_SLOW_ATT 4.0f   /* the slow follower's attack and release, in units of the release set: it only */
#define COMP_SLOW_REL 10.0f  /* builds up on what lasts, and lets it go slowly */
#define COMP_DB 6.02059991f  /* dB per doubling */

void comp_reset(comp_t *c)
{
    c->hp[0] = c->hp[1] = c->hp_x[0] = c->hp_x[1] = 0.0f;
    c->ms = c->pk = 0.0f;
    c->fast = c->slow = c->gr = 0.0f;
}

void comp_init(comp_t *c, float sample_rate)
{
    c->sr = sample_rate;
    c->mix_prev = 0.0f;
    c->makeup_prev = 1.0f;
    comp_reset(c);
    comp_set(c, 0.0f, -18.0f, 4.0f, 6.0f, 0.010f, 0.150f, 1, 0.0f, 1, COMP_PEAK, 60.0f);
    c->makeup_prev = c->makeup;
}

/* one-pole coefficient reaching 63 % of a step in t seconds */
static float pole(float t, float sr) { return fm_onepole(1.0f / (dsp_maxf(t, 1e-5f) * sr)); }

void comp_set(comp_t *c, float mix, float threshold_db, float ratio, float knee_db, float attack_s, float release_s,
              int auto_release, float makeup_db, int auto_makeup, int detector, float sidechain_hz)
{
    c->mix = dsp_clampf(mix, 0.0f, 1.0f);
    c->threshold = dsp_clampf(threshold_db, -90.0f, 0.0f);
    c->slope = 1.0f / dsp_maxf(ratio, 1.0f) - 1.0f;
    c->knee = dsp_clampf(knee_db, 0.0f, 40.0f);
    c->k_att = pole(attack_s, c->sr);
    c->k_rel = pole(release_s, c->sr);
    c->k_slow_att = pole(COMP_SLOW_ATT * release_s, c->sr);
    c->k_slow_rel = pole(COMP_SLOW_REL * release_s, c->sr);
    c->k_hp = fm_onepole(6.2831853f * dsp_clampf(sidechain_hz, 10.0f, 0.2f * c->sr) / c->sr);
    c->k_ms = pole(COMP_RMS_S, c->sr);
    c->k_pk = pole(COMP_PEAK_S, c->sr);
    c->auto_release = auto_release != 0;
    c->detector = detector == COMP_RMS ? COMP_RMS : COMP_PEAK;
    /* automatic make-up: half of what the curve takes off a full-scale signal */
    const float full = auto_makeup ? -0.5f * c->slope * -c->threshold : 0.0f;
    c->makeup = fm_db2lin(dsp_clampf(makeup_db, -24.0f, 36.0f) + full);
}

/* reduction (dB, <= 0) the static curve gives a level x (dB): nothing below the knee, slope * (x - T) above it, a
 * parabola joining the two across the knee */
static inline float curve(const comp_t *c, float x)
{
    const float over = x - c->threshold, half = 0.5f * c->knee;
    if (over <= -half)
        return 0.0f;
    if (over >= half)
        return c->slope * over;
    const float t = over + half;
    return c->slope * t * t / (2.0f * c->knee);
}

DSP_FAST_CODE void comp_process(comp_t *c, float *L, float *R, const float *keyL, const float *keyR, int n)
{
    if (c->mix <= 0.0f && c->mix_prev <= 0.0f) { /* off: untouched */
        c->makeup_prev = c->makeup;
        return;
    }
    if (!keyL)
        keyL = L;
    if (!keyR)
        keyR = R;
    const float inv_n = 1.0f / (float)n;
    float mix = c->mix_prev, mk = c->makeup_prev;
    const float dmix = (c->mix - mix) * inv_n, dmk = (c->makeup - mk) * inv_n;
    float h0 = c->hp[0], h1 = c->hp[1], ms = c->ms, pk = c->pk, fast = c->fast, slow = c->slow, gr = c->gr;
    const float k_hp = c->k_hp, k_ms = c->k_ms, k_pk = c->k_pk;
    for (int i = 0; i < n; i++) {
        /* the key through its high-pass (the input less its low-pass), the louder side */
        h0 += k_hp * (keyL[i] - h0);
        h1 += k_hp * (keyR[i] - h1);
        const float a = dsp_absf(keyL[i] - h0), b = dsp_absf(keyR[i] - h1);
        const float lev = a > b ? a : b;
        float db;
        if (c->detector == COMP_RMS) {
            ms += k_ms * (lev * lev - ms);
            db = 0.5f * COMP_DB * fm_log2(dsp_maxf(ms, COMP_FLOOR * COMP_FLOOR));
        } else {
            pk = lev > pk ? lev : pk + k_pk * (lev - pk);
            db = COMP_DB * fm_log2(dsp_maxf(pk, COMP_FLOOR));
        }
        /* the reduction asked, then followed: quickly down (attack), slowly back (release) */
        const float want = curve(c, db);
        fast += (want < fast ? c->k_att : c->k_rel) * (want - fast);
        if (c->auto_release) {
            slow += (want < slow ? c->k_slow_att : c->k_slow_rel) * (want - slow);
            gr = fast < slow ? fast : slow;
        } else {
            gr = fast;
        }
        mix += dmix;
        mk += dmk;
        const float g = 1.0f + mix * (fm_db2lin(gr) * mk - 1.0f); /* dry + mix * (compressed - dry) */
        L[i] *= g;
        R[i] *= g;
    }
    c->hp[0] = h0, c->hp[1] = h1;
    c->ms = ms;
    c->pk = pk > 1e-9f ? pk : 0.0f;
    c->fast = dsp_absf(fast) > 1e-9f ? fast : 0.0f; /* settles on 0 instead of crawling through denormals */
    c->slow = dsp_absf(slow) > 1e-9f ? slow : 0.0f;
    c->gr = gr;
    c->mix_prev = c->mix;
    c->makeup_prev = c->makeup;
    if (c->mix <= 0.0f) /* faded out: the next time starts from rest */
        comp_reset(c);
}
