/* tape.c — worn tape machine (see tape.h). The delay is computed once per block and interpolated per sample. Wow is
 * a sine at its rate (the rate itself wandering a little) plus a random drift that moves from one random point to
 * the next every half period along a half cosine, so the pitch never repeats; flutter a sine near 7 Hz; a sag is a
 * drag of the tape: for 0.12 to 0.3 s the delay grows (the pitch dips, as a half sine), then the extra delay leaks
 * away over half a second (the pitch comes back, a little sharp). Depths: full wow about 2 % at its peaks, flutter 0.15 %. */
#include "tape.h"
#include "../core/fastmath.h"

#define FLUTTER_HZ 7.3f
#define WOW_PITCH 0.03f       /* sine and drift depth at wow = 1, about 2 % at the peaks (the setting's square: the low half stays fine) */
#define FLUTTER_PITCH 0.0015f /* at flutter = 1 */
#define SAG_PITCH 0.04f       /* deepest dip of a sag (about 70 cents) */
#define SAG_PER_S 1.0f        /* sags a second at sag = 1 */
#define SAG_LEAK_S 0.5f       /* time the extra delay of a sag takes to leak away */
#define TWO_PI 6.2831853f

void tape_reset(tape_t *t)
{
    for (int c = 0; c < 2; c++) {
        for (int i = 0; i < TAPE_LEN; i++)
            t->buf[c][i] = 0.0f;
        t->lp[c] = 0.0f;
    }
    t->w = 0;
    t->wow_ph = t->flutter_ph = t->drift = 0.0f;
    t->rw_ph = t->rw_from = t->rw_to = 0.0f;
    t->sag_t = t->sag_len = t->sag_q = t->sag_off = 0.0f;
    t->d_prev = -1.0f;
    t->rng = dsp_seed(0x7A9Eu);
}

void tape_init(tape_t *t, float sr, float *mem)
{
    t->buf[0] = mem;
    t->buf[1] = mem + TAPE_LEN;
    t->sr = sr;
    t->inv_sr = 1.0f / sr;
    t->mix = 0.0f;
    tape_set(t, 0, 0.3f, 0.2f, 0.3f, 0.15f, 9000.0f, 0.55f, 0.0f);
    t->mix_prev = 0.0f;
    tape_reset(t);
}

void tape_set(tape_t *t, int on, float wow, float flutter, float drive, float hiss, float tone_hz, float rate_hz, float sag)
{
    t->mix = on ? 1.0f : 0.0f;
    t->rate = dsp_clampf(rate_hz, 0.1f, 4.0f);
    /* depth of the delay modulation, in samples, for the wanted pitch deviation: A = dev * sr / (2 pi f); the wow
     * held within the line (at 96 kHz its slowest, deepest settings are a little shallower) */
    wow = dsp_clampf(wow, 0.0f, 1.0f);
    t->wow = dsp_minf(wow * wow * WOW_PITCH * t->sr * (1.0f / TWO_PI) / t->rate, 0.3f * (float)TAPE_LEN);
    t->flutter = dsp_clampf(flutter, 0.0f, 1.0f) * FLUTTER_PITCH * t->sr * (1.0f / (TWO_PI * FLUTTER_HZ));
    t->sag = dsp_clampf(sag, 0.0f, 1.0f);
    /* drive: 0 .. 18 dB into the tanh, the output brought back to the level of the input */
    t->gain = fm_db2lin(18.0f * dsp_clampf(drive, 0.0f, 1.0f));
    t->norm = 0.25f / fm_tanh(0.25f * t->gain); /* a peak of 0.25 (a usual mix) comes out at 0.25 whatever the drive */
    t->hiss = 0.004f * dsp_clampf(hiss, 0.0f, 1.0f) * dsp_clampf(hiss, 0.0f, 1.0f); /* -48 dBFS at most */
    const float w = TWO_PI * dsp_clampf(tone_hz, 200.0f, 0.45f * t->sr) * t->inv_sr;
    t->lp_k = w / (1.0f + w);
}

/* the transport's delay for this block (samples), from the wow, the flutter and the sags */
static float transport(tape_t *t, float dt)
{
    /* wow: the sine, its rate wandering by a quarter, and the random drift (a new point every half period) */
    t->drift += (dsp_rand_bipolar(&t->rng) - t->drift) * 0.02f;
    t->wow_ph = fm_frac(t->wow_ph + t->rate * (1.0f + 0.25f * t->drift) * dt);
    t->rw_ph += 2.0f * t->rate * dt;
    if (t->rw_ph >= 1.0f) {
        t->rw_ph = dsp_minf(t->rw_ph - 1.0f, 0.999f);
        t->rw_from = t->rw_to;
        t->rw_to = dsp_rand_bipolar(&t->rng);
    }
    const float rw = t->rw_from + (t->rw_to - t->rw_from) * 0.5f * (1.0f - fm_sin(0.5f * t->rw_ph + 0.25f));
    t->flutter_ph = fm_frac(t->flutter_ph + FLUTTER_HZ * dt);
    /* sags: one starts now and then; while it lasts the delay grows (the pitch dips), then it leaks away */
    if (t->sag_len <= 0.0f && t->sag > 0.0f && dsp_rand_unipolar(&t->rng) < SAG_PER_S * t->sag * dt) {
        t->sag_t = 0.0f;
        t->sag_len = 0.12f + 0.18f * dsp_rand_unipolar(&t->rng);
        t->sag_q = SAG_PITCH * t->sag * (0.5f + 0.5f * dsp_rand_unipolar(&t->rng));
    }
    if (t->sag_len > 0.0f) {
        t->sag_off += t->sag_q * fm_sin(0.5f * t->sag_t / t->sag_len) * dt * t->sr;
        t->sag_t += dt;
        if (t->sag_t >= t->sag_len)
            t->sag_len = 0.0f;
    }
    t->sag_off -= t->sag_off * dt * (1.0f / SAG_LEAK_S);
    const float base = 4.0f + 1.2f * t->wow + t->flutter; /* room for the wow and flutter to swing down */
    return dsp_clampf(base + t->wow * 0.6f * (fm_sin(t->wow_ph) + rw) + t->flutter * fm_sin(t->flutter_ph) + t->sag_off,
                      2.0f, (float)(TAPE_LEN - 4));
}

DSP_FAST_CODE void tape_process(tape_t *t, float *L, float *R, int n)
{
    const float m0 = t->mix_prev, m1 = t->mix;
    if (m0 <= 0.0f && m1 <= 0.0f)
        return;
    if (m0 <= 0.0f) /* starting from off: an empty transport, nothing stale read during the fade in */
        tape_reset(t);
    t->mix_prev = m1;
    const float d1 = transport(t, (float)n * t->inv_sr);
    float d = t->d_prev < 0.0f ? d1 : t->d_prev;
    const float inv_n = 1.0f / (float)n, dd = (d1 - d) * inv_n, dm = (m1 - m0) * inv_n;
    t->d_prev = d1;
    float m = m0;
    const float g = t->gain, norm = t->norm, k = t->lp_k, hiss = t->hiss;
    float *ch[2] = {L, R};
    for (int i = 0; i < n; i++) {
        d += dd;
        m += dm;
        const int di = (int)d;
        const float fr = d - (float)di;
        const int r0 = (t->w - di) & (TAPE_LEN - 1), r1 = (r0 - 1) & (TAPE_LEN - 1);
        for (int c = 0; c < 2; c++) {
            const float x = ch[c][i];
            t->buf[c][t->w] = x;
            float y = t->buf[c][r0] + (t->buf[c][r1] - t->buf[c][r0]) * fr;
            y = fm_tanh(y * g) * norm;
            t->lp[c] += (y - t->lp[c]) * k;
            y = t->lp[c] + hiss * dsp_rand_bipolar(&t->rng);
            ch[c][i] = x + (y - x) * m;
        }
        t->w = (t->w + 1) & (TAPE_LEN - 1);
    }
}
