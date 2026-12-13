/* kick.c — kick drum designer (see kick.h): a sine body under two drawn envelopes (pitch, level), a click, a noise
 * layer, a sampled attack, a drive. The envelopes are read at their exact time every KICK_STEP samples and joined by
 * lines in between. */
#include "kick.h"

#define KICK_GAIN 0.71f      /* a full-level body peaks at -6 dBFS once panned to the centre */
#define KICK_STEP 8          /* samples between two readings of the envelopes */
#define KICK_CHOKE_S 0.003f  /* fade of the previous hit when a new one starts */
#define KICK_SILENT 1e-4f
#define KICK_CLICK_Q 0.8f
#define KICK_TAIL 64         /* samples kept after the level envelope's end: the drive's delay */

static const char *const pitch_mode_labels[] = {"fixed", "key", NULL};
static const char *const click_labels[] = {"off", "noise", "impulse", NULL};
static const char *const drive_labels[] = {"off", "soft", "tube", "hard", "fold", NULL};
static const char *const noise_filter_labels[] = {"lp", "bp", "hp", NULL};
static const svf_mode_t noise_modes[3] = {SVF_LP, SVF_BP, SVF_HP};

#define PT(BASE, P, R, I, t, l, c)                                                                                   \
    PARAM(KICK_ENV(BASE, I - 1, KICK_PT_TIME), P "_t" #I, R ".point" #I ".time", 0.0f, 4.0f, t, PARAM_LIN, "s", 0,   \
          NULL, "time to reach point " #I " from the previous one (before the length setting)"),                     \
    PARAM(KICK_ENV(BASE, I - 1, KICK_PT_LEVEL), P "_l" #I, R ".point" #I ".level", 0.0f, 1.0f, l, PARAM_LIN, "", 0,  \
          NULL, "level of point " #I),                                                                               \
    PARAM(KICK_ENV(BASE, I - 1, KICK_PT_CURVE), P "_c" #I, R ".point" #I ".curve", -1.0f, 1.0f, c, PARAM_LIN, "", 0, \
          NULL, "curve of the segment ending at point " #I " (0 straight, + fast start, - slow start)")
#define ENV_REST(BASE, P, R)                                                                                         \
    PT(BASE, P, R, 4, 0.1f, 0.0f, 0.0f), PT(BASE, P, R, 5, 0.1f, 0.0f, 0.0f), PT(BASE, P, R, 6, 0.1f, 0.0f, 0.0f),   \
    PT(BASE, P, R, 7, 0.1f, 0.0f, 0.0f), PT(BASE, P, R, 8, 0.1f, 0.0f, 0.0f)

const param_desc_t kick_params[KICK_P_COUNT] = {
    PARAM(KICK_P_VOLUME, "volume", "output.volume", -60.0f, 12.0f, 0.0f, PARAM_DB, "dB", 1, NULL, "engine volume"),
    PARAM(KICK_P_VELOCITY, "velocity", "amp.velocity", 0.0f, 1.0f, 0.3f, PARAM_LIN, "", 1, NULL,
          "how much the velocity sets the level (0: every hit as loud)"),
    PARAM(KICK_P_PITCH_MODE, "pitch_mode", "kick.pitch_mode", 0.0f, 1.0f, 0.0f, PARAM_INT, "", 0, pitch_mode_labels,
          "fixed: the body ends on `freq` whatever the key; key: it ends on the note played (a kick tuned to the song)"),
    PARAM(KICK_P_FREQ, "freq", "kick.freq", 20.0f, 200.0f, 48.0f, PARAM_EXP, "Hz", 1, NULL,
          "the frequency the body falls to, in the fixed mode (40-50 Hz deep, 55-65 Hz punchy)"),
    PARAM(KICK_P_TUNE, "tune", "kick.tune", -24.0f, 24.0f, 0.0f, PARAM_LIN, "st", 1, NULL,
          "transposition of the body, in both pitch modes"),
    PARAM(KICK_P_PITCH_RANGE, "pitch_range", "kick.pitch_range", 0.0f, 96.0f, 36.0f, PARAM_LIN, "st", 1, NULL,
          "how far above its final pitch the body starts: the pitch envelope's full height (24 soft, 36-48 a "
          "punchy sweep, 60 and more a laser)"),
    PARAM(KICK_P_PHASE, "phase", "kick.phase", 0.0f, 1.0f, 0.0f, PARAM_LIN, "", 0, NULL,
          "where in its cycle the body starts, the same on every hit: 0 from zero going up (the softest start), "
          "0.25 from its top (a hard edge), 0.5 from zero going down"),
    PARAM(KICK_P_LENGTH, "length", "kick.length", 0.25f, 4.0f, 1.0f, PARAM_EXP, "x", 1, NULL,
          "stretches both envelopes: 0.5 half as long and tight, 2 twice as long"),
    PARAM(KICK_P_CLICK_TYPE, "click_type", "kick.click.type", 0.0f, 2.0f, 1.0f, PARAM_INT, "", 0, click_labels,
          "the attack layer: a short band of noise (a beater on a skin) or a filtered impulse (a tick); the same on every hit"),
    PARAM(KICK_P_CLICK_LEVEL, "click_level", "kick.click.level", 0.0f, 1.0f, 0.25f, PARAM_LIN, "", 1, NULL,
          "level of the click against the body"),
    PARAM(KICK_P_CLICK_TONE, "click_tone", "kick.click.tone", 200.0f, 12000.0f, 3000.0f, PARAM_EXP, "Hz", 1, NULL,
          "where the click sits: the centre of the noise band, or the impulse's low-pass"),
    PARAM(KICK_P_CLICK_DECAY, "click_decay", "kick.click.decay", 0.001f, 0.2f, 0.012f, PARAM_EXP, "s", 1, NULL,
          "length of the click (to -60 dB): 3 ms a tick, 15 ms a beater, 80 ms a breath of noise"),
    PARAM(KICK_P_DRIVE_MODE, "drive_shape", "kick.drive.mode", 0.0f, 4.0f, 0.0f, PARAM_INT, "", 0, drive_labels,
          "saturation of the body (the click stays clean): soft and tube thicken it, hard squares it, fold adds "
          "metallic harmonics"),
    PARAM(KICK_P_DRIVE, "drive", "kick.drive.amount", 0.0f, 36.0f, 12.0f, PARAM_LIN, "dB", 1, NULL,
          "gain into the shaper"),
    PARAM(KICK_P_DRIVE_TONE, "drive_filter", "kick.drive.tone", 200.0f, 18000.0f, 8000.0f, PARAM_EXP, "Hz", 1, NULL,
          "low-pass after the shaper"),
    PARAM(KICK_P_DRIVE_MIX, "drive_blend", "kick.drive.mix", 0.0f, 1.0f, 1.0f, PARAM_LIN, "", 1, NULL,
          "share of the saturated body"),
    /* the pitch envelope: 1 = pitch_range above the final pitch, 0 = the final pitch */
    PARAM(KICK_P_PITCH_ENV, "pitch_env_points", "kick.pitch_env.points", 2.0f, (float)KICK_ENV_POINTS, 3.0f, PARAM_INT,
          "", 0, NULL, "number of points of the pitch envelope (1 = pitch_range above the final pitch, 0 = the final pitch)"),
    PT(KICK_P_PITCH_ENV, "pitch_env", "kick.pitch_env", 1, 0.0f, 1.0f, 0.0f),
    PT(KICK_P_PITCH_ENV, "pitch_env", "kick.pitch_env", 2, 0.035f, 0.2f, 0.6f),
    PT(KICK_P_PITCH_ENV, "pitch_env", "kick.pitch_env", 3, 0.2f, 0.0f, 0.5f),
    ENV_REST(KICK_P_PITCH_ENV, "pitch_env", "kick.pitch_env"),
    /* the level envelope: its last point is silence */
    PARAM(KICK_P_AMP_ENV, "amp_env_points", "kick.amp_env.points", 2.0f, (float)KICK_ENV_POINTS, 3.0f, PARAM_INT, "",
          0, NULL, "number of points of the level envelope (the hit ends at its last point, read as silence)"),
    PT(KICK_P_AMP_ENV, "amp_env", "kick.amp_env", 1, 0.0f, 1.0f, 0.0f),
    PT(KICK_P_AMP_ENV, "amp_env", "kick.amp_env", 2, 0.12f, 0.75f, 0.0f),
    PT(KICK_P_AMP_ENV, "amp_env", "kick.amp_env", 3, 0.33f, 0.0f, 0.5f),
    ENV_REST(KICK_P_AMP_ENV, "amp_env", "kick.amp_env"),
    /* the noise layer: what is heard as filtered noise over the sine, all through the body */
    PARAM(KICK_P_NOISE_LEVEL, "noise_level", "kick.noise.level", -60.0f, 12.0f, -60.0f, PARAM_DB, "dB", 1, NULL,
          "level of the noise layer (0 dB: white noise at the body's full level, before its filter): -60 off; through "
          "a wide band at 1.5 kHz, -10 dB sits about 37 dB under the body from 40 to 150 ms, 0 dB about 27, +10 about 17 "
          "(recorded house kicks: 20 to 45 dB under)"),
    PARAM(KICK_P_NOISE_FILTER, "noise_filter", "kick.noise.filter", 0.0f, 2.0f, 1.0f, PARAM_INT, "", 0,
          noise_filter_labels, "the noise's filter: low-pass, band-pass (a band around the cutoff) or high-pass"),
    PARAM(KICK_P_NOISE_CUTOFF, "noise_cutoff", "kick.noise.cutoff", 100.0f, 16000.0f, 1500.0f, PARAM_EXP, "Hz", 1,
          NULL, "where the noise sits (500 Hz - 3 kHz the body's grit, higher an airy top)"),
    PARAM(KICK_P_NOISE_Q, "noise_q", "kick.noise.q", 0.5f, 10.0f, 0.7f, PARAM_EXP, "", 1, NULL,
          "resonance of the noise's filter: 0.5-1 a wide band, 4 and more a ringing tone"),
    PARAM(KICK_P_NOISE_FOLLOW, "noise_follow", "kick.noise.follow", 0.0f, 1.0f, 0.0f, PARAM_LIN, "", 1, NULL,
          "how much of the body's level envelope the noise follows: 0 its own envelope (noise_env), 1 the body's"),
    PARAM(KICK_P_NOISE_FENV, "noise_fenv", "kick.noise.fenv", -4.0f, 4.0f, 0.0f, PARAM_LIN, "oct", 1, NULL,
          "the filter's opening at the hit, falling back to the cutoff: + brighter at the start, - darker"),
    PARAM(KICK_P_NOISE_FENV_DECAY, "noise_fenv_decay", "kick.noise.fenv_decay", 0.002f, 0.5f, 0.03f, PARAM_EXP, "s",
          1, NULL, "how fast the filter's opening goes back to the cutoff (to a third of it)"),
    PARAM(KICK_P_NOISE_ENV, "noise_env_points", "kick.noise_env.points", 2.0f, (float)KICK_ENV_POINTS, 3.0f,
          PARAM_INT, "", 0, NULL, "number of points of the noise's own envelope (its last point is silence)"),
    PT(KICK_P_NOISE_ENV, "noise_env", "kick.noise_env", 1, 0.0f, 1.0f, 0.0f),
    PT(KICK_P_NOISE_ENV, "noise_env", "kick.noise_env", 2, 0.03f, 0.32f, 0.5f),
    PT(KICK_P_NOISE_ENV, "noise_env", "kick.noise_env", 3, 0.22f, 0.0f, 0.5f),
    ENV_REST(KICK_P_NOISE_ENV, "noise_env", "kick.noise_env"),
    PARAM(KICK_P_BODY_DELAY, "body_delay", "kick.body.delay", 0.0f, 0.04f, 0.0f, PARAM_LIN, "s", 0, NULL,
          "the body (its sine and both its envelopes) starts this late behind the click, the noise and the attack: "
          "20-30 ms an attack heard before the boom"),
    /* the sampled attack: a short sound of the part's kit, read at the hit */
    PARAM(KICK_P_ATTACK_SAMPLE, "attack_sample", "kick.attack.sample", 0.0f, (float)KIT_MAX, 0.0f, PARAM_INT, "", 0,
          NULL, "which sample of the part's kit is the attack, 1..: 0 none"),
    PARAM(KICK_P_ATTACK_LEVEL, "attack_level", "kick.attack.level", -60.0f, 12.0f, 0.0f, PARAM_DB, "dB", 1, NULL,
          "level of the attack sample against the body"),
    PARAM(KICK_P_ATTACK_START, "attack_start", "kick.attack.start", 0.0f, 1.0f, 0.0f, PARAM_LIN, "", 0, NULL,
          "where in the sample the attack starts (a fraction of it)"),
    PARAM(KICK_P_ATTACK_LENGTH, "attack_length", "kick.attack.length", 0.002f, 2.0f, 0.1f, PARAM_EXP, "s", 0, NULL,
          "how much of the sample is read (it fades out over its last frames)"),
    PARAM(KICK_P_ATTACK_PITCH, "attack_pitch", "kick.attack.pitch", -24.0f, 24.0f, 0.0f, PARAM_LIN, "st", 0, NULL,
          "transposition of the attack (faster and shorter up)"),
    PARAM(KICK_P_ATTACK_HP, "attack_hp", "kick.attack.hp", 20.0f, 16000.0f, 20.0f, PARAM_EXP, "Hz", 1, NULL,
          "high-pass on the attack: keep its low end out of the body (20 Hz off)"),
    PARAM(KICK_P_ATTACK_LP, "attack_lp", "kick.attack.lp", 200.0f, 20000.0f, 20000.0f, PARAM_EXP, "Hz", 1, NULL,
          "low-pass on the attack (20 kHz off)"),
    /* the second body: a sine of its own in the tail, starting with the body (after body_delay) */
    PARAM(KICK_P_BODY2_LEVEL, "body2_level", "kick.body2.level", -60.0f, 12.0f, -60.0f, PARAM_DB, "dB", 1, NULL,
          "level of a second sine against the body: -60 off; -12 to -6 a tail that holds on after the boom"),
    PARAM(KICK_P_BODY2_TUNE, "body2_tune", "kick.body2.tune", -24.0f, 24.0f, 0.0f, PARAM_LIN, "st", 1, NULL,
          "its pitch against the body's final pitch, in semitones (12 an octave up, 7 a fifth)"),
    PARAM(KICK_P_BODY2_FINE, "body2_fine", "kick.body2.fine", -100.0f, 100.0f, 0.0f, PARAM_LIN, "ct", 1, NULL,
          "fine pitch in cents: a few cents off the body, the two beat slowly"),
    PARAM(KICK_P_BODY2_SWEEP, "body2_sweep", "kick.body2.sweep", 0.0f, 1.0f, 0.0f, PARAM_LIN, "", 1, NULL,
          "how much of the body's pitch sweep it follows: 0 a steady tone, 1 the same sweep"),
    PARAM(KICK_P_BODY2_ENV, "body2_env_points", "kick.body2_env.points", 2.0f, (float)KICK_ENV_POINTS, 3.0f,
          PARAM_INT, "", 0, NULL, "number of points of the second body's level envelope (its last point is silence)"),
    PT(KICK_P_BODY2_ENV, "body2_env", "kick.body2_env", 1, 0.0f, 0.0f, 0.0f),
    PT(KICK_P_BODY2_ENV, "body2_env", "kick.body2_env", 2, 0.08f, 1.0f, -0.5f),
    PT(KICK_P_BODY2_ENV, "body2_env", "kick.body2_env", 3, 0.25f, 0.0f, 0.5f),
    ENV_REST(KICK_P_BODY2_ENV, "body2_env", "kick.body2_env"),
};

/* per-sample multiplier that falls by 60 dB in t seconds */
static float fall_coef(float t, float sr) { return fm_exp2(-FM_LOG2_1000 / (t * sr)); }

static void shape_from(mseg_shape_t *s, const float *p)
{
    s->count = dsp_clampi((int)p[0], 2, KICK_ENV_POINTS);
    s->mode = MSEG_ONESHOT;
    s->sustain = s->loop_start = s->loop_end = -1;
    for (int i = 0; i < MSEG_POINTS; i++) {
        const int k = i < KICK_ENV_POINTS ? i : KICK_ENV_POINTS - 1;
        s->time[i] = p[1 + k * KICK_PT_COUNT + KICK_PT_TIME];
        s->level[i] = p[1 + k * KICK_PT_COUNT + KICK_PT_LEVEL];
        s->curve[i] = p[1 + k * KICK_PT_COUNT + KICK_PT_CURVE];
    }
}

static void build_shapes(kick_t *e)
{
    shape_from(&e->pitch, &e->p[KICK_P_PITCH_ENV]);
    shape_from(&e->amp, &e->p[KICK_P_AMP_ENV]);
    e->amp.level[e->amp.count - 1] = 0.0f; /* a hit ends */
    e->amp_len = mseg_length(&e->amp);
    shape_from(&e->noise, &e->p[KICK_P_NOISE_ENV]);
    e->noise.level[e->noise.count - 1] = 0.0f;
    e->noise_len = mseg_length(&e->noise);
    shape_from(&e->body2, &e->p[KICK_P_BODY2_ENV]);
    e->body2.level[e->body2.count - 1] = 0.0f;
    e->body2_len = mseg_length(&e->body2);
    e->dirty = 0;
}

/* the body's frequency for a pitch envelope level, with the bend and the per-voice pitch in semitones */
static inline float body_hz(const kick_t *e, const kick_voice_t *v, float level, float semi)
{
    return v->base_hz * fm_exp2((e->p[KICK_P_PITCH_RANGE] * level + semi) * (1.0f / 12.0f));
}

/* the second body's frequency (cycles per sample) for a pitch envelope level */
static inline float body2_w(const kick_t *e, const kick_voice_t *v, float level, float semi)
{
    const float st = e->p[KICK_P_PITCH_RANGE] * level * e->p[KICK_P_BODY2_SWEEP] + semi + e->p[KICK_P_BODY2_TUNE] +
                     0.01f * e->p[KICK_P_BODY2_FINE];
    return v->base_hz * fm_exp2(st * (1.0f / 12.0f)) * e->inv_sr;
}

/* ---------------- vpoly callbacks ---------------- */

static void voice_start(void *eng, int vi, int note, float vel, int hard)
{
    kick_t *e = eng;
    kick_voice_t *v = &e->v[vi];
    (void)hard; /* a hit always starts again from its phase: every hit the same */
    if (e->dirty)
        build_shapes(e);
    for (int k = 0; k < KICK_VOICES; k++) /* the previous hit gives way */
        if (k != vi && e->v[k].on)
            e->v[k].choking = 1;
    const float tune = e->p[KICK_P_TUNE];
    v->base_hz = (int)e->p[KICK_P_PITCH_MODE] == KICK_PITCH_KEY ? fm_mtof((float)note + tune)
                                                                : e->p[KICK_P_FREQ] * fm_exp2(tune * (1.0f / 12.0f));
    v->phase = e->p[KICK_P_PHASE];
    v->t = 0.0f;
    v->w = body_hz(e, v, mseg_at(&e->pitch, 0.0f), e->bend_semi) * e->inv_sr;
    v->a = mseg_at(&e->amp, 0.0f);
    v->dw = v->da = 0.0f;
    v->ph2 = e->p[KICK_P_PHASE];
    v->w2 = body2_w(e, v, mseg_at(&e->pitch, 0.0f), e->bend_semi);
    v->a2 = mseg_at(&e->body2, 0.0f) * fm_db2lin(e->p[KICK_P_BODY2_LEVEL]);
    v->dw2 = v->da2 = 0.0f;
    v->left = 0;
    const float vs = e->p[KICK_P_VELOCITY];
    v->vel_gain = 1.0f - vs + vs * vel * vel;
    v->click_env = (int)e->p[KICK_P_CLICK_TYPE] != KICK_CLICK_OFF ? 1.0f : 0.0f;
    v->impulse = 1;
    v->rng = dsp_seed(0x4B1Cu);
    v->choke = 1.0f;
    v->choking = 0;
    v->skip = (int16_t)dsp_clampi(e->poly.onset, 0, SYNTH_BLOCK - 1);
    svf_reset(&v->click_f);
    dist_reset(&v->dist);
    v->wait = (int32_t)(e->p[KICK_P_BODY_DELAY] * e->sr + 0.5f);
    /* the noise layer */
    v->nt = 0.0f;
    v->n = mseg_at(&e->noise, 0.0f);
    v->dn = 0.0f;
    v->nleft = 0;
    v->fenv = e->p[KICK_P_NOISE_FENV];
    v->nrng = dsp_seed(0x5E1Du);
    svf_reset(&v->noise_f);
    /* the sampled attack */
    splay_init(&v->att);
    const int k = (int)e->p[KICK_P_ATTACK_SAMPLE] - 1;
    if (e->kit && k >= 0 && k < e->kit_n) {
        kit_entry_t en;
        kit_entry(e->kit, k, &en);
        if (en.frames > 0) {
            const float start = e->p[KICK_P_ATTACK_START];
            const float end = dsp_minf(1.0f, start + e->p[KICK_P_ATTACK_LENGTH] * (float)KIT_RATE / (float)en.frames);
            splay_start(&v->att, kit_samples(e->kit, &en), (int32_t)en.frames, start, end, 0, 0);
        }
    }
    svf_reset(&v->att_hp);
    svf_reset(&v->att_lp);
    v->on = 1;
}

static void voice_release(void *eng, int vi)
{
    (void)eng, (void)vi; /* one-shot: a hit plays to its end */
}

static float voice_level(const void *eng, int vi)
{
    const kick_voice_t *v = &((const kick_t *)eng)->v[vi];
    return v->on ? v->a * v->vel_gain * v->choke : 0.0f;
}

static void voice_silence(void *eng, int vi)
{
    kick_voice_t *v = &((kick_t *)eng)->v[vi];
    v->on = v->choking = 0;
    v->click_env = 0.0f;
    splay_init(&v->att);
}

static const vpoly_ops_t kick_poly_ops = {voice_start, voice_release, voice_level, voice_silence, NULL};

/* ---------------- engine_ops ---------------- */

static void kick_init(void *st, float sample_rate)
{
    kick_t *e = st;
    e->sr = sample_rate;
    e->inv_sr = 1.0f / sample_rate;
    for (int i = 0; i < KICK_P_COUNT; i++)
        e->p[i] = kick_params[i].def;
    build_shapes(e);
    e->vol_prev = fm_db2lin(e->p[KICK_P_VOLUME]);
    e->bend_semi = 0.0f;
    e->kit = NULL;
    e->kit_n = 0;
    vpoly_init(&e->poly, KICK_VOICES, sample_rate, &kick_poly_ops, e);
    vpoly_set_one_shot(&e->poly, 1);
    for (int i = 0; i < KICK_VOICES; i++) {
        kick_voice_t *v = &e->v[i];
        svf_init(&v->click_f, sample_rate);
        svf_init(&v->noise_f, sample_rate);
        svf_init(&v->att_hp, sample_rate);
        svf_init(&v->att_lp, sample_rate);
        svf_set_mode(&v->att_hp, SVF_HP);
        svf_set_mode(&v->att_lp, SVF_LP);
        dist_init(&v->dist, sample_rate);
        v->nt = v->n = v->dn = v->fenv = 0.0f;
        v->nleft = 0;
        v->nrng = 1u;
        v->wait = 0;
        v->ph2 = v->w2 = v->dw2 = v->a2 = v->da2 = 0.0f;
        v->phase = v->t = v->base_hz = v->w = v->dw = v->a = v->da = v->vel_gain = 0.0f;
        v->left = 0;
        v->rng = 1u;
        v->skip = 0;
        v->impulse = 0;
        v->choke = 1.0f;
        voice_silence(e, i);
    }
}

static vpoly_t *kick_poly(void *st) { return &((kick_t *)st)->poly; }

static void kick_set_param(void *st, int id, float norm)
{
    kick_t *e = st;
    if (id < 0 || id >= KICK_P_COUNT)
        return;
    e->p[id] = param_from_norm(&kick_params[id], norm);
    if (id >= KICK_P_PITCH_ENV)
        e->dirty = 1;
    if (id == KICK_P_VOLUME && vpoly_active_count(&e->poly) == 0)
        e->vol_prev = fm_db2lin(e->p[KICK_P_VOLUME]); /* silent: the next hit starts at the new volume (no ramp) */
}

static void kick_pitch_bend(void *st, float bend) { ((kick_t *)st)->bend_semi = 2.0f * bend; }

/* the click of one block into c (silent before `from`): its source under its decay, through its filter */
static void click_block(const kick_t *e, kick_voice_t *v, float *c, int from, int n)
{
    const int type = (int)e->p[KICK_P_CLICK_TYPE];
    const float decay = fall_coef(e->p[KICK_P_CLICK_DECAY], e->sr);
    const float tone = dsp_minf(e->p[KICK_P_CLICK_TONE], 0.45f * e->sr);
    float env = v->click_env;
    for (int i = 0; i < from; i++)
        c[i] = 0.0f;
    if (type == KICK_CLICK_IMPULSE) { /* one sample, scaled so that the low-passed tick peaks near full level */
        for (int i = from; i < n; i++) {
            c[i] = 0.0f;
            env *= decay;
        }
        if (v->impulse)
            c[from] = 0.35f * e->sr / tone;
        svf_set_mode(&v->click_f, SVF_LP);
    } else {
        for (int i = from; i < n; i++) {
            c[i] = dsp_rand_bipolar(&v->rng) * env;
            env *= decay;
        }
        svf_set_mode(&v->click_f, SVF_BP);
    }
    v->impulse = 0;
    v->click_env = env > KICK_SILENT ? env : 0.0f;
    svf_set(&v->click_f, tone, KICK_CLICK_Q);
    svf_process(&v->click_f, c, c, n);
}

/* the noise layer of one block, added into x (silent before `from`): white noise from the hit, through its filter
 * (whose opening falls back to the cutoff), under its own envelope or the body's (be, the body's level per sample) */
static void noise_block(const kick_t *e, kick_voice_t *v, float *x, const float *be, int from, int n, float stretch)
{
    float c[SYNTH_BLOCK];
    const float follow = e->p[KICK_P_NOISE_FOLLOW];
    const float gain = fm_db2lin(e->p[KICK_P_NOISE_LEVEL]);
    float g = v->n;
    for (int i = 0; i < from; i++)
        c[i] = 0.0f;
    for (int i = from; i < n;) {
        if (v->nleft == 0) {
            v->nt += (float)KICK_STEP * e->inv_sr;
            v->dn = (mseg_at(&e->noise, v->nt * stretch) - g) * (1.0f / (float)KICK_STEP);
            v->nleft = KICK_STEP;
        }
        const int m = n - i < v->nleft ? n - i : v->nleft;
        const float dn = v->dn;
        for (int k = 0; k < m; k++) {
            const float env = follow * be[i + k] + (1.0f - follow) * g;
            c[i + k] = dsp_rand_bipolar(&v->nrng) * env * gain;
            g += dn;
        }
        v->nleft = (int16_t)(v->nleft - m);
        i += m;
    }
    v->n = g;
    const float cut = dsp_clampf(e->p[KICK_P_NOISE_CUTOFF] * fm_exp2(v->fenv), 20.0f, 0.45f * e->sr);
    v->fenv *= fm_exp2(-1.5849625f * (float)(n - from) * e->inv_sr / e->p[KICK_P_NOISE_FENV_DECAY]); /* /3 per decay */
    svf_set_mode(&v->noise_f, noise_modes[dsp_clampi((int)e->p[KICK_P_NOISE_FILTER], 0, 2)]);
    svf_set(&v->noise_f, cut, e->p[KICK_P_NOISE_Q]);
    svf_process(&v->noise_f, c, c, n);
    for (int i = 0; i < n; i++)
        x[i] += c[i];
}

/* the sampled attack of one block, added into x from `from` */
static void attack_block(const kick_t *e, kick_voice_t *v, float *x, int from, int n)
{
    float c[SYNTH_BLOCK];
    for (int i = 0; i < from; i++)
        c[i] = 0.0f;
    const float rate = (float)KIT_RATE * e->inv_sr * fm_exp2(e->p[KICK_P_ATTACK_PITCH] * (1.0f / 12.0f));
    splay_process(&v->att, c + from, n - from, rate, rate);
    if (e->p[KICK_P_ATTACK_HP] > 21.0f) {
        svf_set(&v->att_hp, dsp_minf(e->p[KICK_P_ATTACK_HP], 0.45f * e->sr), 0.707f);
        svf_process(&v->att_hp, c, c, n);
    }
    if (e->p[KICK_P_ATTACK_LP] < 19900.0f) {
        svf_set(&v->att_lp, dsp_minf(e->p[KICK_P_ATTACK_LP], 0.45f * e->sr), 0.707f);
        svf_process(&v->att_lp, c, c, n);
    }
    const float gain = fm_db2lin(e->p[KICK_P_ATTACK_LEVEL]);
    for (int i = 0; i < n; i++)
        x[i] += gain * c[i];
}

static DSP_FAST_CODE void kick_render(void *st, float *L, float *R)
{
    kick_t *e = st;
    const int n = SYNTH_BLOCK;
    float x[SYNTH_BLOCK], c[SYNTH_BLOCK], be[SYNTH_BLOCK], y[SYNTH_BLOCK];
    if (e->dirty)
        build_shapes(e);
    const float vol0 = e->vol_prev, vol1 = fm_db2lin(e->p[KICK_P_VOLUME]);
    e->vol_prev = vol1;
    const float stretch = 1.0f / e->p[KICK_P_LENGTH];
    const float choke_step = 1.0f / (KICK_CHOKE_S * e->sr);
    const int drive_mode = (int)e->p[KICK_P_DRIVE_MODE];
    const int noise_on = e->p[KICK_P_NOISE_LEVEL] > KICK_NOISE_OFF_DB;
    const int body2_on = e->p[KICK_P_BODY2_LEVEL] > KICK_NOISE_OFF_DB;
    const float body2_gain = fm_db2lin(e->p[KICK_P_BODY2_LEVEL]);
    float pl, pr;
    voice_pan(0.0f, &pl, &pr);

    for (int vi = 0; vi < KICK_VOICES; vi++) {
        if (!vpoly_active(&e->poly, vi))
            continue;
        kick_voice_t *v = &e->v[vi];
        if (!v->on) {
            vpoly_end_block(&e->poly, vi, 0);
            continue;
        }
        const float semi = e->bend_semi + vpoly_vmod(&e->poly, vi)[VM_PITCH];
        const int from = v->skip;
        v->skip = 0;

        /* the body: a sine under the two envelopes, read every KICK_STEP samples and joined by lines; it starts
         * body_delay after the hit (its envelopes wait with it) */
        int body_from = from;
        if (v->wait > 0) {
            const int k = v->wait < n - from ? (int)v->wait : n - from;
            body_from += k;
            v->wait -= k;
        }
        for (int i = 0; i < body_from; i++)
            x[i] = be[i] = y[i] = 0.0f;
        float w = v->w, a = v->a, ph = v->phase;
        float w2 = v->w2, a2 = v->a2, ph2 = v->ph2;
        for (int i = body_from; i < n;) {
            if (v->left == 0) { /* the next reading, KICK_STEP samples on: a line to it */
                v->t += (float)KICK_STEP * e->inv_sr;
                const float ts = v->t * stretch;
                v->dw = (body_hz(e, v, mseg_at(&e->pitch, ts), semi) * e->inv_sr - w) * (1.0f / (float)KICK_STEP);
                v->da = (mseg_at(&e->amp, ts) - a) * (1.0f / (float)KICK_STEP);
                if (body2_on) {
                    v->dw2 = (body2_w(e, v, mseg_at(&e->pitch, ts), semi) - w2) * (1.0f / (float)KICK_STEP);
                    v->da2 = (mseg_at(&e->body2, ts) * body2_gain - a2) * (1.0f / (float)KICK_STEP);
                }
                v->left = KICK_STEP;
            }
            const int m = n - i < v->left ? n - i : v->left;
            const float dw = v->dw, da = v->da;
            for (int k = 0; k < m; k++) {
                x[i + k] = a * fm_sin_pos(ph);
                be[i + k] = a;
                ph += w;
                w += dw;
                a += da;
            }
            if (body2_on) {
                const float dw2 = v->dw2, da2 = v->da2;
                for (int k = 0; k < m; k++) {
                    y[i + k] = a2 * fm_sin_pos(ph2);
                    ph2 += w2;
                    ph2 -= (float)(int32_t)ph2;
                    w2 += dw2;
                    a2 += da2;
                }
            }
            v->left = (int16_t)(v->left - m);
            i += m;
        }
        v->ph2 = ph2;
        v->w2 = w2;
        v->a2 = a2;
        v->phase = ph - (float)(int32_t)ph;
        v->w = w;
        v->a = a;

        if (drive_mode != DIST_OFF) {
            dist_set(&v->dist, (dist_mode_t)drive_mode, e->p[KICK_P_DRIVE], e->p[KICK_P_DRIVE_TONE], e->p[KICK_P_DRIVE_MIX]);
            dist_process(&v->dist, x, x, n);
        }
        if (v->click_env > 0.0f) {
            click_block(e, v, c, from, n);
            const float cl = e->p[KICK_P_CLICK_LEVEL];
            for (int i = 0; i < n; i++)
                x[i] += cl * c[i];
        }
        if (body2_on) /* after the drive: a clean second tone */
            for (int i = 0; i < n; i++)
                x[i] += y[i];
        if (noise_on)
            noise_block(e, v, x, be, from, n, stretch);
        if (v->att.active)
            attack_block(e, v, x, from, n);

        dsp_ramp_mul(x, KICK_GAIN * v->vel_gain * vol0, KICK_GAIN * v->vel_gain * vol1, n);
        if (v->choking) {
            float g = v->choke;
            for (int i = 0; i < n; i++) {
                g = g > choke_step ? g - choke_step : 0.0f;
                x[i] *= g;
            }
            v->choke = g;
        }
        voice_out(&e->poly, vi, x, n, pl, pr, L, R);

        const int noise_left = noise_on && e->p[KICK_P_NOISE_FOLLOW] < 1.0f && v->nt * stretch < e->noise_len;
        const float body_len = body2_on && e->body2_len > e->amp_len ? e->body2_len : e->amp_len;
        const int playing = (v->t * stretch < body_len + (float)KICK_TAIL * e->inv_sr || v->wait > 0 ||
                             v->click_env > 0.0f || noise_left || v->att.active) &&
                            v->choke > 0.0f;
        if (!playing)
            voice_silence(e, vi);
        vpoly_end_block(&e->poly, vi, playing);
    }
}

static void kick_kit(void *st, const uint8_t *kit, size_t bytes)
{
    kick_t *e = st;
    for (int i = 0; i < KICK_VOICES; i++) /* none reads the previous kit after this */
        splay_init(&e->v[i].att);
    const int n = kit ? kit_count(kit, bytes) : -1;
    e->kit = n > 0 ? kit : NULL;
    e->kit_n = n > 0 ? n : 0;
}

static const engine_stage_t kick_stages[] = {
    {"body", "Body", "source", "pitch_mode freq tune phase length body_delay", "", NULL, NULL, 0.0f, 0.0f},
    {"click", "Click", "source", "click_", "", NULL, "click_type", 0.0f, 1.0f},
    {"noise", "Noise", "source", "noise_", "", NULL, "noise_level", -60.0f, -30.0f},
    {"attack", "Attack", "source", "attack_", "", NULL, "attack_sample", 0.0f, 1.0f},
    {"body2", "Body 2", "source", "body2_", "", NULL, "body2_level", -60.0f, -12.0f},
    {"drive", "Drive", "filter", "drive drive_", "body", NULL, "drive_shape", 0.0f, 1.0f},
    {"amp", "Amp", "amp", "amp_env_ velocity volume", "drive body2 click noise attack", NULL, NULL, 0.0f, 0.0f},
    {"pitch_env", "Pitch env", "mod", "pitch_range pitch_env_", "", "body", NULL, 0.0f, 0.0f},
};

const engine_ops_t kick_engine = {
    .name = "kick",
    .description = "kick drum designer: a sine body whose pitch and level each follow a drawn envelope of up to 8 "
                   "points, a click (noise band or impulse), a noise layer through the body (filtered, its own envelope "
                   "or the body's), an attack from a sample of the part's kit, a body delay, a second sine in the tail, a "
                   "drive, a length; fixed "
                   "frequency or tuned to the key; "
                   "every hit the same waveform, exact to the sample (2 voices: a hit fades the previous one out)",
    .params = kick_params,
    .param_count = KICK_P_COUNT,
    .voices = KICK_VOICES,
    .init = kick_init,
    .poly = kick_poly,
    .set_param = kick_set_param,
    .pitch_bend = kick_pitch_bend,
    .mod_wheel = NULL,
    .render = kick_render,
    .kit = kick_kit,
    .stages = kick_stages,
    .stage_count = (int)(sizeof kick_stages / sizeof kick_stages[0]),
};
