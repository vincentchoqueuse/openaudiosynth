/* perc.c — what the one-shot percussion engines share (see perc.h): drawn envelopes, the reading of an envelope
 * every PERC_STEP samples, an attack read from a sample of the part's kit. */
#include "perc.h"

void perc_shape(mseg_shape_t *s, const float *p, int ends, float *len)
{
    s->count = dsp_clampi((int)p[0], 2, PERC_ENV_POINTS);
    s->mode = MSEG_ONESHOT;
    s->sustain = s->loop_start = s->loop_end = -1;
    for (int i = 0; i < MSEG_POINTS; i++) {
        const int k = i < PERC_ENV_POINTS ? i : PERC_ENV_POINTS - 1;
        s->time[i] = p[1 + k * PERC_PT_COUNT + PERC_PT_TIME];
        s->level[i] = p[1 + k * PERC_PT_COUNT + PERC_PT_LEVEL];
        s->curve[i] = p[1 + k * PERC_PT_COUNT + PERC_PT_CURVE];
    }
    if (ends)
        s->level[s->count - 1] = 0.0f;
    if (len)
        *len = mseg_length(s);
}

void perc_line_start(perc_line_t *l, const mseg_shape_t *s)
{
    l->t = 0.0f;
    l->v = mseg_at(s, 0.0f);
    l->dv = 0.0f;
    l->left = 0;
}

void perc_line_run(perc_line_t *l, const mseg_shape_t *s, float stretch, float gain, float inv_sr, float *out, int n)
{
    float v = l->v;
    for (int i = 0; i < n;) {
        if (l->left == 0) {
            l->t += (float)PERC_STEP * inv_sr;
            l->dv = (mseg_at(s, l->t * stretch) - v) * (1.0f / (float)PERC_STEP);
            l->left = PERC_STEP;
        }
        const int m = n - i < l->left ? n - i : l->left;
        const float dv = l->dv;
        for (int k = 0; k < m; k++) {
            out[i + k] = v * gain;
            v += dv;
        }
        l->left = (int16_t)(l->left - m);
        i += m;
    }
    l->v = v;
}

void perc_attack_init(perc_attack_t *a, float sample_rate)
{
    splay_init(&a->play);
    svf_init(&a->hp, sample_rate);
    svf_init(&a->lp, sample_rate);
    svf_set_mode(&a->hp, SVF_HP);
    svf_set_mode(&a->lp, SVF_LP);
}

void perc_attack_start(perc_attack_t *a, const uint8_t *kit, int kit_n, const perc_attack_set_t *s)
{
    splay_init(&a->play);
    svf_reset(&a->hp);
    svf_reset(&a->lp);
    const int k = (int)s->sample - 1;
    if (!kit || k < 0 || k >= kit_n)
        return;
    kit_entry_t en;
    kit_entry(kit, k, &en);
    if (en.frames == 0)
        return;
    const float end = dsp_minf(1.0f, s->start + s->length * (float)KIT_RATE / (float)en.frames);
    splay_start(&a->play, kit_samples(kit, &en), (int32_t)en.frames, s->start, end, 0, 0);
}

void perc_attack_add(perc_attack_t *a, const perc_attack_set_t *s, float sample_rate, float *x, int from, int n)
{
    float c[SYNTH_BLOCK];
    for (int i = 0; i < from; i++)
        c[i] = 0.0f;
    const float rate = (float)KIT_RATE / sample_rate * fm_exp2(s->pitch * (1.0f / 12.0f));
    splay_process(&a->play, c + from, n - from, rate, rate);
    if (s->hp > 21.0f) {
        svf_set(&a->hp, dsp_minf(s->hp, 0.45f * sample_rate), 0.707f);
        svf_process(&a->hp, c, c, n);
    }
    if (s->lp < 19900.0f) {
        svf_set(&a->lp, dsp_minf(s->lp, 0.45f * sample_rate), 0.707f);
        svf_process(&a->lp, c, c, n);
    }
    const float g = fm_db2lin(s->level);
    for (int i = 0; i < n; i++)
        x[i] += g * c[i];
}
