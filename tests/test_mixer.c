/* test_mixer.c — the mixer around the parts (dsp/mix/mixer.h, synth_mixer_attach): at its defaults the sound is the
 * one without it; a strip's rack acts on its part only; a strip sent to a bus follows the bus's level and mute; a
 * send adds the part to a bus; a bus's rack acts on what it got; a compressor keyed on another part ducks (the key
 * taken before that part's fader); synth_init puts it back to its defaults; deterministic and finite. Uses the micro
 * engine (pure sines) so each part can be told apart in the spectrum. */
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "engines/micro.h"
#include "global_params.h"
#include "mix/mixer.h"
#include "synth.h"
#include "test.h"

#define SR 48000.0f
#define N 24000
#define NFFT 16384

static float L[N], R[N], L2[N], R2[N], db[NFFT / 2 + 1];
static void *mix_mem;

static void part_set(int part, int id, float physical)
{
    const param_desc_t *d = id >= SYNTH_PART_PARAM ? synth_part_param_info(id - SYNTH_PART_PARAM) : &micro_params[id];
    synth_part_param(synth_default(), part, id, param_to_norm(d, physical));
}

static void mix_set(int channel, int id, float physical)
{
    const param_desc_t *d = id >= SYNTH_MIX_PARAM ? &mixer_params[id - SYNTH_MIX_PARAM]
                                                  : synth_global_param(id - SYNTH_PARAM_GLOBAL);
    synth_mix_param(synth_default(), channel, id, param_to_norm(d, physical));
}

static float level_at(const float *x, float f)
{
    spectrum_db(x + 4000, NFFT, db);
    const int k = (int)(f * NFFT / SR + 0.5f);
    float m = -400.0f;
    for (int d = -3; d <= 3; d++)
        m = fmaxf(m, db[k + d]);
    return m;
}

/* two sine parts held: part 0 at 440 Hz (channel 1), part 1 at 880 Hz (channel 2); the mixer attached or not */
static void two_parts(int with_mixer)
{
    synth_t *s = synth_default();
    synth_mixer_attach(s, NULL, 0);
    synth_init(s, SR);
    if (with_mixer)
        CHECK(synth_mixer_attach(s, mix_mem, synth_mixer_size()) == 1, "mixer: not attached");
    for (int k = 0; k < 2; k++) {
        synth_part_engine(s, k, SYNTH_ENGINE_MICRO);
        part_set(k, SYNTH_PART_CHANNEL, (float)(k + 1));
        part_set(k, MICRO_P_SUSTAIN, 1.0f);
    }
}

static void play(float *l, float *r)
{
    t_midi3(0x90, 69, 100);
    t_midi3(0x91, 81, 100);
    t_render(l, r, N);
}

void suite_mixer(void)
{
    mix_mem = aligned_alloc(16, (synth_mixer_size() + 15u) & ~(size_t)15u);
    CHECK(mix_mem != NULL, "mixer: no memory for the test");
    if (!mix_mem)
        return;
    printf("  mixer: %.1f MB for %d strips and %d buses\n", (double)synth_mixer_size() / 1048576.0, SYNTH_PARTS, SYNTH_MIX_BUSES);
    CHECK(synth_mixer_attach(synth_default(), mix_mem, synth_mixer_size() - 16) == 0, "mixer: attached in too little memory");

    /* at its defaults: the sound without it (a send below 1 too: part of the part around the effects) */
    for (int pass = 0; pass < 2; pass++) {
        two_parts(pass);
        part_set(1, SYNTH_PART_FX_SEND, 0.4f);
        part_set(0, SYNTH_PART_PAN, -0.5f);
        synth_set_param(synth_default(), SYNTH_PARAM_REVERB_MIX, 0.3f);
        play(pass ? L2 : L, pass ? R2 : R);
    }
    float diff = 0.0f, peak = 0.0f;
    for (int i = 0; i < N; i++) {
        diff = fmaxf(diff, fmaxf(fabsf(L[i] - L2[i]), fabsf(R[i] - R2[i])));
        peak = fmaxf(peak, fabsf(L[i]));
    }
    CHECK(peak > 0.01f && diff < 1e-6f, "mixer at its defaults: differs by %g from the synth without it (peak %g)",
          (double)diff, (double)peak);
    const float a440 = level_at(L2, 440.0f);
    two_parts(1);
    play(L, R);
    const float b440 = level_at(L, 440.0f), b880 = level_at(L, 880.0f);
    (void)a440;

    /* a strip's rack: its gain turns its part down, not the other */
    two_parts(1);
    mix_set(SYNTH_MIX_STRIP(0), SYNTH_PARAM_GAIN_DB, -12.0f);
    play(L, R);
    CHECK(fabsf(level_at(L, 440.0f) - (b440 - 12.0f)) < 0.3f && fabsf(level_at(L, 880.0f) - b880) < 0.1f,
          "strip gain -12 dB: 440 Hz %.1f dB (was %.1f), 880 Hz %.1f dB (was %.1f)", (double)level_at(L, 440.0f),
          (double)b440, (double)level_at(L, 880.0f), (double)b880);
    /* synth_init: back to the defaults */
    synth_init(synth_default(), SR);
    for (int k = 0; k < 2; k++) {
        synth_part_engine(synth_default(), k, SYNTH_ENGINE_MICRO);
        part_set(k, SYNTH_PART_CHANNEL, (float)(k + 1));
        part_set(k, MICRO_P_SUSTAIN, 1.0f);
    }
    play(L, R);
    CHECK(fabsf(level_at(L, 440.0f) - b440) < 0.1f, "mixer after synth_init: 440 Hz %.1f dB (%.1f at the defaults)",
          (double)level_at(L, 440.0f), (double)b440);

    /* a strip to a bus: it follows the bus's level, then its mute; the other part stays */
    two_parts(1);
    mix_set(SYNTH_MIX_STRIP(1), SYNTH_MIX_OUT, 2.0f);
    mix_set(SYNTH_MIX_BUS(1), SYNTH_MIX_LEVEL, -6.0f);
    play(L, R);
    CHECK(fabsf(level_at(L, 880.0f) - (b880 - 6.0f)) < 0.3f && fabsf(level_at(L, 440.0f) - b440) < 0.1f,
          "strip to a bus at -6 dB: 880 Hz %.1f dB (was %.1f), 440 Hz %.1f dB (was %.1f)", (double)level_at(L, 880.0f),
          (double)b880, (double)level_at(L, 440.0f), (double)b440);
    two_parts(1);
    mix_set(SYNTH_MIX_STRIP(1), SYNTH_MIX_OUT, 2.0f);
    mix_set(SYNTH_MIX_BUS(1), SYNTH_MIX_MUTE, 1.0f);
    play(L, R);
    CHECK(level_at(L, 880.0f) < b880 - 80.0f && fabsf(level_at(L, 440.0f) - b440) < 0.1f,
          "bus muted: 880 Hz %.1f dB (was %.1f), 440 Hz %.1f dB", (double)level_at(L, 880.0f), (double)b880,
          (double)level_at(L, 440.0f));

    /* a send: half of part 0 into bus 3 on top of its own way to the master (+3.5 dB), then the bus's rack: -12 dB
     * on the half (1 + 0.5 / 4: +1.0 dB) */
    two_parts(1);
    mix_set(SYNTH_MIX_STRIP(0), SYNTH_MIX_SEND_1 + 2, 0.5f);
    play(L, R);
    CHECK(fabsf(level_at(L, 440.0f) - (b440 + 3.52f)) < 0.2f && fabsf(level_at(L, 880.0f) - b880) < 0.1f,
          "send 0.5: 440 Hz %.2f dB over (3.52 expected)", (double)(level_at(L, 440.0f) - b440));
    two_parts(1);
    mix_set(SYNTH_MIX_STRIP(0), SYNTH_MIX_SEND_1 + 2, 0.5f);
    mix_set(SYNTH_MIX_BUS(2), SYNTH_PARAM_GAIN_DB, -12.04f);
    play(L, R);
    CHECK(fabsf(level_at(L, 440.0f) - (b440 + 1.02f)) < 0.2f, "send 0.5 into a bus at -12 dB: 440 Hz %.2f dB over (1.02 expected)",
          (double)(level_at(L, 440.0f) - b440));

    /* sidechain: part 0's compressor listens to part 1; part 1 muted at its fader still ducks it (the key is taken
     * before the fader), part 1 not playing leaves it alone */
    float ducked = 0.0f, alone = 0.0f;
    for (int pass = 0; pass < 2; pass++) {
        two_parts(1);
        mix_set(SYNTH_MIX_STRIP(0), SYNTH_MIX_KEY, 2.0f);
        mix_set(SYNTH_MIX_STRIP(0), SYNTH_PARAM_COMP_THRESHOLD, -50.0f);
        mix_set(SYNTH_MIX_STRIP(0), SYNTH_PARAM_COMP_RATIO, 10.0f);
        mix_set(SYNTH_MIX_STRIP(0), SYNTH_PARAM_COMP_AUTO_MAKEUP, 0.0f);
        mix_set(SYNTH_MIX_STRIP(0), SYNTH_PARAM_COMP_SIDECHAIN, 20.0f);
        mix_set(SYNTH_MIX_STRIP(0), SYNTH_PARAM_COMP_MIX, 1.0f);
        part_set(1, SYNTH_PART_MUTE, 1.0f);
        t_midi3(0x90, 69, 100);
        if (pass == 0)
            t_midi3(0x91, 81, 100);
        t_render(L, R, N);
        *(pass ? &alone : &ducked) = level_at(L, 440.0f);
    }
    printf("  mixer, sidechain: 440 Hz at %.1f dB with the key playing, %.1f dB without\n", (double)ducked, (double)alone);
    CHECK(fabsf(alone - b440) < 0.2f && ducked < alone - 10.0f, "sidechain: %.1f dB ducked, %.1f dB alone (%.1f without the compressor)",
          (double)ducked, (double)alone, (double)b440);

    /* a reverb on a bus fed by a send: a tail after the note stops, none without the send; deterministic, finite */
    float tail[2];
    for (int pass = 0; pass < 2; pass++) {
        for (int rep = 0; rep < 2; rep++) {
            two_parts(1);
            mix_set(SYNTH_MIX_BUS(0), SYNTH_PARAM_REVERB_MIX, 1.0f);
            mix_set(SYNTH_MIX_BUS(0), SYNTH_PARAM_REVERB_DECAY, 0.9f);
            if (pass)
                mix_set(SYNTH_MIX_STRIP(0), SYNTH_MIX_SEND_1, 0.5f);
            t_midi3(0x90, 69, 100);
            t_render(rep ? L2 : L, rep ? R2 : R, N / 2);
            t_midi3(0x80, 69, 0);
            t_render((rep ? L2 : L) + N / 2, (rep ? R2 : R) + N / 2, N / 2);
        }
        CHECK(memcmp(L, L2, sizeof L) == 0 && memcmp(R, R2, sizeof R) == 0, "mixer: not deterministic");
        tail[pass] = rms(L + N - 4800, 4800);
        int finite = 1;
        for (int i = 0; i < N; i++)
            finite &= isfinite(L[i]) && isfinite(R[i]);
        CHECK(finite, "mixer: not finite");
    }
    CHECK(tail[1] > 1e-4f && tail[0] < 1e-6f, "reverb on a bus: tail %g with the send, %g without", (double)tail[1], (double)tail[0]);

    /* without a mixer its parameters do nothing; channels and ids that do not exist are ignored */
    two_parts(0);
    mix_set(SYNTH_MIX_STRIP(0), SYNTH_PARAM_GAIN_DB, -12.0f);
    play(L, R);
    CHECK(fabsf(level_at(L, 440.0f) - b440) < 0.1f, "mixer parameter without a mixer: 440 Hz %.1f dB", (double)level_at(L, 440.0f));
    two_parts(1);
    synth_mix_param(synth_default(), 40, SYNTH_PARAM_GAIN_DB, 0.0f);
    synth_mix_param(synth_default(), SYNTH_MIX_BUS(SYNTH_MIX_BUSES), SYNTH_MIX_LEVEL, 0.0f);
    synth_mix_param(synth_default(), SYNTH_MIX_STRIP(0), SYNTH_PARAM_MASTER_DB, 0.0f);
    synth_mix_param(synth_default(), SYNTH_MIX_STRIP(0), SYNTH_PARAM_TUNING, 1.0f);
    synth_mix_param(synth_default(), SYNTH_MIX_STRIP(0), 5000, 1.0f);
    play(L, R);
    CHECK(fabsf(level_at(L, 440.0f) - b440) < 0.1f && fabsf(level_at(L, 880.0f) - b880) < 0.1f,
          "mixer: a parameter that does not exist changed the sound");

    synth_mixer_attach(synth_default(), NULL, 0);
    synth_init(synth_default(), SR);
    free(mix_mem);
}
