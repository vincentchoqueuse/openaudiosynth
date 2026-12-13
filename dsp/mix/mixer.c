/* mixer.c — strips and buses around the parts of the synth (see mixer.h). */
#include "mixer.h"

#include "../core/fastmath.h"
#include "../global_params.h"

#define MIXER_STATE_BYTES ((sizeof(mixer_t) + 15u) & ~(size_t)15u)
#define MIXER_SMOOTH_S 0.005f
_Static_assert(SYNTH_MIX_BUSES >= 1 && SYNTH_MIX_BUSES <= 8, "SYNTH_MIX_BUSES: 1 .. 8");
_Static_assert(SYNTH_PARTS < 64, "a strip's channel number is its part's, below SYNTH_MIX_BUS(0)");

static const char *const out_labels[] = {"master", "bus1",
#if SYNTH_MIX_BUSES > 1
                                        "bus2",
#endif
#if SYNTH_MIX_BUSES > 2
                                        "bus3",
#endif
#if SYNTH_MIX_BUSES > 3
                                        "bus4",
#endif
#if SYNTH_MIX_BUSES > 4
                                        "bus5",
#endif
#if SYNTH_MIX_BUSES > 5
                                        "bus6",
#endif
#if SYNTH_MIX_BUSES > 6
                                        "bus7",
#endif
#if SYNTH_MIX_BUSES > 7
                                        "bus8",
#endif
                                        NULL};
#define SEND(K, N) PARAM(SYNTH_MIX_SEND_1 + (K), "mix_send" #N, "mix.send" #N, 0.0f, 1.0f, 0.0f, PARAM_LIN, "", 1, NULL, \
                         "a strip: how much of it, after its fader, also goes to bus " #N " (a gain: 1 = as loud as on its output)")
const param_desc_t mixer_params[MIXER_P_COUNT] = {
    PARAM(SYNTH_MIX_LEVEL, "mix_level", "mix.level", -60.0f, 12.0f, 0.0f, PARAM_DB, "dB", 1, NULL,
          "a bus: its level into the master (a strip's level is its part's: part_level)"),
    PARAM(SYNTH_MIX_MUTE, "mix_mute", "mix.mute", 0.0f, 1.0f, 0.0f, PARAM_INT, "", 0, param_onoff_labels,
          "a bus: silent (a strip's mute is its part's: part_mute)"),
    PARAM(SYNTH_MIX_OUT, "mix_out", "mix.out", 0.0f, (float)SYNTH_MIX_BUSES, 0.0f, PARAM_INT, "", 0, out_labels,
          "a strip: where it goes after its fader, the master or a bus (a group: drums, voices); set it before playing, "
          "the change is not faded"),
    PARAM(SYNTH_MIX_KEY, "mix_key", "mix.key", 0.0f, (float)SYNTH_PARTS, 0.0f, PARAM_INT, "", 0, NULL,
          "what the channel's compressor listens to: 0 its own signal, n the sound of part n (a kick: the channel "
          "is turned down on every hit, the sidechain)"),
    SEND(0, 1),
#if SYNTH_MIX_BUSES > 1
    SEND(1, 2),
#endif
#if SYNTH_MIX_BUSES > 2
    SEND(2, 3),
#endif
#if SYNTH_MIX_BUSES > 3
    SEND(3, 4),
#endif
#if SYNTH_MIX_BUSES > 4
    SEND(4, 5),
#endif
#if SYNTH_MIX_BUSES > 5
    SEND(5, 6),
#endif
#if SYNTH_MIX_BUSES > 6
    SEND(6, 7),
#endif
#if SYNTH_MIX_BUSES > 7
    SEND(7, 8),
#endif
};

size_t mixer_size(size_t fx_floats) { return MIXER_STATE_BYTES + (size_t)MIXER_CHANNELS * fx_floats * sizeof(float); }

void mixer_init(mixer_t *m, float sample_rate)
{
    m->sr = sample_rate;
    m->nan_count = 0;
    const float rate = sample_rate / (float)SYNTH_BLOCK;
    for (int c = 0; c < MIXER_CHANNELS; c++) {
        mixer_chan_t *ch = &m->ch[c];
        rack_init(&ch->fx, sample_rate, ch->mem, m->fx_floats, m->max_delay_s, m->reverb_size);
        synth_hold_init(&ch->hold);
        for (int i = 0; i < MIXER_P_COUNT; i++)
            ch->p[i] = mixer_params[i].def;
        ch->delay_div = 0;
        smooth_init(&ch->level, MIXER_SMOOTH_S, rate, 1.0f);
        ch->level_prev = 1.0f;
        for (int b = 0; b < SYNTH_MIX_BUSES; b++) {
            smooth_init(&ch->send[b], MIXER_SMOOTH_S, rate, 0.0f);
            ch->send_prev[b] = 0.0f;
        }
    }
    for (int k = 0; k < SYNTH_PARTS; k++)
        for (int i = 0; i < SYNTH_BLOCK; i++)
            m->raw[k][0][i] = m->raw[k][1][i] = 0.0f;
}

mixer_t *mixer_place(void *mem, size_t bytes, float sample_rate, size_t fx_floats, float max_delay_s, float reverb_size)
{
    if (!mem || ((uintptr_t)mem & 15u) || bytes < mixer_size(fx_floats))
        return NULL;
    mixer_t *m = mem;
    float *arena = (float *)((uint8_t *)mem + MIXER_STATE_BYTES);
    m->fx_floats = fx_floats;
    m->max_delay_s = max_delay_s;
    m->reverb_size = reverb_size;
    for (int c = 0; c < MIXER_CHANNELS; c++)
        m->ch[c].mem = fx_floats ? arena + (size_t)c * fx_floats : NULL;
    mixer_init(m, sample_rate);
    return m;
}

/* the channel of a SYNTH_MIX_STRIP / SYNTH_MIX_BUS number, or NULL */
static mixer_chan_t *channel(mixer_t *m, int number)
{
    if (number >= 0 && number < SYNTH_PARTS)
        return &m->ch[number];
    if (number >= SYNTH_MIX_BUS(0) && number < SYNTH_MIX_BUS(SYNTH_MIX_BUSES))
        return &m->ch[SYNTH_PARTS + number - SYNTH_MIX_BUS(0)];
    return NULL;
}

void mixer_set(mixer_t *m, int number, int id, float norm)
{
    mixer_chan_t *ch = channel(m, number);
    if (!ch)
        return;
    if (id >= SYNTH_MIX_PARAM && id < SYNTH_MIX_PARAM_END)
        ch->p[id - SYNTH_MIX_PARAM] = param_from_norm(&mixer_params[id - SYNTH_MIX_PARAM], norm);
    else if (id == SYNTH_PARAM_DELAY_SYNC)
        ch->delay_div = (int)param_from_norm(synth_global_param(SYNTH_PARAM_DELAY_SYNC - SYNTH_PARAM_GLOBAL), norm);
    else if (synth_hold_set(&ch->hold, id, norm))
        synth_rack_apply(&ch->fx, id, norm);
}

void mixer_begin(mixer_t *m, const tempo_t *t)
{
    for (int k = 0; k < SYNTH_PARTS; k++)
        for (int i = 0; i < SYNTH_BLOCK; i++)
            m->raw[k][0][i] = m->raw[k][1][i] = 0.0f;
    for (int b = 0; b < SYNTH_MIX_BUSES; b++)
        for (int i = 0; i < SYNTH_BLOCK; i++)
            m->sum[b][0][i] = m->sum[b][1][i] = 0.0f;
    for (int c = 0; c < MIXER_CHANNELS; c++)
        rack_tempo(&m->ch[c].fx, t, m->ch[c].delay_div);
}

/* a channel's rack on its block: the key set, and the block silent if the rack gave something non-finite */
static DSP_FAST_CODE void chan_fx(mixer_t *m, mixer_chan_t *ch, float *L, float *R)
{
    const int key = (int)ch->p[SYNTH_MIX_KEY - SYNTH_MIX_PARAM];
    ch->fx.keyL = key > 0 ? m->raw[key - 1][0] : NULL;
    ch->fx.keyR = key > 0 ? m->raw[key - 1][1] : NULL;
    rack_process(&ch->fx, L, R, SYNTH_BLOCK);
    if (!dsp_block_finite(L, R, SYNTH_BLOCK)) {
        for (int i = 0; i < SYNTH_BLOCK; i++)
            L[i] = R[i] = 0.0f;
        rack_recover(&ch->fx, ch->mem, m->fx_floats, m->max_delay_s, m->reverb_size);
        m->nan_count++;
    }
}

DSP_FAST_CODE void mixer_strip(mixer_t *m, int part, float *L, float *R)
{
    for (int i = 0; i < SYNTH_BLOCK; i++) {
        L[i] = m->raw[part][0][i];
        R[i] = m->raw[part][1][i];
    }
    chan_fx(m, &m->ch[part], L, R);
}

DSP_FAST_CODE int mixer_route(mixer_t *m, int part, const float *L, const float *R)
{
    mixer_chan_t *ch = &m->ch[part];
    for (int b = 0; b < SYNTH_MIX_BUSES; b++) {
        const float g0 = ch->send_prev[b], g1 = smooth_next(&ch->send[b], ch->p[SYNTH_MIX_SEND_1 - SYNTH_MIX_PARAM + b]);
        ch->send_prev[b] = g1;
        if (g0 > 0.0f || g1 > 0.0f) {
            dsp_ramp_mac(m->sum[b][0], L, g0, g1, SYNTH_BLOCK);
            dsp_ramp_mac(m->sum[b][1], R, g0, g1, SYNTH_BLOCK);
        }
    }
    const int out = (int)ch->p[SYNTH_MIX_OUT - SYNTH_MIX_PARAM];
    if (out <= 0)
        return 1;
    float *sl = m->sum[out - 1][0], *sr = m->sum[out - 1][1];
    for (int i = 0; i < SYNTH_BLOCK; i++) {
        sl[i] += L[i];
        sr[i] += R[i];
    }
    return 0;
}

DSP_FAST_CODE void mixer_buses(mixer_t *m, float *L, float *R)
{
    for (int b = 0; b < SYNTH_MIX_BUSES; b++) {
        mixer_chan_t *ch = &m->ch[SYNTH_PARTS + b];
        chan_fx(m, ch, m->sum[b][0], m->sum[b][1]);
        const float target = ch->p[SYNTH_MIX_MUTE - SYNTH_MIX_PARAM] > 0.5f ? 0.0f
                                                                           : fm_db2lin(ch->p[SYNTH_MIX_LEVEL - SYNTH_MIX_PARAM]);
        const float g0 = ch->level_prev, g1 = smooth_next(&ch->level, target);
        ch->level_prev = g1;
        dsp_ramp_mac(L, m->sum[b][0], g0, g1, SYNTH_BLOCK);
        dsp_ramp_mac(R, m->sum[b][1], g0, g1, SYNTH_BLOCK);
    }
}
