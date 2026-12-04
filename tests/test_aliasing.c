/* test_aliasing.c — aliasing of whole engines on high notes: what a harmonic sound has between its harmonics, below
 * 10 kHz, is what folded back. Covers the engines whose oscillators or non-linearities have no such test of their
 * own (osc, wt, the ladder's drive, the distortions and the pianos have): va, mono and fm6.
 * Criterion (docs/decisions.md): aliases below 10 kHz under -50 dB. The cases over it are held at their measured
 * level: fm6 with its oversampling off, and its feedback at 7 (the loop's own oscillation, not a fold). */
#include <math.h>
#include <stdlib.h>

#include "engines/fm6.h"
#include "engines/mono.h"
#include "engines/va.h"
#include "mod/params.h"
#include "test.h"

#define SR 48000.0f
#define N_FFT 32768
#define FMAX 10000.0f

static const param_desc_t *table;
static void setp(int id, float v) { synth_set_param(synth_default(), id, param_to_norm(&table[id], v)); }

static void engine(synth_engine_t e, const param_desc_t *params)
{
    synth_init(synth_default(), SR);
    synth_set_engine(synth_default(), e);
    table = params;
}

/* one voice, no drift, no detune, the filter wide open: a strictly periodic sound */
static void va(void)
{
    engine(SYNTH_ENGINE_VA, va_params);
    setp(VA_P_OSC2_LEVEL, 0.0f), setp(VA_P_OSC2_DETUNE, 0.0f);
    setp(VA_P_CUTOFF, 20000.0f);
    setp(VA_P_DRIFT, 0.0f), setp(VA_P_TOLERANCE, 0.0f), setp(VA_P_JITTER, 0.0f), setp(VA_P_SPREAD, 0.0f);
    setp(VA_P_LFO2_DETUNE, 0.0f), setp(VA_P_LFO3_DETUNE, 0.0f), setp(VA_P_LFO4_DETUNE, 0.0f);
}

static void mono(void)
{
    engine(SYNTH_ENGINE_MONO, mono_params);
    setp(MONO_P_OSC2_LEVEL, 0.0f), setp(MONO_P_OSC3_LEVEL, 0.0f);
    setp(MONO_P_CUTOFF, 18000.0f);
    setp(MONO_P_DRIFT, 0.0f), setp(MONO_P_TOLERANCE, 0.0f), setp(MONO_P_JITTER, 0.0f);
}

static void fm6(void) { engine(SYNTH_ENGINE_FM6, fm6_params); }

/* the note held, measured after the attack; f0: the period of the whole sound */
static float alias_db(int note, float f0, float *L, float *R, float *db)
{
    const int n = 48000;
    t_midi3(0x90, (uint8_t)note, 110);
    t_render(L, R, n);
    CHECK(all_finite_bounded(L, n, 4.0f), "aliasing case: NaN or unbounded");
    return t_inharmonic_db(L + 9600, N_FFT, f0, SR, FMAX, db);
}

static float hz(int note) { return 440.0f * powf(2.0f, (float)(note - 69) / 12.0f); }

void suite_aliasing(void)
{
    const int n = 48000;
    float *L = malloc(sizeof(float) * (size_t)n), *R = malloc(sizeof(float) * (size_t)n);
    float *db = malloc(sizeof(float) * (N_FFT / 2 + 1));
    float a;

#define CASE(name, note, f0, limit)                                                                 \
    a = alias_db(note, f0, L, R, db);                                                               \
    printf("  aliasing %-28s at %6.0f Hz: %6.1f dB\n", name, (double)hz(note), (double)a);          \
    CHECK(a < (limit), "%s: aliasing at %.1f dB (limit %.0f)", name, (double)a, (double)(limit))

    va(), setp(VA_P_OSC1_WAVE, 1.0f);
    CASE("va saw", 96, hz(96), -50.0f);
    va(), setp(VA_P_OSC1_WAVE, 2.0f), setp(VA_P_OSC1_PW, 0.2f);
    CASE("va pulse 20 %", 96, hz(96), -50.0f);
    va(), setp(VA_P_OSC1_WAVE, 3.0f);
    CASE("va triangle", 96, hz(96), -50.0f);
    va(), setp(VA_P_OSC1_WAVE, 1.0f), setp(VA_P_OSC1_SYNC, 1.0f), setp(VA_P_OSC1_SEMI, 7.0f);
    CASE("va saw synced a fifth up", 84, hz(84), -50.0f);
    /* (poly-mod is not measured this way: an exponential pitch modulation moves the sound's own pitch off the note) */
    va(), setp(VA_P_OSC1_WAVE, 1.0f), setp(VA_P_FILTER_MODE, 0.0f), setp(VA_P_RESO, 0.9f), setp(VA_P_CUTOFF, 3000.0f);
    CASE("va saw, resonant filter", 96, hz(96), -50.0f);

    mono(), setp(MONO_P_MIX_DRIVE, 0.0f);
    CASE("mono saw, clean mixer", 96, hz(96), -50.0f);
    /* over the criterion, measured and held where they are (docs/decisions.md, "Aliasing found by the engine suite"):
     * at 1x the saturation folds; from 2x (the default) what is left is the oscillator's own residue (-53 dB above),
     * which the saturation brings 8 dB closer to a fundamental it compresses: 4x does not lower it */
    mono(), setp(MONO_P_MIX_DRIVE, 1.0f);
    CASE("mono saw, mixer overdriven", 96, hz(96), -42.0f);
    mono(), setp(MONO_P_MIX_DRIVE, 1.0f), setp(MONO_P_OVERSAMPLE, 0.0f);
    CASE("mono saw, overdriven, 1x", 96, hz(96), -20.0f);
    mono(), setp(MONO_P_MIX_DRIVE, 1.0f), setp(MONO_P_OVERSAMPLE, 2.0f);
    CASE("mono saw, overdriven, 4x", 96, hz(96), -42.0f);

    /* algorithm 1: operator 2 modulates operator 1 (its level is the index); 32: six carriers, feedback on the 6th */
    fm6();
    CASE("fm6 sine", 96, hz(96), -50.0f);
    fm6(), setp(FM6_OP(1, FM6_LEVEL), 80.0f);
    CASE("fm6 2 ops, modulator at 80", 96, hz(96), -50.0f);
    /* phase modulation is not band-limited: at the sample rate (oversample off, as the instrument it follows ran)
     * the sidebands fold; by default this note's operators run at twice the rate */
    fm6(), setp(FM6_OP(1, FM6_LEVEL), 99.0f);
    CASE("fm6 2 ops, modulator at 99", 96, hz(96), -50.0f);
    fm6(), setp(FM6_OP(1, FM6_LEVEL), 99.0f), setp(FM6_P_OVERSAMPLE, 0.0f);
    CASE("fm6 2 ops, at 99, oversample off", 96, hz(96), -38.0f);
    /* feedback 7 on a full-level operator: the averaged loop oscillates by itself at a third of the base rate and
     * turns chaotic around it, at any rate: not a fold, and part of the setting's sound; held where it is */
    fm6(), setp(FM6_P_ALGORITHM, 32.0f), setp(FM6_OP(0, FM6_LEVEL), 0.0f), setp(FM6_OP(5, FM6_LEVEL), 99.0f),
        setp(FM6_P_FEEDBACK, 7.0f);
    CASE("fm6 feedback 7", 96, hz(96), -32.0f);
    fm6(), setp(FM6_P_ALGORITHM, 32.0f), setp(FM6_OP(0, FM6_LEVEL), 0.0f), setp(FM6_OP(5, FM6_LEVEL), 99.0f),
        setp(FM6_P_FEEDBACK, 6.0f);
    CASE("fm6 feedback 6", 96, hz(96), -50.0f);
#undef CASE

    free(L), free(R), free(db);
}
