/* test_voicemod.c — per-voice modulation and what rides on it: comb filter (peaks at the multiples of f, hollow
 * version at the odd multiples of f/2, bounded at full feedback with a fast-moving tuning), just intonation
 * (exact 5/4 third), concert pitch (A4 = 432 Hz), the output filter (by hand, by a macro and by an LFO route), the crush, the Fourier and Wiener LFO shapes, MPE (a channel's bend moves
 * only its own note), per-voice LFO (vibrato) and per-voice
 * MSEG (level envelope). */
#include <math.h>
#include <stdlib.h>

#include "engines/micro.h"
#include "filter/comb.h"
#include "global_params.h"
#include "mod/partmod.h"
#include "synth.h"
#include "synth_probe.h"
#include "test.h"

#define SR 48000.0f
#define N 48000
#define NFFT 32768

static float L[N], R[N], X[N], db[NFFT / 2 + 1];

static void midi3(uint8_t a, uint8_t b, uint8_t c)
{
    const uint8_t m[3] = {a, b, c};
    synth_midi(synth_default(), m, 3, 0);
}
static void render(int n)
{
    for (int i = 0; i < n; i += 256)
        synth_render(synth_default(), L + i, R + i, n - i < 256 ? n - i : 256);
}
static void setg(int id, float v) { synth_set_param(synth_default(), id, param_to_norm(synth_global_param(id - SYNTH_PARAM_GLOBAL), v)); }
static void setpart(int id, float v) { synth_set_param(synth_default(), id, param_to_norm(synth_part_param_info(id - SYNTH_PART_PARAM), v)); }
static void setmod(int i, float v) { synth_set_param(synth_default(), SYNTH_MOD_PARAM + i, param_to_norm(synth_mod_param_info(i), v)); }

static float level_at(const float *x, float f)
{
    const int k = (int)(f * NFFT / SR + 0.5f);
    float m = -400.0f;
    for (int d = -2; d <= 2; d++)
        m = fmaxf(m, db[k + d]);
    (void)x;
    return m;
}

static void sine_sustain(void)
{
    synth_init(synth_default(), SR);
    synth_set_engine(synth_default(), SYNTH_ENGINE_MICRO);
    synth_set_param(synth_default(), MICRO_P_SUSTAIN, 1.0f);
}

/* a note's envelope in beats follows the tempo: one beat at 120 bpm is half a second */
static void vmseg_in_beats(void)
{
    static voicemod_cfg_t c;
    static voicemod_t m;
    c.shape.count = 2;
    c.shape.sustain = c.shape.loop_start = c.shape.loop_end = -1;
    c.shape.mode = MSEG_ONESHOT;
    c.shape.level[0] = 0.0f, c.shape.level[1] = 1.0f, c.shape.time[1] = 1.0f;
    c.src[0] = VM_SRC_MSEG, c.dst[0] = VM_LEVEL, c.offset[0] = 0.0f, c.slope[0] = 1.0f, c.routes = 1;
    c.dt = (float)SYNTH_BLOCK / SR, c.beats_per_s = 2.0f;
    float at[2];
    for (int sync = 0; sync < 2; sync++) {
        c.mseg_sync = sync;
        voicemod_init(&m, 1u);
        voicemod_start(&m, &c, 60, 1.0f, 1);
        for (int b = 0; b < (int)(0.25f * SR) / SYNTH_BLOCK; b++)
            voicemod_block(&m, &c);
        at[sync] = m.src[VM_SRC_MSEG];
    }
    CHECK(fabsf(at[0] - 0.25f) < 0.02f && fabsf(at[1] - 0.5f) < 0.02f, "note envelope after 0.25 s: %.3f in seconds, %.3f in beats",
          (double)at[0], (double)at[1]);
}

void suite_voicemod(void)
{
    vmseg_in_beats();
    /* comb on white noise: peaks at k x 500 Hz, troughs between; hollow: peaks at 250, 750 */
    static comb_t c;
    for (int neg = 0; neg < 2; neg++) {
        uint32_t rng = dsp_seed(3u);
        comb_init(&c, SR);
        for (int i = 0; i < N; i += 32) {
            float blk[32];
            for (int j = 0; j < 32; j++)
                blk[j] = dsp_rand_bipolar(&rng);
            comb_set(&c, 500.0f, neg ? -0.9f : 0.9f, 0.0f);
            comb_process(&c, blk, X + i, 32);
        }
        spectrum_db(X + 8192, NFFT, db);
        const float peak = level_at(X, neg ? 750.0f : 1000.0f), trough = level_at(X, neg ? 1000.0f : 750.0f);
        CHECK(peak - trough > 15.0f, "comb%s: peak %.1f dB, trough %.1f dB", neg ? "_neg" : "", (double)peak, (double)trough);
    }
    comb_init(&c, SR);
    uint32_t rng = dsp_seed(5u);
    for (int i = 0; i < N; i += 32) { /* full feedback, tuning sweeping 3 octaves at 7 Hz */
        float blk[32];
        for (int j = 0; j < 32; j++)
            blk[j] = dsp_rand_bipolar(&rng);
        comb_set(&c, 200.0f * powf(8.0f, 0.5f + 0.5f * sinf(6.2831853f * 7.0f * (float)i / SR)), 0.98f, 0.2f);
        comb_process(&c, blk, X + i, 32);
    }
    CHECK(all_finite_bounded(X, N, 4.0f), "comb: unbounded with full feedback and a moving tuning (max %g)",
          (double)max_abs(X, N));

    /* the tuning gliding down through the octave fold (~95 Hz at 48 kHz: the delay halves), over 2 s: no chirp, the
     * largest second difference at the fold stays within a few times the steady comb's (the two delays crossfaded over
     * a block: 2.8 times; a glide over the block swept the read head across half the line: 18 times) */
    {
        enum { M = 96000 };
        comb_init(&c, SR);
        float worst = 0.0f, steady = 0.0f, after = 0.0f, p1 = 0.0f, p2 = 0.0f;
        for (int i = 0; i < M; i += 32) {
            float blk[32], y[32];
            for (int j = 0; j < 32; j++)
                blk[j] = 0.2f * sinf(6.2831853f * 330.0f * (float)(i + j) / SR);
            comb_set(&c, 110.0f - 30.0f * (float)i / (float)M, 0.6f, 0.3f); /* 110 -> 80 Hz: the fold at 94.5 Hz */
            comb_process(&c, blk, y, 32);
            for (int j = 0; j < 32; j++) {
                const float d2 = fabsf(y[j] - 2.0f * p1 + p2);
                p2 = p1, p1 = y[j];
                if (i > 4800 && i < 40000)
                    steady = fmaxf(steady, d2);
                else if (i >= 49000 && i < 50500) /* the fold: block 1552 */
                    worst = fmaxf(worst, d2);
                else if (i >= 60000)
                    after = fmaxf(after, d2);
            }
        }
        printf("  comb through its octave fold: largest second difference %.4f (before %.4f, after %.4f)\n",
               (double)worst, (double)steady, (double)after);
        CHECK(worst < 4.0f * fmaxf(steady, after), "comb: crossing the octave fold chirps (%.4f against %.4f, %.4f)",
              (double)worst, (double)steady, (double)after);
    }

    /* just intonation from C: E4 is exactly 5/4 of C4 */
    sine_sustain();
    setg(SYNTH_PARAM_TUNING, 1.0f); /* just */
    midi3(0x90, 64, 100);
    render(N);
    float f = estimate_freq(L + 4800, N - 4800, SR);
    const float expect = 261.6256f * 1.25f;
    CHECK(fabsf(f - expect) < 0.05f, "just intonation: E4 = %.3f Hz, expected %.3f", (double)f, (double)expect);

    /* concert pitch: A4 at 432 Hz, in equal temperament and on top of just intonation (E4 = 5/4 of C4 still) */
    for (int just = 0; just < 2; just++) {
        sine_sustain();
        setg(SYNTH_PARAM_A4_HZ, 432.0f);
        setg(SYNTH_PARAM_TUNING, (float)just);
        midi3(0x90, just ? 64 : 69, 100);
        render(N);
        f = estimate_freq(L + 4800, N - 4800, SR);
        const float want = just ? 261.6256f * (432.0f / 440.0f) * 1.25f : 432.0f;
        CHECK(fabsf(f - want) < 0.05f, "a4_hz 432 (%s): %.3f Hz, expected %.3f", just ? "just" : "equal", (double)f,
              (double)want);
    }

    /* output filter: off leaves the sound alone; a low-pass at 200 Hz takes an A5 down by more than 20 dB, a
     * high-pass at 4 kHz an A3; a macro moving its cutoff from 20 kHz to 200 Hz does the same */
    {
        float lvl[4];
        for (int k = 0; k < 4; k++) {
            sine_sustain();
            if (k == 1) setg(SYNTH_PARAM_OUT_FILTER, 1.0f), setg(SYNTH_PARAM_OUT_CUTOFF, 200.0f);
            if (k == 2) setg(SYNTH_PARAM_OUT_FILTER, 2.0f), setg(SYNTH_PARAM_OUT_CUTOFF, 4000.0f);
            if (k == 3) {
                setg(SYNTH_PARAM_OUT_FILTER, 1.0f);
                setmod(PM_MAP(0, PM_M_MACRO), 1.0f);
                setmod(PM_MAP(0, PM_M_DST), (float)(SYNTH_PARAM_OUT_CUTOFF + 1));
                setmod(PM_MAP(0, PM_M_FROM), 1.0f);
                setmod(PM_MAP(0, PM_M_TO), param_to_norm(synth_global_param(SYNTH_PARAM_OUT_CUTOFF - SYNTH_PARAM_GLOBAL), 200.0f));
                setmod(PM_MACRO(0), 1.0f);
            }
            midi3(0x90, k == 2 ? 57 : 81, 100);
            render(24000);
            lvl[k] = rms(L + 12000, 12000);
        }
        sine_sustain();
        midi3(0x90, 57, 100);
        render(24000);
        const float a3 = rms(L + 12000, 12000);
        CHECK(lvl[1] < 0.1f * lvl[0] && lvl[2] < 0.1f * a3 && lvl[3] < 0.1f * lvl[0],
              "output filter: A5 %.4f, low-passed %.4f, A3 %.4f high-passed %.4f, by a macro %.4f", (double)lvl[0],
              (double)lvl[1], (double)a3, (double)lvl[2], (double)lvl[3]);
    }

    /* a route moves an effect: a square part LFO at 2 Hz on the output filter's cutoff (low-pass at 200 Hz) makes
     * an A5 pump between muffled and open, 4 times a second */
    {
        sine_sustain();
        setg(SYNTH_PARAM_OUT_FILTER, 1.0f);
        setg(SYNTH_PARAM_OUT_CUTOFF, 200.0f);
        setmod(PM_LFO(0, PM_LFO_RATE), 2.0f);
        setmod(PM_LFO(0, PM_LFO_WAVE), 3.0f); /* square */
        setmod(PM_ROUTE(0, PM_R_SRC), (float)PM_SRC_LFO1);
        setmod(PM_ROUTE(0, PM_R_DST), (float)(SYNTH_PARAM_OUT_CUTOFF + 1));
        { /* the cutoff swings 0.5 of its range either way from 200 Hz */
            const param_desc_t *oc = synth_global_param(SYNTH_PARAM_OUT_CUTOFF - SYNTH_PARAM_GLOBAL);
            const float b = param_to_norm(oc, 200.0f);
            setmod(PM_ROUTE(0, PM_R_FROM), b - 0.5f);
            setmod(PM_ROUTE_TO(0), b + 0.5f);
        }
        midi3(0x90, 81, 100);
        render(N);
        float lo = 1e9f, hi = 0.0f;
        for (int w = 4800; w + 2400 <= N; w += 2400) {
            const float r = rms(L + w, 2400);
            lo = fminf(lo, r), hi = fmaxf(hi, r);
        }
        CHECK(hi > 10.0f * lo, "route on the output filter: level %.4f .. %.4f, no pumping", (double)lo, (double)hi);
        setmod(PM_ROUTE(0, PM_R_SRC), 0.0f);
        setmod(PM_ROUTE(0, PM_R_DST), 0.0f);
        setmod(PM_ROUTE(0, PM_R_FROM), 0.0f);
        setmod(PM_ROUTE_TO(0), 0.0f);
    }

    /* crush: at 2 kHz an A5 (880 Hz) folds back to 1120 Hz; at 3 bits it gains odd harmonics (2640 Hz) */
    {
        float img[2], h3[2];
        for (int k = 0; k < 2; k++) {
            sine_sustain();
            if (k) setg(SYNTH_PARAM_CRUSH_RATE, 2000.0f);
            midi3(0x90, 81, 100);
            render(N);
            spectrum_db(L + 9600, NFFT, db);
            img[k] = level_at(L, 1120.0f);
        }
        for (int k = 0; k < 2; k++) {
            sine_sustain();
            if (k) setg(SYNTH_PARAM_CRUSH_BITS, 3.0f);
            midi3(0x90, 81, 100);
            render(N);
            spectrum_db(L + 9600, NFFT, db);
            h3[k] = level_at(L, 2640.0f);
        }
        CHECK(img[1] > img[0] + 30.0f && h3[1] > h3[0] + 30.0f, "crush: image at 1120 Hz %.1f -> %.1f dB, 3rd harmonic %.1f -> %.1f dB",
              (double)img[0], (double)img[1], (double)h3[0], (double)h3[1]);
    }

    /* MPE: the bend on channel 2 moves only the note on channel 2 (range 2 st: half bend = 1 st) */
    sine_sustain();
    setpart(SYNTH_PART_MPE, 1.0f);
    setpart(SYNTH_PART_MPE_BEND, 2.0f);
    midi3(0x91, 69, 100);       /* A4 on channel 2 */
    midi3(0x92, 76, 100);       /* E5 on channel 3 */
    midi3(0xE1, 0x00, 0x60);    /* channel 2: bend +0.5 */
    render(N);
    spectrum_db(L + 9600, NFFT, db);
    const float a_bent = level_at(L, 466.16f), a_plain = level_at(L, 440.0f), e5 = level_at(L, 659.26f);
    CHECK(a_bent > a_plain + 40.0f && e5 > a_plain + 40.0f, "MPE: 466 Hz %.1f dB, 440 Hz %.1f dB, E5 %.1f dB",
          (double)a_bent, (double)a_plain, (double)e5);

    /* MPE, two fingers on the same key (channels 2 and 3): lifting the first leaves the second sounding */
    sine_sustain();
    setpart(SYNTH_PART_MPE, 1.0f);
    midi3(0x91, 69, 100);
    midi3(0x92, 69, 100);
    render(N / 2);
    const float both = rms(L + N / 4, N / 4);
    midi3(0x81, 69, 0);
    render(N / 2);
    const float one = rms(L + N / 4, N / 4);
    midi3(0x82, 69, 0);
    render(N);
    const float none = rms(L + N / 2, N / 2);
    CHECK(one > 0.5f * both && none < 0.01f * both, "MPE same key: %.4f with both, %.4f after the first lifts, %.5f after both",
          (double)both, (double)one, (double)none);

    /* CC 120 (all sound off) also forgets the held notes: a latched arpeggio stops for good */
    sine_sustain();
    setpart(SYNTH_PART_ARP, 1.0f);
    setpart(SYNTH_PART_ARP_HOLD, 1.0f);
    midi3(0x90, 60, 100);
    midi3(0x90, 64, 100);
    render(N / 2);
    const float arp = rms(L, N / 2);
    midi3(0xB0, 120, 0);
    render(N);
    const float after = rms(L + N / 4, N - N / 4);
    CHECK(arp > 0.01f && after < 1e-4f, "CC 120: a latched arpeggio goes on (%.5f, was %.4f)", (double)after, (double)arp);

    /* Fourier LFO shape: b1 = 1 is a sine; a2 alone is a cosine at twice the rate; any coefficients stay in -1..1 */
    {
        float c[2 * VM_FOURIER_H] = {0};
        c[1] = 1.0f;
        float err = 0.0f;
        for (int i = 0; i < 64; i++)
            err = fmaxf(err, fabsf(voicemod_fourier(c, (float)i / 64.0f) - fm_sin((float)i / 64.0f)));
        CHECK(err < 1e-6f, "fourier b1 = 1: off a sine by %g", (double)err);
        c[1] = 0.0f, c[2] = 1.0f;
        CHECK(fabsf(voicemod_fourier(c, 0.0f) - 1.0f) < 1e-3f && fabsf(voicemod_fourier(c, 0.25f) + 1.0f) < 1e-3f,
              "fourier a2: %g at 0, %g at 1/4", (double)voicemod_fourier(c, 0.0f), (double)voicemod_fourier(c, 0.25f));
        uint32_t r = dsp_seed(9u);
        float peak = 0.0f;
        for (int t = 0; t < 50; t++) {
            for (int k = 0; k < 2 * VM_FOURIER_H; k++)
                c[k] = dsp_rand_bipolar(&r);
            for (int i = 0; i < 256; i++)
                peak = fmaxf(peak, fabsf(voicemod_fourier(c, (float)i / 256.0f)));
        }
        CHECK(peak <= 1.0001f, "fourier with random coefficients: peak %g", (double)peak);
    }

    /* Wiener LFO shape: periodic (the cycle joins), within -1..1, centred, and not a plain sine */
    {
        float w[VM_WIENER_N];
        voicemod_wiener_build(w, 7u);
        float peak = 0.0f, mean = 0.0f, jump = fabsf(voicemod_wiener(w, 0.999f) - voicemod_wiener(w, 0.0f));
        for (int i = 0; i < 512; i++) {
            const float v = voicemod_wiener(w, (float)i / 512.0f);
            peak = fmaxf(peak, fabsf(v));
            mean += v / 512.0f;
        }
        CHECK(peak <= 1.0001f && peak > 0.9f && fabsf(mean) < 0.1f && jump < 0.2f,
              "wiener shape: peak %g, mean %g, jump at the turn %g", (double)peak, (double)mean, (double)jump);
    }

    /* per-voice LFO on pitch: vibrato of +/- 0.12 st at 5 Hz */
    sine_sustain();
    setmod(PM_VLFO(PM_VLFO_RATE), 5.0f);
    setmod(PM_VROUTE(0, PM_VR_SRC), (float)VM_SRC_LFO);
    setmod(PM_VROUTE(0, PM_VR_DST), (float)VM_PITCH);
    setmod(PM_VROUTE(0, PM_VR_FROM), -0.01f);
    setmod(PM_VROUTE_TO(0), 0.01f);
    midi3(0x90, 69, 100);
    render(N);
    float lo = 1e9f, hi = 0.0f;
    for (int i = 4800; i + 1920 <= N; i += 960) {
        const float fi = estimate_freq(L + i, 1920, SR);
        lo = fminf(lo, fi), hi = fmaxf(hi, fi);
    }
    CHECK(hi - lo > 3.0f && hi - lo < 9.0f, "per-voice vibrato: %.2f .. %.2f Hz", (double)lo, (double)hi);

    /* per-voice LFO on pan (micro mixes its own voices): the pan glides across each block, the pan angle
     * atan(|R| / |L|) does not jump at the blocks' edges */
    sine_sustain();
    setmod(PM_VLFO(PM_VLFO_RATE), 8.0f);
    setmod(PM_VROUTE(0, PM_VR_SRC), (float)VM_SRC_LFO);
    setmod(PM_VROUTE(0, PM_VR_DST), (float)VM_PAN);
    setmod(PM_VROUTE(0, PM_VR_FROM), -1.0f);
    setmod(PM_VROUTE_TO(0), 1.0f);
    midi3(0x90, 69, 100);
    render(N);
    {
        float worst = 0.0f, prev = -1.0f;
        for (int i = 4800; i < N; i++) {
            if (fabsf(L[i]) + fabsf(R[i]) < 0.02f) {
                prev = -1.0f;
                continue;
            }
            const float th = atan2f(fabsf(R[i]), fabsf(L[i]));
            if (prev >= 0.0f)
                worst = fmaxf(worst, fabsf(th - prev));
            prev = th;
        }
        printf("  micro per-voice LFO -> pan: largest move of the pan angle in one sample %.5f rad\n", (double)worst);
        CHECK(worst < 0.006f, "micro per-voice pan: steps at the blocks' edges (%.5f rad in one sample)", (double)worst);
    }

    /* per-voice MSEG on level: from -24 dB up to 0 dB over 1 s */
    sine_sustain();
    setmod(PM_VMSEG(PM_MSEG_POINTS), 2.0f);
    setmod(PM_VMSEG(PM_MSEG_SUSTAIN), 0.0f);
    setmod(PM_VMSEG_PT(0, PM_PT_LEVEL), 0.0f);
    setmod(PM_VMSEG_PT(1, PM_PT_LEVEL), 1.0f);
    setmod(PM_VMSEG_PT(1, PM_PT_TIME), 1.0f);
    setmod(PM_VROUTE(0, PM_VR_SRC), (float)VM_SRC_MSEG);
    setmod(PM_VROUTE(0, PM_VR_DST), (float)VM_LEVEL);
    setmod(PM_VROUTE(0, PM_VR_FROM), 0.0f);
    setmod(PM_VROUTE_TO(0), 1.0f);
    setmod(PM_VROUTE(1, PM_VR_SRC), (float)VM_SRC_NONE);
    synth_set_param(synth_default(), MICRO_P_VOLUME, param_to_norm(&micro_params[MICRO_P_VOLUME], -24.0f));
    midi3(0x90, 69, 100);
    render(N);
    const float early = rms(L + 2400, 2400), late = rms(L + N - 2400, 2400);
    CHECK(late > 8.0f * early, "per-voice MSEG level: %.4f -> %.4f", (double)early, (double)late);

    /* the display probe: the per-note envelope, 1 s long, is half way after 0.5 s and idle once done; nothing
     * runs on the part's envelopes before a note */
    sine_sustain();
    setmod(PM_VMSEG(PM_MSEG_POINTS), 2.0f);
    setmod(PM_VMSEG(PM_MSEG_SUSTAIN), -1.0f);
    setmod(PM_VMSEG_PT(1, PM_PT_TIME), 1.0f);
    setmod(PM_VROUTE(0, PM_VR_SRC), (float)VM_SRC_MSEG);
    setmod(PM_VROUTE(0, PM_VR_DST), (float)VM_LEVEL);
    setmod(PM_VROUTE(0, PM_VR_FROM), 0.0f);
    setmod(PM_VROUTE_TO(0), 0.5f);
    const float idle = synth_probe_mseg(synth_default(), 0, 0);
    midi3(0x90, 69, 100);
    render(24000);
    const float half = synth_probe_mseg(synth_default(), 0, 2);
    render(N);
    const float done = synth_probe_mseg(synth_default(), 0, 2);
    CHECK(idle < 0.0f && fabsf(half - 0.5f) < 0.02f && done < 0.0f, "mseg probe: idle %g, at 0.5 s %g, done %g",
          (double)idle, (double)half, (double)done);

    /* the source probe: a macro reads back its value once it has glided there; nothing out of range */
    setmod(PM_MACRO(0), 0.7f);
    render(N);
    const float mac = synth_probe_source(synth_default(), 0, PM_SRC_MACRO1);
    CHECK(fabsf(mac - 0.7f) < 0.01f && synth_probe_source(synth_default(), 0, PM_SRC_COUNT) == 0.0f, "source probe: macro 1 %g", (double)mac);
    setmod(PM_MACRO(0), 0.0f);
}
