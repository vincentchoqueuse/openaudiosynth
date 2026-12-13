/* snare.c — snare and clap designer (see snare.h): a falling sine body and its second mode, filtered stereo noise
 * with a clap's bursts, drawn envelopes, a drive, a sampled attack, the variation one asks for. */
#include "snare.h"

#define SNARE_GAIN 0.5f /* a full-level hit peaks near -6 dBFS */
#define SNARE_TAIL 64   /* samples kept after the envelopes' end: the drive's and the filter's delay */

static const char *const drive_labels[] = {"off", "soft", "tube", "hard", "fold", NULL};
static const char *const filter_labels[] = {"lp", "bp", "hp", NULL};
static const svf_mode_t filter_modes[3] = {SVF_LP, SVF_BP, SVF_HP};

#define PT PERC_PT
#define REST(BASE, P, R) PERC_ENV_REST(BASE, P, R, 4)

const param_desc_t snare_params[SNARE_P_COUNT] = {
    PARAM(SNARE_P_VOLUME, "volume", "output.volume", -60.0f, 12.0f, 0.0f, PARAM_DB, "dB", 1, NULL, "engine volume"),
    PARAM(SNARE_P_VELOCITY, "velocity", "amp.velocity", 0.0f, 1.0f, 0.5f, PARAM_LIN, "", 1, NULL,
          "how much the velocity sets the level (0: every hit as loud)"),
    PARAM(SNARE_P_LENGTH, "length", "snare.length", 0.25f, 4.0f, 1.0f, PARAM_EXP, "x", 1, NULL,
          "stretches both envelopes: 0.5 half as long, 2 twice as long"),
    PARAM(SNARE_P_BODY_LEVEL, "body_level", "snare.body.level", -60.0f, 12.0f, -4.0f, PARAM_DB, "dB", 1, NULL,
          "level of the drum's body: -60 off (a clap, or wires only)"),
    PARAM(SNARE_P_BODY_FREQ, "body_freq", "snare.body.freq", 60.0f, 600.0f, 190.0f, PARAM_EXP, "Hz", 1, NULL,
          "pitch of the body once its drop is over: 150-200 Hz a deep snare, 250-300 a tight one"),
    PARAM(SNARE_P_BODY_PITCH, "body_pitch", "snare.body.pitch", 0.0f, 24.0f, 7.0f, PARAM_LIN, "st", 1, NULL,
          "how far above its pitch the body starts"),
    PARAM(SNARE_P_BODY_PITCH_DECAY, "body_pitch_decay", "snare.body.pitch_decay", 0.002f, 0.2f, 0.015f, PARAM_EXP,
          "s", 1, NULL, "how fast the body falls to its pitch (to a third of the drop)"),
    PARAM(SNARE_P_BODY2_LEVEL, "body2_level", "snare.body2.level", -60.0f, 12.0f, -10.0f, PARAM_DB, "dB", 1, NULL,
          "level of the drum's second mode, against the body: -60 off"),
    PARAM(SNARE_P_BODY2_RATIO, "body2_ratio", "snare.body2.ratio", 1.0f, 3.0f, 1.59f, PARAM_LIN, "", 1, NULL,
          "pitch of the second mode, as a ratio of the body's (1.59 a stretched membrane's next mode)"),
    PARAM(SNARE_P_NOISE_LEVEL, "noise_level", "snare.noise.level", -60.0f, 12.0f, 0.0f, PARAM_DB, "dB", 1, NULL,
          "level of the wires (white noise): -60 off (a tom)"),
    PARAM(SNARE_P_NOISE_FILTER, "noise_filter", "snare.noise.filter", 0.0f, 2.0f, 2.0f, PARAM_INT, "", 0,
          filter_labels, "the wires' filter: lp dark, bp a band (a clap), hp bright"),
    PARAM(SNARE_P_NOISE_CUTOFF, "noise_cutoff", "snare.noise.cutoff", 100.0f, 18000.0f, 1500.0f, PARAM_EXP, "Hz", 1,
          NULL, "where the wires' filter sits (a clap: bp near 1-1.5 kHz)"),
    PARAM(SNARE_P_NOISE_Q, "noise_q", "snare.noise.q", 0.5f, 10.0f, 0.7f, PARAM_EXP, "", 1, NULL,
          "resonance of the wires' filter"),
    PARAM(SNARE_P_NOISE_DELAY, "noise_delay", "snare.noise.delay", -0.01f, 0.02f, 0.0f, PARAM_LIN, "s", 1, NULL,
          "the wires after the body (+) or before it (-): a few ms either way gives an attack in two layers"),
    PARAM(SNARE_P_CLAP_BURSTS, "clap_bursts", "snare.clap.bursts", 1.0f, (float)SNARE_BURSTS, 1.0f, PARAM_INT, "",
          0, NULL, "how many times the noise strikes before its tail: 1 a snare, 3-4 a clap"),
    PARAM(SNARE_P_CLAP_SPACING, "clap_spacing", "snare.clap.spacing", 0.002f, 0.03f, 0.009f, PARAM_EXP, "s", 1,
          NULL, "time between two strikes of a clap"),
    PARAM(SNARE_P_CLAP_SPREAD, "clap_spread", "snare.clap.spread", 0.0f, 1.0f, 0.3f, PARAM_LIN, "", 1, NULL,
          "irregularity of the strikes (up to half the spacing either way), the same on every hit"),
    PARAM(SNARE_P_WIDTH, "width", "snare.width", 0.0f, 1.0f, 0.0f, PARAM_LIN, "", 1, NULL,
          "stereo width of the wires: the noise decorrelated between the channels (1: side as loud as mid); the "
          "body stays in the middle"),
    PARAM(SNARE_P_DRIVE_MODE, "drive_shape", "snare.drive.mode", 0.0f, 4.0f, 0.0f, PARAM_INT, "", 0, drive_labels,
          "saturation of the body and the wires: soft and tube thicken, hard squares, fold adds metal"),
    PARAM(SNARE_P_DRIVE, "drive", "snare.drive.amount", 0.0f, 36.0f, 12.0f, PARAM_LIN, "dB", 1, NULL,
          "gain into the shaper"),
    PARAM(SNARE_P_DRIVE_TONE, "drive_filter", "snare.drive.tone", 200.0f, 18000.0f, 12000.0f, PARAM_EXP, "Hz", 1,
          NULL, "low-pass after the shaper"),
    PARAM(SNARE_P_DRIVE_MIX, "drive_blend", "snare.drive.mix", 0.0f, 1.0f, 1.0f, PARAM_LIN, "", 1, NULL,
          "share of the saturated sound"),
    PARAM(SNARE_P_VARY_LEVEL, "vary_level", "snare.vary.level", 0.0f, 1.0f, 0.0f, PARAM_LIN, "", 1, NULL,
          "a different level on every hit (up to 6 dB either way), the same at every playback"),
    PARAM(SNARE_P_VARY_TONE, "vary_tone", "snare.vary.tone", 0.0f, 1.0f, 0.0f, PARAM_LIN, "", 1, NULL,
          "a different brightness of the wires on every hit (up to 0.7 octave either way)"),
    PARAM(SNARE_P_VARY_DECAY, "vary_decay", "snare.vary.decay", 0.0f, 1.0f, 0.0f, PARAM_LIN, "", 1, NULL,
          "a different length on every hit (up to 35 % either way)"),
    PARAM(SNARE_P_VELOCITY_TONE, "velocity_tone", "snare.velocity.tone", 0.0f, 1.0f, 0.0f, PARAM_LIN, "", 1, NULL,
          "a harder hit has brighter wires (up to an octave between the softest and the hardest)"),
    PARAM(SNARE_P_VELOCITY_DECAY, "velocity_decay", "snare.velocity.decay", 0.0f, 1.0f, 0.0f, PARAM_LIN, "", 1,
          NULL, "a harder hit rings longer (up to twice between the softest and the hardest)"),
    PERC_ATTACK_PARAMS(SNARE_P_ATTACK_SAMPLE, "snare"),
    PERC_ENV_COUNT(SNARE_P_BODY_ENV, "body_env", "snare.body_env", 3.0f,
                   "number of points of the body's level envelope (it ends at its last point, read as silence)"),
    PT(SNARE_P_BODY_ENV, "body_env", "snare.body_env", 1, 0.0f, 0.0f, 0.0f),
    PT(SNARE_P_BODY_ENV, "body_env", "snare.body_env", 2, 0.001f, 1.0f, 0.0f),
    PT(SNARE_P_BODY_ENV, "body_env", "snare.body_env", 3, 0.12f, 0.0f, 0.7f),
    REST(SNARE_P_BODY_ENV, "body_env", "snare.body_env"),
    PERC_ENV_COUNT(SNARE_P_NOISE_ENV, "noise_env", "snare.noise_env", 3.0f,
                   "number of points of the wires' level envelope (after a clap's strikes; it ends at its last point)"),
    PT(SNARE_P_NOISE_ENV, "noise_env", "snare.noise_env", 1, 0.0f, 0.0f, 0.0f),
    PT(SNARE_P_NOISE_ENV, "noise_env", "snare.noise_env", 2, 0.001f, 1.0f, 0.0f),
    PT(SNARE_P_NOISE_ENV, "noise_env", "snare.noise_env", 3, 0.2f, 0.0f, 0.75f),
    REST(SNARE_P_NOISE_ENV, "noise_env", "snare.noise_env"),
};

static void build_shapes(snare_t *e)
{
    perc_shape(&e->body, &e->p[SNARE_P_BODY_ENV], 1, &e->body_len);
    perc_shape(&e->noise, &e->p[SNARE_P_NOISE_ENV], 1, &e->noise_len);
    e->dirty = 0;
}

/* ---------------- vpoly callbacks ---------------- */

static void voice_start(void *eng, int vi, int note, float vel, int hard)
{
    snare_t *e = eng;
    snare_voice_t *v = &e->v[vi];
    const float *p = e->p;
    (void)note, (void)hard;
    if (e->dirty)
        build_shapes(e);
    for (int k = 0; k < SNARE_VOICES; k++) /* a new hit fades the previous one out */
        if (k != vi && e->v[k].on)
            e->v[k].choking = 1;
    const uint32_t h = e->hits++;
    const float vs = p[SNARE_P_VELOCITY];
    v->gain = (1.0f - vs + vs * vel * vel) * fm_db2lin(6.0f * p[SNARE_P_VARY_LEVEL] * perc_draw(h, 0));
    v->tone = p[SNARE_P_VELOCITY_TONE] * (vel - 0.7f) * 1.4f + 0.7f * p[SNARE_P_VARY_TONE] * perc_draw(h, 1);
    const float len = p[SNARE_P_LENGTH] * (1.0f + p[SNARE_P_VELOCITY_DECAY] * (vel - 0.5f) * 1.33f) *
                      (1.0f + 0.35f * p[SNARE_P_VARY_DECAY] * perc_draw(h, 2));
    v->stretch = 1.0f / dsp_maxf(len, 0.05f);

    const float d = p[SNARE_P_NOISE_DELAY] * e->sr;
    v->body_wait = d < 0.0f ? (int32_t)(-d + 0.5f) : 0;
    v->noise_wait = d > 0.0f ? (int32_t)(d + 0.5f) : 0;
    /* the clap's strikes: the same irregular places on every hit */
    const int bursts = dsp_clampi((int)p[SNARE_P_CLAP_BURSTS], 1, SNARE_BURSTS);
    const float sp = p[SNARE_P_CLAP_SPACING] * e->sr;
    for (int k = 0; k < bursts; k++) {
        const float j = k ? 0.5f * p[SNARE_P_CLAP_SPREAD] * perc_draw(0, 16u + (uint32_t)k) : 0.0f;
        v->burst_at[k] = (int32_t)(sp * ((float)k + j) + 0.5f);
    }
    v->tail_at = v->burst_at[bursts - 1];
    v->burst = 0.0f;
    v->burst_dec = fm_exp2(-1.0f / (0.12f * sp + 1.0f)); /* a strike falls by half in 12 % of the spacing */
    v->ns = 0;
    v->bursts_done = 0;

    v->ph = v->ph2 = 0.0f;
    v->drop = p[SNARE_P_BODY_PITCH];
    perc_line_start(&v->body, &e->body);
    perc_line_start(&v->noise, &e->noise);
    v->na = dsp_seed(0x5A7Eu);
    v->nb = dsp_seed(0x5A7Fu);
    for (int c = 0; c < 2; c++) {
        svf_reset(&v->nf[c]);
        dist_reset(&v->dist[c]);
    }
    const perc_attack_set_t as = perc_attack_settings(&p[SNARE_P_ATTACK_SAMPLE]);
    perc_attack_start(&v->att, e->kit.kit, e->kit.n, &as);
    v->choke = 1.0f;
    v->choking = 0;
    v->skip = (int16_t)dsp_clampi(e->poly.onset, 0, SYNTH_BLOCK - 1);
    v->on = 1;
}

static void voice_release(void *eng, int vi) { (void)eng, (void)vi; /* one-shot */ }

static float voice_level(const void *eng, int vi)
{
    const snare_voice_t *v = &((const snare_t *)eng)->v[vi];
    return v->on ? (v->body.v + v->noise.v + v->burst) * v->gain * v->choke : 0.0f;
}

static void voice_silence(void *eng, int vi)
{
    snare_voice_t *v = &((snare_t *)eng)->v[vi];
    v->on = v->choking = 0;
    perc_attack_stop(&v->att);
}

static const vpoly_ops_t snare_poly_ops = {voice_start, voice_release, voice_level, voice_silence, NULL};

/* ---------------- engine_ops ---------------- */

static void snare_init(void *st, float sample_rate)
{
    snare_t *e = st;
    e->sr = sample_rate;
    e->inv_sr = 1.0f / sample_rate;
    for (int i = 0; i < SNARE_P_COUNT; i++)
        e->p[i] = snare_params[i].def;
    build_shapes(e);
    e->hits = 0;
    e->vol_prev = fm_db2lin(e->p[SNARE_P_VOLUME]);
    perc_kit_set(&e->kit, NULL, 0);
    vpoly_init(&e->poly, SNARE_VOICES, sample_rate, &snare_poly_ops, e);
    vpoly_set_one_shot(&e->poly, 1);
    for (int i = 0; i < SNARE_VOICES; i++) {
        snare_voice_t *v = &e->v[i];
        for (int c = 0; c < 2; c++) {
            svf_init(&v->nf[c], sample_rate);
            dist_init(&v->dist[c], sample_rate);
        }
        perc_attack_init(&v->att, sample_rate);
        perc_line_start(&v->body, &e->body);
        perc_line_start(&v->noise, &e->noise);
        v->ph = v->ph2 = v->drop = v->burst = v->burst_dec = v->gain = v->tone = 0.0f;
        v->stretch = v->choke = 1.0f;
        v->na = v->nb = 1u;
        v->body_wait = v->noise_wait = v->ns = v->tail_at = 0;
        v->bursts_done = v->skip = 0;
        voice_silence(e, i);
    }
}

static vpoly_t *snare_poly(void *st) { return &((snare_t *)st)->poly; }

static void snare_set_param(void *st, int id, float norm)
{
    snare_t *e = st;
    if (id < 0 || id >= SNARE_P_COUNT)
        return;
    e->p[id] = param_from_norm(&snare_params[id], norm);
    if (id >= SNARE_P_BODY_ENV)
        e->dirty = 1;
    if (id == SNARE_P_VOLUME && vpoly_active_count(&e->poly) == 0)
        e->vol_prev = fm_db2lin(e->p[SNARE_P_VOLUME]);
}

static void snare_kit(void *st, const uint8_t *kit, size_t bytes)
{
    snare_t *e = st;
    for (int i = 0; i < SNARE_VOICES; i++) /* none reads the previous kit after this */
        perc_attack_stop(&e->v[i].att);
    perc_kit_set(&e->kit, kit, bytes);
}

/* the body of one block into x (mono), from `from`, after its wait */
static void body_block(snare_t *e, snare_voice_t *v, float *x, int from, int n)
{
    const float *p = e->p;
    float env[SYNTH_BLOCK];
    int i = from;
    for (; i < n && v->body_wait > 0; i++, v->body_wait--)
        x[i] = 0.0f;
    if (i >= n)
        return;
    perc_line_run(&v->body, &e->body, v->stretch, fm_db2lin(p[SNARE_P_BODY_LEVEL]), e->inv_sr, env + i, n - i);
    const float base = p[SNARE_P_BODY_FREQ] * e->inv_sr, ratio = p[SNARE_P_BODY2_RATIO];
    const float g2 = p[SNARE_P_BODY2_LEVEL] > PERC_OFF_DB ? fm_db2lin(p[SNARE_P_BODY2_LEVEL]) : 0.0f;
    const float fall = fm_exp2(-1.5849625f * e->inv_sr / p[SNARE_P_BODY_PITCH_DECAY]);
    for (; i < n; i++) {
        const float dt = dsp_minf(base * fm_exp2(v->drop * (1.0f / 12.0f)), 0.45f);
        v->drop *= fall;
        v->ph += dt;
        v->ph -= (float)(int)v->ph;
        v->ph2 += dsp_minf(dt * ratio, 0.45f);
        v->ph2 -= (float)(int)v->ph2;
        x[i] = env[i] * (fm_sin(v->ph) + g2 * fm_sin(v->ph2));
    }
}

/* the level of the wires over one block into g, from `from`: the wait, the clap's strikes, then the drawn tail */
static void noise_env_block(snare_t *e, snare_voice_t *v, float *g, int from, int n)
{
    int i = from;
    for (; i < n && v->noise_wait > 0; i++, v->noise_wait--)
        g[i] = 0.0f;
    const int last = v->tail_at;
    for (; i < n && v->ns < last; i++, v->ns++) {
        if (v->ns == v->burst_at[v->bursts_done]) {
            v->burst = 1.0f;
            v->bursts_done++;
        }
        g[i] = v->burst;
        v->burst *= v->burst_dec;
    }
    if (i < n) {
        v->burst = 0.0f;
        perc_line_run(&v->noise, &e->noise, v->stretch, 1.0f, e->inv_sr, g + i, n - i);
    }
}

static DSP_FAST_CODE void snare_render(void *st, float *L, float *R)
{
    snare_t *e = st;
    const float *p = e->p;
    const int n = SYNTH_BLOCK;
    float xl[SYNTH_BLOCK], xr[SYNTH_BLOCK], body[SYNTH_BLOCK], g[SYNTH_BLOCK];
    if (e->dirty)
        build_shapes(e);
    const float vol0 = e->vol_prev, vol1 = fm_db2lin(p[SNARE_P_VOLUME]);
    e->vol_prev = vol1;
    const int body_on = p[SNARE_P_BODY_LEVEL] > PERC_OFF_DB, noise_on = p[SNARE_P_NOISE_LEVEL] > PERC_OFF_DB;
    const float noise_g = fm_db2lin(p[SNARE_P_NOISE_LEVEL]);
    const int drive_mode = (int)p[SNARE_P_DRIVE_MODE];
    const svf_mode_t fmode = filter_modes[dsp_clampi((int)p[SNARE_P_NOISE_FILTER], 0, 2)];
    const float choke_step = 1.0f / (PERC_CHOKE_S * e->sr);
    float pl, pr;
    voice_pan(0.0f, &pl, &pr);
    (void)pr;

    for (int vi = 0; vi < SNARE_VOICES; vi++) {
        if (!vpoly_active(&e->poly, vi))
            continue;
        snare_voice_t *v = &e->v[vi];
        if (!v->on) {
            vpoly_end_block(&e->poly, vi, 0);
            continue;
        }
        const int from = v->skip;
        v->skip = 0;

        /* the wires: stereo noise through their filter, under the strikes and the tail */
        if (noise_on) {
            perc_noise_stereo(&v->na, &v->nb, p[SNARE_P_WIDTH], fm_rate_gain(e->sr), xl, xr, from, n);
            const float fc = dsp_clampf(p[SNARE_P_NOISE_CUTOFF] * fm_exp2(v->tone), 20.0f, 0.45f * e->sr);
            for (int c = 0; c < 2; c++) {
                svf_set_mode(&v->nf[c], fmode);
                svf_set(&v->nf[c], fc, p[SNARE_P_NOISE_Q]);
                svf_process(&v->nf[c], c ? xr : xl, c ? xr : xl, n);
            }
            for (int i = 0; i < from; i++)
                g[i] = 0.0f;
            noise_env_block(e, v, g, from, n);
            for (int i = 0; i < n; i++) {
                xl[i] *= noise_g * g[i];
                xr[i] *= noise_g * g[i];
            }
        } else {
            for (int i = 0; i < n; i++)
                xl[i] = xr[i] = 0.0f;
        }
        /* the body, in the middle */
        if (body_on) {
            for (int i = 0; i < from; i++)
                body[i] = 0.0f;
            body_block(e, v, body, from, n);
            for (int i = 0; i < n; i++) {
                xl[i] += body[i];
                xr[i] += body[i];
            }
        }
        if (perc_attack_active(&v->att)) {
            const perc_attack_set_t as = perc_attack_settings(&p[SNARE_P_ATTACK_SAMPLE]);
            for (int i = 0; i < n; i++)
                body[i] = 0.0f;
            perc_attack_add(&v->att, &as, e->sr, body, from, n);
            for (int i = 0; i < n; i++) {
                xl[i] += body[i];
                xr[i] += body[i];
            }
        }
        if (drive_mode != DIST_OFF)
            for (int c = 0; c < 2; c++) {
                dist_set(&v->dist[c], (dist_mode_t)drive_mode, p[SNARE_P_DRIVE], p[SNARE_P_DRIVE_TONE],
                         p[SNARE_P_DRIVE_MIX]);
                dist_process(&v->dist[c], c ? xr : xl, c ? xr : xl, n);
            }
        const float g0 = SNARE_GAIN * pl * v->gain * vol0, g1 = SNARE_GAIN * pl * v->gain * vol1;
        for (int i = 0; i < n; i++) {
            const float a = g0 + (g1 - g0) * (float)(i + 1) * (1.0f / (float)SYNTH_BLOCK);
            xl[i] *= a;
            xr[i] *= a;
        }
        if (v->choking) {
            float c = v->choke;
            for (int i = 0; i < n; i++) {
                c = c > choke_step ? c - choke_step : 0.0f;
                xl[i] *= c;
                xr[i] *= c;
            }
            v->choke = c;
        }
        voice_out_stereo(&e->poly, vi, xl, xr, n, L, R);

        const float tail = (float)SNARE_TAIL * e->inv_sr;
        const int body_left = body_on && (v->body_wait > 0 || v->body.t * v->stretch < e->body_len + tail);
        const int noise_left =
            noise_on && (v->noise_wait > 0 || v->ns < v->tail_at || v->noise.t * v->stretch < e->noise_len + tail);
        const int playing = (body_left || noise_left || perc_attack_active(&v->att)) && v->choke > 0.0f;
        if (!playing)
            voice_silence(e, vi);
        vpoly_end_block(&e->poly, vi, playing);
    }
}

static const engine_stage_t snare_stages[] = {
    {"body", "Body", "source", "body_ body2_", "", NULL, "body_level", -60.0f, -4.0f},
    {"noise", "Wires", "source", "noise_ width", "", NULL, "noise_level", -60.0f, 0.0f},
    {"clap", "Clap", "mod", "clap_", "", "noise", NULL, 0.0f, 0.0f},
    {"attack", "Attack", "source", "attack_", "", NULL, "attack_sample", 0.0f, 1.0f},
    {"drive", "Drive", "filter", "drive drive_", "body noise attack", NULL, "drive_shape", 0.0f, 1.0f},
    {"amp", "Amp", "amp", "length velocity volume vary_ velocity_", "drive", NULL, NULL, 0.0f, 0.0f},
};

const engine_ops_t snare_engine = {
    .name = "snare",
    .description = "snare and clap designer: a sine body whose pitch falls at the hit and a second mode of the drum, "
                   "the wires' white noise through a low-, band- or high-pass, each under a drawn level envelope, the "
                   "wires before or after the body, a clap's strikes before its tail, stereo width, a drive, an "
                   "attack from a sample of the part's kit, variation per hit and with the velocity (2 voices: a hit "
                   "fades the previous one out)",
    .params = snare_params,
    .param_count = SNARE_P_COUNT,
    .voices = SNARE_VOICES,
    .init = snare_init,
    .poly = snare_poly,
    .set_param = snare_set_param,
    .pitch_bend = NULL,
    .mod_wheel = NULL,
    .render = snare_render,
    .kit = snare_kit,
    .stages = snare_stages,
    .stage_count = (int)(sizeof snare_stages / sizeof snare_stages[0]),
};
