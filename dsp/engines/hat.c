/* hat.c — hi-hat and cymbal designer (see hat.h): band-limited squares and stereo noise through a high-pass and a
 * low-pass, a band of body, a drawn level envelope, the variation one asks for. */
#include "hat.h"

#define HAT_GAIN 0.5f        /* a full-level hit peaks near -6 dBFS */
#define HAT_TAIL 64          /* samples kept after the envelope's end: the filters' ring */
#define HAT_DETUNE_CT 12.0f  /* cents between the channels' partials at full width */

static const float metal_hz[HAT_METALS] = {205.3f, 304.4f, 369.6f, 522.7f, 540.0f, 800.0f};
static const float metal_phase[HAT_METALS] = {0.0f, 0.37f, 0.71f, 0.13f, 0.59f, 0.83f};

#define PT PERC_PT
#define REST(BASE, P, R) PERC_ENV_REST(BASE, P, R, 5)

const param_desc_t hat_params[HAT_P_COUNT] = {
    PARAM(HAT_P_VOLUME, "volume", "output.volume", -60.0f, 12.0f, 0.0f, PARAM_DB, "dB", 1, NULL, "engine volume"),
    PARAM(HAT_P_VELOCITY, "velocity", "amp.velocity", 0.0f, 1.0f, 0.5f, PARAM_LIN, "", 1, NULL,
          "how much the velocity sets the level (0: every hit as loud)"),
    PARAM(HAT_P_LENGTH, "length", "hat.length", 0.25f, 4.0f, 1.0f, PARAM_EXP, "x", 1, NULL,
          "stretches the level envelope: 0.5 half as long, 2 twice as long"),
    PARAM(HAT_P_OPEN_LENGTH, "open_length", "hat.open_length", 1.0f, 30.0f, 6.0f, PARAM_EXP, "x", 1, NULL,
          "how much longer the open hat rings (notes A#2 (46) and above) than the closed one (below)"),
    PARAM(HAT_P_CHOKE, "choke", "hat.choke", 0.0f, 1.0f, 1.0f, PARAM_INT, "", 0, param_onoff_labels,
          "a new hit cuts the previous one in 3 ms (the closed hat stops the open one); off, they overlap"),
    PARAM(HAT_P_METAL_LEVEL, "metal_level", "hat.metal.level", -60.0f, 12.0f, -14.0f, PARAM_DB, "dB", 1, NULL,
          "the six squares' metal against the noise: -60 off (a hat of noise only, like most recorded house hats), "
          "-12 a hint, 0 the analog machine's metal"),
    PARAM(HAT_P_METAL_TUNE, "metal_tune", "hat.metal.tune", -24.0f, 24.0f, 0.0f, PARAM_LIN, "st", 1, NULL,
          "transposition of the six squares"),
    PARAM(HAT_P_METAL_SPREAD, "metal_spread", "hat.metal.spread", 0.0f, 1.5f, 1.0f, PARAM_LIN, "", 1, NULL,
          "how far apart the squares are: 1 the analog machine's ratios, 0 all on one pitch (a buzz), more wider"),
    PARAM(HAT_P_NOISE_LEVEL, "noise_level", "hat.noise.level", -60.0f, 12.0f, 0.0f, PARAM_DB, "dB", 1, NULL,
          "level of the white noise"),
    PARAM(HAT_P_HP, "hp", "hat.hp", 20.0f, 20000.0f, 7000.0f, PARAM_EXP, "Hz", 1, NULL,
          "high-pass: 7-9 kHz the thin bright hat, 1-2 kHz one with a body, 300 Hz a dark one"),
    PARAM(HAT_P_LP, "lp", "hat.lp", 200.0f, 20000.0f, 18000.0f, PARAM_EXP, "Hz", 1, NULL,
          "low-pass: lower for a dark or a worn hat"),
    PARAM(HAT_P_BP_FREQ, "bp_freq", "hat.bp.freq", 200.0f, 12000.0f, 2500.0f, PARAM_EXP, "Hz", 1, NULL,
          "centre of the band of body, taken from the noise before the high-pass (1-4 kHz the tss of an open hat)"),
    PARAM(HAT_P_BP_Q, "bp_q", "hat.bp.q", 0.5f, 10.0f, 1.0f, PARAM_EXP, "", 1, NULL,
          "width of the band of body: 0.5-1 wide, 4 and more a ringing tone"),
    PARAM(HAT_P_BP_LEVEL, "bp_level", "hat.bp.level", -60.0f, 12.0f, -60.0f, PARAM_DB, "dB", 1, NULL,
          "level of the band of body: -60 off"),
    PARAM(HAT_P_FENV, "fenv", "hat.fenv", -4.0f, 4.0f, 0.0f, PARAM_LIN, "oct", 1, NULL,
          "both filters' opening at the hit, falling back to their settings: + brighter at the start"),
    PARAM(HAT_P_FENV_DECAY, "fenv_decay", "hat.fenv_decay", 0.002f, 0.5f, 0.02f, PARAM_EXP, "s", 1, NULL,
          "how fast the opening goes back (to a third of it)"),
    PARAM(HAT_P_WIDTH, "width", "hat.width", 0.0f, 1.0f, 0.0f, PARAM_LIN, "", 1, NULL,
          "stereo width of the hat itself: the noise decorrelated between the channels and the squares detuned "
          "between them (1: side as loud as mid); the pan places it, this makes it wide"),
    PARAM(HAT_P_VARY_LEVEL, "vary_level", "hat.vary.level", 0.0f, 1.0f, 0.0f, PARAM_LIN, "", 1, NULL,
          "a different level on every hit (up to 6 dB either way), the same at every playback"),
    PARAM(HAT_P_VARY_TONE, "vary_tone", "hat.vary.tone", 0.0f, 1.0f, 0.0f, PARAM_LIN, "", 1, NULL,
          "a different brightness on every hit (up to 0.7 octave either way)"),
    PARAM(HAT_P_VARY_DECAY, "vary_decay", "hat.vary.decay", 0.0f, 1.0f, 0.0f, PARAM_LIN, "", 1, NULL,
          "a different length on every hit (up to 35 % either way)"),
    PARAM(HAT_P_VELOCITY_TONE, "velocity_tone", "hat.velocity.tone", 0.0f, 1.0f, 0.0f, PARAM_LIN, "", 1, NULL,
          "a harder hit is brighter (up to an octave between the softest and the hardest)"),
    PARAM(HAT_P_VELOCITY_DECAY, "velocity_decay", "hat.velocity.decay", 0.0f, 1.0f, 0.0f, PARAM_LIN, "", 1, NULL,
          "a harder hit rings longer (up to twice between the softest and the hardest)"),
    PERC_ENV_COUNT(HAT_P_AMP_ENV, "amp_env", "hat.amp_env", 4.0f,
                   "number of points of the level envelope (the hit ends at its last point, read as silence)"),
    PT(HAT_P_AMP_ENV, "amp_env", "hat.amp_env", 1, 0.0f, 0.0f, 0.0f),
    PT(HAT_P_AMP_ENV, "amp_env", "hat.amp_env", 2, 0.0005f, 1.0f, 0.0f),
    PT(HAT_P_AMP_ENV, "amp_env", "hat.amp_env", 3, 0.02f, 0.12f, 0.6f),
    PT(HAT_P_AMP_ENV, "amp_env", "hat.amp_env", 4, 0.1f, 0.0f, 0.4f),
    REST(HAT_P_AMP_ENV, "amp_env", "hat.amp_env"),
};

/* ---------------- vpoly callbacks ---------------- */

static void voice_start(void *eng, int vi, int note, float vel, int hard)
{
    hat_t *e = eng;
    hat_voice_t *v = &e->v[vi];
    (void)hard;
    if (e->dirty) {
        perc_shape(&e->amp, &e->p[HAT_P_AMP_ENV], 1, &e->amp_len);
        e->dirty = 0;
    }
    if ((int)e->p[HAT_P_CHOKE])
        for (int k = 0; k < HAT_VOICES; k++)
            if (k != vi && e->v[k].on)
                e->v[k].choking = 1;
    const uint32_t h = e->hits++;
    const float vs = e->p[HAT_P_VELOCITY];
    const float vel_db = 6.0f * e->p[HAT_P_VARY_LEVEL] * perc_draw(h, 0);
    v->gain = (1.0f - vs + vs * vel * vel) * fm_db2lin(vel_db);
    v->tone = e->p[HAT_P_VELOCITY_TONE] * (vel - 0.7f) * 1.4f + 0.7f * e->p[HAT_P_VARY_TONE] * perc_draw(h, 1);
    const float len = e->p[HAT_P_LENGTH] * (note >= HAT_OPEN_NOTE ? e->p[HAT_P_OPEN_LENGTH] : 1.0f) *
                      (1.0f + e->p[HAT_P_VELOCITY_DECAY] * (vel - 0.5f) * 1.33f) *
                      (1.0f + 0.35f * e->p[HAT_P_VARY_DECAY] * perc_draw(h, 2));
    v->stretch = 1.0f / dsp_maxf(len, 0.05f);
    v->fenv = e->p[HAT_P_FENV];
    v->age = 0;
    perc_line_start(&v->amp, &e->amp);
    for (int c = 0; c < 2; c++) {
        for (int k = 0; k < HAT_METALS; k++)
            osc_reset(&v->metal[c][k], metal_phase[k]);
        v->hp[c][0] = v->hp[c][1] = v->lp[c][0] = v->lp[c][1] = 0.0f;
        svf_reset(&v->bp[c]);
    }
    v->na = dsp_seed(0x4A71u);
    v->nb = dsp_seed(0x4A72u);
    v->choke = 1.0f;
    v->choking = 0;
    v->skip = (int16_t)dsp_clampi(e->poly.onset, 0, SYNTH_BLOCK - 1);
    v->on = 1;
}

static void voice_release(void *eng, int vi) { (void)eng, (void)vi; /* one-shot */ }

static float voice_level(const void *eng, int vi)
{
    const hat_voice_t *v = &((const hat_t *)eng)->v[vi];
    return v->on ? v->amp.v * v->gain * v->choke : 0.0f;
}

static void voice_silence(void *eng, int vi)
{
    hat_voice_t *v = &((hat_t *)eng)->v[vi];
    v->on = v->choking = 0;
}

static const vpoly_ops_t hat_poly_ops = {voice_start, voice_release, voice_level, voice_silence, NULL};

/* ---------------- engine_ops ---------------- */

static void hat_init(void *st, float sample_rate)
{
    hat_t *e = st;
    e->sr = sample_rate;
    e->inv_sr = 1.0f / sample_rate;
    for (int i = 0; i < HAT_P_COUNT; i++)
        e->p[i] = hat_params[i].def;
    perc_shape(&e->amp, &e->p[HAT_P_AMP_ENV], 1, &e->amp_len);
    e->dirty = 0;
    e->hits = 0;
    e->vol_prev = fm_db2lin(e->p[HAT_P_VOLUME]);
    vpoly_init(&e->poly, HAT_VOICES, sample_rate, &hat_poly_ops, e);
    vpoly_set_one_shot(&e->poly, 1);
    for (int i = 0; i < HAT_VOICES; i++) {
        hat_voice_t *v = &e->v[i];
        for (int c = 0; c < 2; c++) {
            for (int k = 0; k < HAT_METALS; k++) {
                osc_init(&v->metal[c][k], sample_rate);
                osc_set_wave(&v->metal[c][k], OSC_PULSE);
            }
            v->hp[c][0] = v->hp[c][1] = v->lp[c][0] = v->lp[c][1] = 0.0f;
            svf_init(&v->bp[c], sample_rate);
            svf_set_mode(&v->bp[c], SVF_BP);
        }
        v->na = v->nb = 1u;
        v->stretch = 1.0f;
        v->gain = v->tone = v->fenv = 0.0f;
        v->choke = 1.0f;
        v->skip = 0;
        v->age = 0;
        perc_line_start(&v->amp, &e->amp);
        voice_silence(e, i);
    }
}

static vpoly_t *hat_poly(void *st) { return &((hat_t *)st)->poly; }

static void hat_set_param(void *st, int id, float norm)
{
    hat_t *e = st;
    if (id < 0 || id >= HAT_P_COUNT)
        return;
    e->p[id] = param_from_norm(&hat_params[id], norm);
    if (id >= HAT_P_AMP_ENV)
        e->dirty = 1;
    if (id == HAT_P_VOLUME && vpoly_active_count(&e->poly) == 0)
        e->vol_prev = fm_db2lin(e->p[HAT_P_VOLUME]);
}

static DSP_FAST_CODE void hat_render(void *st, float *L, float *R)
{
    hat_t *e = st;
    const int n = SYNTH_BLOCK;
    float xl[SYNTH_BLOCK], xr[SYNTH_BLOCK], nl[SYNTH_BLOCK], nr[SYNTH_BLOCK], m[SYNTH_BLOCK], env[SYNTH_BLOCK];
    if (e->dirty) {
        perc_shape(&e->amp, &e->p[HAT_P_AMP_ENV], 1, &e->amp_len);
        e->dirty = 0;
    }
    const float vol0 = e->vol_prev, vol1 = fm_db2lin(e->p[HAT_P_VOLUME]);
    e->vol_prev = vol1;
    const float width = e->p[HAT_P_WIDTH];
    const int metal_on = e->p[HAT_P_METAL_LEVEL] > PERC_OFF_DB, bp_on = e->p[HAT_P_BP_LEVEL] > PERC_OFF_DB;
    const float metal_g = fm_db2lin(e->p[HAT_P_METAL_LEVEL]) * (1.0f / (float)HAT_METALS);
    const float noise_g = e->p[HAT_P_NOISE_LEVEL] > PERC_OFF_DB ? fm_db2lin(e->p[HAT_P_NOISE_LEVEL]) : 0.0f;
    const float bp_g = fm_db2lin(e->p[HAT_P_BP_LEVEL]);
    const float tune = fm_exp2(e->p[HAT_P_METAL_TUNE] * (1.0f / 12.0f)), spread = e->p[HAT_P_METAL_SPREAD];
    const float choke_step = 1.0f / (PERC_CHOKE_S * e->sr);
    const float nyq = 0.45f * e->sr;
    float pl, pr;
    voice_pan(0.0f, &pl, &pr);
    (void)pr;

    for (int vi = 0; vi < HAT_VOICES; vi++) {
        if (!vpoly_active(&e->poly, vi))
            continue;
        hat_voice_t *v = &e->v[vi];
        if (!v->on) {
            vpoly_end_block(&e->poly, vi, 0);
            continue;
        }
        const int from = v->skip;
        v->skip = 0;

        /* the noise, the same in both channels at width 0 */
        perc_noise_stereo(&v->na, &v->nb, width, fm_rate_gain(e->sr), nl, nr, from, n);
        for (int i = 0; i < n; i++) {
            xl[i] = noise_g * nl[i];
            xr[i] = noise_g * nr[i];
        }
        /* the metal: six band-limited squares, detuned between the channels with the width */
        if (metal_on)
            for (int c = 0; c < 2; c++) {
                const float det = c ? fm_exp2(width * HAT_DETUNE_CT * (1.0f / 1200.0f)) : 1.0f;
                float *x = c ? xr : xl;
                for (int k = 0; k < HAT_METALS; k++) {
                    const float f = 403.0f * fm_exp2(spread * fm_log2(metal_hz[k] * (1.0f / 403.0f))) * tune * det;
                    osc_set(&v->metal[c][k], dsp_minf(f, nyq), 0.5f);
                    osc_process(&v->metal[c][k], m, n - from);
                    for (int i = from; i < n; i++)
                        x[i] += metal_g * m[i - from];
                }
            }
        /* the high-pass then the low-pass (Butterworth), opened at the hit and set every PERC_STEP samples from it,
         * so that every hit is the same; then the band of body from the noise */
        const float fall = fm_exp2(-1.5849625f * (float)PERC_STEP * e->inv_sr / e->p[HAT_P_FENV_DECAY]);
        for (int i = from; i < n;) {
            const int s8 = PERC_STEP - v->age % PERC_STEP, m8 = n - i < s8 ? n - i : s8;
            const float open = fm_exp2(v->fenv + v->tone);
            const float hp = dsp_clampf(e->p[HAT_P_HP] * open, 20.0f, nyq);
            const float lp = dsp_clampf(e->p[HAT_P_LP] * open, 20.0f, nyq);
            const svf_coef_t ch = svf_coef(fm_tan_pi(hp * e->inv_sr), 1.41421356f);
            const svf_coef_t cl = svf_coef(fm_tan_pi(lp * e->inv_sr), 1.41421356f);
            for (int c = 0; c < 2; c++) {
                float *x = (c ? xr : xl) + i, v1, v2;
                for (int k = 0; k < m8; k++) {
                    svf_tick(v->hp[c], &ch, x[k], &v1, &v2);
                    svf_tick(v->lp[c], &cl, x[k] - 1.41421356f * v1 - v2, &v1, &v2);
                    x[k] = v2;
                }
            }
            v->age += m8;
            if (v->age % PERC_STEP == 0)
                v->fenv *= fall;
            i += m8;
        }
        for (int c = 0; c < 2; c++) {
            float *x = c ? xr : xl;
            if (bp_on) {
                float *src = c ? nr : nl;
                svf_set(&v->bp[c], dsp_clampf(e->p[HAT_P_BP_FREQ] * fm_exp2(v->tone), 20.0f, nyq), e->p[HAT_P_BP_Q]);
                svf_process(&v->bp[c], src, src, n);
                for (int i = 0; i < n; i++)
                    x[i] += bp_g * noise_g * src[i];
            }
        }
        /* the level: the drawn envelope from the hit */
        for (int i = 0; i < from; i++)
            env[i] = 0.0f;
        perc_line_run(&v->amp, &e->amp, v->stretch, 1.0f, e->inv_sr, env + from, n - from);
        const float g0 = HAT_GAIN * pl * v->gain * vol0, g1 = HAT_GAIN * pl * v->gain * vol1;
        for (int i = 0; i < n; i++) {
            const float g = (g0 + (g1 - g0) * (float)(i + 1) * (1.0f / (float)SYNTH_BLOCK)) * env[i];
            xl[i] *= g;
            xr[i] *= g;
        }
        if (v->choking) {
            float g = v->choke;
            for (int i = 0; i < n; i++) {
                g = g > choke_step ? g - choke_step : 0.0f;
                xl[i] *= g;
                xr[i] *= g;
            }
            v->choke = g;
        }
        voice_out_stereo(&e->poly, vi, xl, xr, n, L, R);
        const int playing = v->amp.t * v->stretch < e->amp_len + (float)HAT_TAIL * e->inv_sr && v->choke > 0.0f;
        if (!playing)
            voice_silence(e, vi);
        vpoly_end_block(&e->poly, vi, playing);
    }
}

static const engine_stage_t hat_stages[] = {
    {"metal", "Metal", "source", "metal_", "", NULL, "metal_level", -60.0f, -12.0f},
    {"noise", "Noise", "source", "noise_level width", "", NULL, NULL, 0.0f, 0.0f},
    {"filter", "Filter", "filter", "hp lp fenv fenv_decay", "metal noise", NULL, NULL, 0.0f, 0.0f},
    {"body", "Body", "filter", "bp_", "noise", NULL, "bp_level", -60.0f, -12.0f},
    {"amp", "Amp", "amp", "amp_env_ length open_length choke velocity volume vary_ velocity_", "filter body", NULL,
     NULL, 0.0f, 0.0f},
};

const engine_ops_t hat_engine = {
    .name = "hat",
    .description = "hi-hat and cymbal designer: six band-limited squares (the analog machine's metal) and white noise "
                   "through a high-pass and a low-pass that open at the hit, a band of body, a drawn level envelope, "
                   "stereo width, closed and open on two ranges of notes, variation per hit and with the velocity "
                   "(2 voices: a hit chokes the previous one)",
    .params = hat_params,
    .param_count = HAT_P_COUNT,
    .voices = HAT_VOICES,
    .init = hat_init,
    .poly = hat_poly,
    .set_param = hat_set_param,
    .pitch_bend = NULL,
    .mod_wheel = NULL,
    .render = hat_render,
    .stages = hat_stages,
    .stage_count = (int)(sizeof hat_stages / sizeof hat_stages[0]),
};
