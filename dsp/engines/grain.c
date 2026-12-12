/* grain.c — granular engine (see grain.h): per note, a clock that starts grains; per grain, a band-limited reading
 * of the kit's sample (osc/splay) under a skewed raised-cosine window, panned on its own. */
#include "grain.h"

#define GRAIN_GAIN 1.0f       /* level of a grain; the cloud is scaled by the square root of the overlap */
#define GRAIN_SEMI_MAX 24.0f  /* highest a grain is read above the recording (the player's fastest speed at 48 kHz) */
#define GRAIN_ROOT 60         /* the key that plays the sample as recorded */
#define GRAIN_SKEW_MIN 0.04f  /* shortest rise or fall of the window, fraction of the grain */
#define GRAIN_MIN_FRAMES 16   /* shortest stretch of sample a grain reads */

const param_desc_t grain_params[GRAIN_P_COUNT] = {
    PARAM(GRAIN_P_VOLUME, "volume", "output.volume", -60.0f, 12.0f, 0.0f, PARAM_DB, "dB", 1, NULL, "engine volume"),
    PARAM(GRAIN_P_VELOCITY, "velocity", "amp.velocity", 0.0f, 1.0f, 0.4f, PARAM_LIN, "", 1, NULL,
          "how much the velocity sets the level"),
    PARAM(GRAIN_P_SAMPLE, "sample", "grain.sample", 1.0f, 16.0f, 1.0f, PARAM_INT, "", 0, NULL,
          "which sample of the kit the grains are cut from"),
    PARAM(GRAIN_P_POSITION, "position", "grain.position", 0.0f, 1.0f, 0.2f, PARAM_LIN, "", 1, NULL,
          "where in the sample the grains are cut (0 start .. 1 end); move it and the sound travels through the sample"),
    PARAM(GRAIN_P_SPRAY, "spray", "grain.spray", 0.0f, 1.0f, 0.02f, PARAM_LIN, "", 1, NULL,
          "random spread of each grain's place around the position: 0 every grain the same slice (buzzy), more: a "
          "blurred, shimmering cloud"),
    PARAM(GRAIN_P_SCAN, "scan", "grain.scan", -2.0f, 2.0f, 0.0f, PARAM_LIN, "x", 1, NULL,
          "speed at which a held note travels through the sample, whatever its pitch: 0 frozen, 1 as recorded (time "
          "stretching), negative backwards"),
    PARAM(GRAIN_P_SIZE, "size", "grain.size", 0.005f, 1.0f, 0.12f, PARAM_EXP, "s", 1, NULL,
          "length of a grain: under 30 ms a buzz with its own pitch, 50-200 ms a smooth cloud, longer: overlapping "
          "phrases"),
    PARAM(GRAIN_P_DENSITY, "density", "grain.density", 0.5f, 200.0f, 25.0f, PARAM_EXP, "Hz", 1, NULL,
          "grains per second and per note: few are separate events, many fuse into a texture"),
    PARAM(GRAIN_P_JITTER, "jitter", "grain.jitter", 0.0f, 1.0f, 0.5f, PARAM_LIN, "", 1, NULL,
          "randomness of the grains' timing: 0 a regular pulse (a pitch of its own at high density), 1 a rain"),
    PARAM(GRAIN_P_SHAPE, "shape", "grain.shape", 0.0f, 1.0f, 0.5f, PARAM_LIN, "", 1, NULL,
          "window of a grain: 0 a sharp attack and a long fall (plucked), 0.5 a bell (smooth), 1 a swell cut short "
          "(reversed)"),
    PARAM(GRAIN_P_PITCH, "pitch", "grain.pitch", -24.0f, 24.0f, 0.0f, PARAM_LIN, "st", 1, NULL,
          "transposition of the grains (does not change the scan speed); key, pitch, spray and octave together stop at two "
          "octaves above the recording"),
    PARAM(GRAIN_P_PITCH_SPRAY, "pitch_spray", "grain.pitch_spray", 0.0f, 12.0f, 0.0f, PARAM_LIN, "st", 1, NULL,
          "random transposition of each grain: a few cents a chorus, semitones a swarm"),
    PARAM(GRAIN_P_OCTAVES, "octaves", "grain.octaves", 0.0f, 1.0f, 0.0f, PARAM_LIN, "", 1, NULL,
          "chance that a grain plays one octave up: a shimmer above the cloud"),
    PARAM(GRAIN_P_REVERSE, "reverse", "grain.reverse", 0.0f, 1.0f, 0.0f, PARAM_LIN, "", 1, NULL,
          "chance that a grain is read backwards"),
    PARAM(GRAIN_P_SPREAD, "spread", "grain.spread", 0.0f, 1.0f, 0.7f, PARAM_LIN, "", 1, NULL,
          "stereo spread: each grain at a random place between the centre and this width"),
    PARAM(GRAIN_P_KEYTRACK, "keytrack", "grain.keytrack", 0.0f, 1.0f, 1.0f, PARAM_INT, "", 0, param_onoff_labels,
          "on: the key transposes the grains (C3 plays the sample as recorded); off: every key the same pitch"),
    PARAM(GRAIN_P_ATTACK, "attack", "amp.attack", 0.001f, 10.0f, 0.05f, PARAM_EXP, "s", 1, NULL, "attack of the cloud"),
    PARAM(GRAIN_P_DECAY, "decay", "amp.decay", 0.005f, 10.0f, 0.5f, PARAM_EXP, "s", 1, NULL, "decay of the cloud"),
    PARAM(GRAIN_P_SUSTAIN, "sustain", "amp.sustain", 0.0f, 1.0f, 1.0f, PARAM_LIN, "", 1, NULL, "sustain level"),
    PARAM(GRAIN_P_RELEASE, "release", "amp.release", 0.005f, 20.0f, 0.8f, PARAM_EXP, "s", 1, NULL,
          "release of the cloud: the grains go on while it fades"),
};

/* ---------------- grains ---------------- */

static void grains_free(grain_t *e, int vi)
{
    for (int k = 0; k < GRAIN_MAX; k++)
        if (vi < 0 || e->g[k].voice == vi) {
            e->g[k].voice = -1;
            splay_init(&e->g[k].play);
        }
}

/* the sample chosen in the kit (none: silence) */
static void pick_sample(grain_t *e)
{
    const int k = (int)(e->p[GRAIN_P_SAMPLE] + 0.5f) - 1;
    e->data = NULL;
    e->frames = 0;
    if (!e->kit || k < 0 || k >= e->count)
        return;
    kit_entry_t en;
    kit_entry(e->kit, k, &en);
    if ((int32_t)en.frames < 2 * GRAIN_MIN_FRAMES)
        return;
    e->data = kit_samples(e->kit, &en);
    e->frames = (int32_t)en.frames;
}

/* One more grain of note vi, starting `skip` samples into the block; nothing when every grain is taken. */
static void grain_spawn(grain_t *e, int vi, int skip, float semi, float amp)
{
    grain_g_t *g = NULL;
    for (int k = 0; k < GRAIN_MAX && !g; k++)
        if (e->g[k].voice < 0)
            g = &e->g[k];
    if (!g)
        return;
    grain_voice_t *v = &e->v[vi];
    const float frames = (float)e->frames;

    /* pitch: the note's, a random spread, now and then an octave up */
    semi += e->p[GRAIN_P_PITCH_SPRAY] * dsp_rand_bipolar(&v->rng);
    if (dsp_rand_unipolar(&v->rng) < e->p[GRAIN_P_OCTAVES])
        semi += 12.0f;
    semi = dsp_minf(semi, GRAIN_SEMI_MAX); /* the same ceiling at every sample rate */
    const float rate = dsp_minf(e->rate_scale * fm_exp2(semi * (1.0f / 12.0f)), SPLAY_RATE_MAX);

    /* the stretch of sample it reads: around the position, kept inside the sample */
    const float size_n = dsp_maxf(e->p[GRAIN_P_SIZE] * e->sr, 8.0f); /* output samples */
    const float len = dsp_clampf(size_n * rate, (float)GRAIN_MIN_FRAMES, frames) / frames;
    float at = e->p[GRAIN_P_POSITION] + v->travel / frames + 0.5f * e->p[GRAIN_P_SPRAY] * dsp_rand_bipolar(&v->rng);
    at -= (float)(int32_t)at;
    if (at < 0.0f)
        at += 1.0f;
    at = dsp_minf(at, 1.0f - len);
    const int reverse = dsp_rand_unipolar(&v->rng) < e->p[GRAIN_P_REVERSE];
    splay_start(&g->play, e->data, e->frames, at, at + len, reverse, 0);

    /* window: a rise to the peak at `skew`, a fall to the end */
    g->skew = dsp_clampf(e->p[GRAIN_P_SHAPE], GRAIN_SKEW_MIN, 1.0f - GRAIN_SKEW_MIN);
    g->up = 0.5f / g->skew;
    g->down = 0.5f / (1.0f - g->skew);
    g->ph = 0.0f;
    g->dph = 1.0f / size_n;
    g->rate = rate;
    float pl, pr;
    voice_pan(e->p[GRAIN_P_SPREAD] * dsp_rand_bipolar(&v->rng), &pl, &pr);
    g->gl = amp * pl;
    g->gr = amp * pr;
    g->skip = (int8_t)skip;
    g->voice = (int8_t)vi;
}

/* One block of a grain added to xl and xr; frees it at the end of its window. */
static void grain_block(grain_g_t *g, float *xl, float *xr, int n)
{
    float t[SYNTH_BLOCK];
    const int from = g->skip;
    g->skip = 0;
    splay_process(&g->play, t + from, n - from, g->rate, g->rate);
    float ph = g->ph;
    const float dph = g->dph, skew = g->skew, up = g->up, down = g->down, gl = g->gl, gr = g->gr;
    for (int i = from; i < n; i++) {
        if (ph >= 1.0f)
            break;
        /* raised cosine: 0.5 - 0.5 cos(pi ph / skew) up, 0.5 + 0.5 cos(pi (ph - skew) / (1 - skew)) down */
        const float w = ph < skew ? 0.5f - 0.5f * fm_cos(ph * up) : 0.5f + 0.5f * fm_cos((ph - skew) * down);
        const float s = t[i] * w;
        xl[i] += s * gl;
        xr[i] += s * gr;
        ph += dph;
    }
    g->ph = ph;
    if (ph >= 1.0f) {
        g->voice = -1;
        splay_init(&g->play);
    }
}

/* ---------------- vpoly callbacks ---------------- */

static void set_env(grain_t *e, grain_voice_t *v)
{
    adsr_set(&v->env, e->p[GRAIN_P_ATTACK], e->p[GRAIN_P_DECAY], e->p[GRAIN_P_SUSTAIN], e->p[GRAIN_P_RELEASE]);
}

static void voice_start(void *eng, int vi, int note, float vel, int hard)
{
    grain_t *e = eng;
    grain_voice_t *v = &e->v[vi];
    (void)note;
    if (hard || !v->on) {
        adsr_reset(&v->env);
        grains_free(e, vi);
        v->gain_prev = -1.0f; /* no ramp from the previous note's level */
    }
    const float vs = e->p[GRAIN_P_VELOCITY];
    v->vel_gain = 1.0f - vs + vs * vel * vel;
    v->travel = 0.0f;
    v->next = (float)e->poly.onset; /* the first grain on the note's sample */
    v->rng = dsp_seed((uint32_t)(vi + 1)); /* the same note the same cloud */
    set_env(e, v);
    adsr_gate(&v->env, 1);
    v->on = 1;
}

static void voice_release(void *eng, int vi) { adsr_gate(&((grain_t *)eng)->v[vi].env, 0); }

static float voice_level(const void *eng, int vi)
{
    const grain_voice_t *v = &((const grain_t *)eng)->v[vi];
    return v->on ? v->env.level * v->vel_gain : 0.0f;
}

static void voice_silence(void *eng, int vi)
{
    grain_t *e = eng;
    adsr_reset(&e->v[vi].env);
    e->v[vi].on = 0;
    grains_free(e, vi);
}

static const vpoly_ops_t grain_poly_ops = {voice_start, voice_release, voice_level, voice_silence, NULL};

/* ---------------- engine_ops ---------------- */

static void grain_init(void *st, float sample_rate)
{
    grain_t *e = st;
    e->sr = sample_rate;
    e->rate_scale = (float)KIT_RATE / sample_rate;
    for (int i = 0; i < GRAIN_P_COUNT; i++)
        e->p[i] = grain_params[i].def;
    e->bend_semi = 0.0f;
    e->kit = NULL;
    e->count = 0;
    e->data = NULL;
    e->frames = 0;
    vpoly_init(&e->poly, GRAIN_VOICES, sample_rate, &grain_poly_ops, e);
    for (int i = 0; i < GRAIN_VOICES; i++) {
        grain_voice_t *v = &e->v[i];
        adsr_init(&v->env, sample_rate);
        v->travel = v->next = v->vel_gain = 0.0f;
        v->gain_prev = -1.0f;
        v->rng = 1u;
        v->on = 0;
    }
    for (int k = 0; k < GRAIN_MAX; k++) {
        grain_g_t *g = &e->g[k];
        g->ph = g->dph = g->up = g->down = g->skew = g->rate = g->gl = g->gr = 0.0f;
        g->skip = 0;
    }
    grains_free(e, -1);
}

static void silence_all(grain_t *e)
{
    for (int i = 0; i < GRAIN_VOICES; i++)
        voice_silence(e, i);
    vpoly_all_sound_off(&e->poly);
}

static void grain_kit(void *st, const uint8_t *kit, size_t bytes)
{
    grain_t *e = st;
    silence_all(e); /* the previous samples are not read any more */
    const int n = kit ? kit_count(kit, bytes) : -1;
    e->kit = n > 0 ? kit : NULL;
    e->count = n > 0 ? n : 0;
    pick_sample(e);
}

static vpoly_t *grain_poly(void *st) { return &((grain_t *)st)->poly; }

static void grain_set_param(void *st, int id, float norm)
{
    grain_t *e = st;
    if (id < 0 || id >= GRAIN_P_COUNT)
        return;
    const float was = e->p[id];
    e->p[id] = param_from_norm(&grain_params[id], norm);
    if (id == GRAIN_P_SAMPLE && e->p[id] != was) { /* another sample: the grains of the old one stop */
        grains_free(e, -1);
        pick_sample(e);
    }
}

static void grain_pitch_bend(void *st, float bend) { ((grain_t *)st)->bend_semi = 2.0f * bend; }

static DSP_FAST_CODE void grain_render(void *st, float *L, float *R)
{
    grain_t *e = st;
    const int n = SYNTH_BLOCK;
    float xl[SYNTH_BLOCK], xr[SYNTH_BLOCK], env[SYNTH_BLOCK];
    const float vol1 = fm_db2lin(e->p[GRAIN_P_VOLUME]);
    /* grains overlapping on average: their sum keeps its level whatever the size and the density */
    const float overlap = e->p[GRAIN_P_SIZE] * e->p[GRAIN_P_DENSITY];
    const float amp = GRAIN_GAIN * (overlap > 1.0f ? fm_rsqrt(overlap) : 1.0f);
    const float period = e->sr / e->p[GRAIN_P_DENSITY];
    const float jitter = 0.98f * e->p[GRAIN_P_JITTER];
    const int keytrack = (int)e->p[GRAIN_P_KEYTRACK];

    for (int vi = 0; vi < GRAIN_VOICES; vi++) {
        if (!vpoly_active(&e->poly, vi))
            continue;
        grain_voice_t *v = &e->v[vi];
        if (!v->on) {
            vpoly_end_block(&e->poly, vi, 0);
            continue;
        }
        for (int i = 0; i < n; i++)
            xl[i] = xr[i] = 0.0f;

        /* the grains that start in this block */
        if (e->data) {
            const float semi = e->p[GRAIN_P_PITCH] + e->bend_semi + vpoly_vmod(&e->poly, vi)[VM_PITCH] +
                               (keytrack ? (float)(vpoly_note(&e->poly, vi) - GRAIN_ROOT) : 0.0f);
            int guard = n; /* at most one grain per sample */
            while (v->next < (float)n && guard-- > 0) {
                grain_spawn(e, vi, (int)v->next, semi, amp);
                v->next += dsp_maxf(period * (1.0f + jitter * dsp_rand_bipolar(&v->rng)), 1.0f);
            }
            v->next = dsp_maxf(v->next - (float)n, 0.0f);
            v->travel += e->p[GRAIN_P_SCAN] * e->rate_scale * (float)n;
            const float frames = (float)e->frames; /* kept within one length of the sample */
            if (v->travel >= frames)
                v->travel -= frames;
            else if (v->travel <= -frames)
                v->travel += frames;
        }
        for (int k = 0; k < GRAIN_MAX; k++)
            if (e->g[k].voice == vi)
                grain_block(&e->g[k], xl, xr, n);

        set_env(e, v);
        adsr_process(&v->env, env, n);
        const float g1 = v->vel_gain * vol1, g0 = v->gain_prev < 0.0f ? g1 : v->gain_prev;
        v->gain_prev = g1;
        const float dg = (g1 - g0) * (1.0f / (float)n);
        float g = g0;
        for (int i = 0; i < n; i++) {
            g += dg;
            xl[i] *= env[i] * g;
            xr[i] *= env[i] * g;
        }
        voice_out_stereo(&e->poly, vi, xl, xr, n, L, R);

        const int playing = adsr_active(&v->env);
        if (!playing)
            voice_silence(e, vi);
        vpoly_end_block(&e->poly, vi, playing);
    }
}

static const engine_stage_t grain_stages[] = {
    {"source", "Source", "source", "sample position spray scan", "", NULL, NULL, 0.0f, 0.0f},
    {"grains", "Grains", "filter", "size density jitter shape reverse pitch pitch_spray octaves keytrack spread", "source", NULL,
     NULL, 0.0f, 0.0f},
    {"amp", "Amp", "amp", "attack decay sustain release velocity volume", "grains", NULL, NULL, 0.0f, 0.0f},
};

const engine_ops_t grain_engine = {
    .name = "grain",
    .description = "granular engine: clouds of grains cut from a sample of the part's kit; position, spray and scan "
                   "(time stretching), size, density, jitter, window shape, pitch spray, octaves, reverse, stereo "
                   "spread (6 notes, 24 grains)",
    .params = grain_params,
    .param_count = GRAIN_P_COUNT,
    .voices = GRAIN_VOICES,
    .init = grain_init,
    .poly = grain_poly,
    .set_param = grain_set_param,
    .pitch_bend = grain_pitch_bend,
    .mod_wheel = NULL,
    .render = grain_render,
    .kit = grain_kit,
    .stages = grain_stages,
    .stage_count = (int)(sizeof grain_stages / sizeof grain_stages[0]),
};
