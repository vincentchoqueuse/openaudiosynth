/* test_piano.c — the modal piano through the public API: in tune along the keyboard, stiff strings (partials sharpen
 * as Fletcher's k sqrt(1 + B k^2)), the hammer's nonlinearity (a harder blow is louder and brighter, more than in
 * proportion), the double decay, the dampers (and none on the top strings), bounded and deterministic under random
 * settings, and the work saved as a note dies (modes left out). */
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "engines/piano.h"
#include "mod/partmod.h"
#include "synth.h"
#include "test.h"

#define SR 48000.0f

static piano_t engine; /* for the tests that drive the engine directly */

static void set_p(int id, float physical) { synth_set_param(synth_default(), id, param_to_norm(&piano_params[id], physical)); }
static void start(void)
{
    synth_init(synth_default(), SR);
    synth_set_engine(synth_default(), SYNTH_ENGINE_PIANO);
    set_p(PIANO_P_WIDTH, 0.0f);
    set_p(PIANO_P_SOUNDBOARD, 0.0f); /* the strings' own sound; the board has its own test */
    set_p(PIANO_P_BOARD_GRAIN, 0.0f);  /* the smooth model; what makes each key and blow its own: irregular() */
    set_p(PIANO_P_UNISON_SCATTER, 0.0f);
    set_p(PIANO_P_VARIATION, 0.0f);
    set_p(PIANO_P_KEY_SCATTER, 0.0f);
}

/* the frequency of the strongest component of x between lo and hi (a DFT every 0.05 Hz) */
static float peak_between(const float *x, int n, float lo, float hi)
{
    double best = -1.0;
    float at = lo;
    for (float f = lo; f <= hi; f += 0.05f) {
        double a = 0.0, b = 0.0;
        const double w = 6.283185307179586 * (double)f / (double)SR;
        for (int i = 0; i < n; i++)
            a += (double)x[i] * cos(w * (double)i), b += (double)x[i] * sin(w * (double)i);
        if (a * a + b * b > best)
            best = a * a + b * b, at = f;
    }
    return at;
}
static float centroid(const float *x, int n)
{
    double num = 0.0, den = 0.0;
    for (int k = 1; k < 400; k++) {
        const double f = 20.0 * k, w = 6.283185307179586 * f / (double)SR;
        double a = 0.0, b = 0.0;
        for (int i = 0; i < n; i++)
            a += (double)x[i] * cos(w * (double)i), b += (double)x[i] * sin(w * (double)i);
        num += f * sqrt(a * a + b * b), den += sqrt(a * a + b * b);
    }
    return (float)(num / den);
}
static float db(float a, float b) { return 20.0f * log10f(a / b); }

/* the fundamental where it should be, from A0 to C8: at 0.1 % of equal temperament with the stretch off; with it, the
 * bass a few cents low and the treble a few cents high (two recorded grands: -6 to -9 cents at A1, +6 to +7 at C6),
 * A4 where it was, rising all along the keyboard */
static void in_tune(float *L, float *R)
{
    static const int notes[] = {21, 33, 48, 60, 69, 84, 96, 108};
    static const float lo[] = {-25.0f, -12.0f, -6.0f, -2.5f, -0.5f, 2.0f, 10.0f, 20.0f};
    static const float hi[] = {-4.0f, -2.0f, -1.0f, 0.5f, 0.5f, 10.0f, 30.0f, 36.0f};
    float last = -100.0f;
    for (int stretch = 0; stretch < 2; stretch++)
        for (unsigned i = 0; i < sizeof notes / sizeof notes[0]; i++) {
            start();
            set_p(PIANO_P_STRETCH, (float)stretch);
            t_midi3(0x90, (uint8_t)notes[i], 100);
            t_render(L, R, 72000);
            const float f0 = 440.0f * powf(2.0f, (float)(notes[i] - 69) / 12.0f);
            const float f = peak_between(L + 4800, notes[i] < 40 ? 67200 : 14400, f0 * 0.975f, f0 * 1.025f);
            const float cents = 1200.0f * log2f(f / f0);
            if (!stretch) {
                CHECK(fabsf(f / f0 - 1.0f) < 1e-3f, "note %d: %.2f Hz, %.2f expected", notes[i], (double)f, (double)f0);
            } else {
                printf("  stretched tuning, note %d: %+.1f cents\n", notes[i], (double)cents);
                CHECK(cents > lo[i] && cents < hi[i] && cents > last - 0.5f, "note %d stretched by %+.1f cents (%.0f .. %.0f)",
                      notes[i], (double)cents, (double)lo[i], (double)hi[i]);
                last = cents;
            }
            CHECK(all_finite_bounded(L, 72000, 1.0f), "note %d: NaN or > 0 dBFS", notes[i]);
        }
}

/* C2's eighth partial sharpened as k sqrt((1 + B k^2) / (1 + B)) with B the grand's at C2, and harmonic at 0 */
static void stiffness(float *L, float *R)
{
    float cents[2];
    for (int k = 0; k < 2; k++) {
        start();
        set_p(PIANO_P_INHARMONICITY, k ? 4.0f : 0.0f);
        set_p(PIANO_P_UNISON, 0.0f);
        set_p(PIANO_P_STRETCH, 0.0f);
        t_midi3(0x90, 36, 110);
        t_render(L, R, 48000);
        const float f0 = 65.406f, f8 = peak_between(L + 4800, 24000, 8.0f * f0 * 0.995f, 8.0f * f0 * 1.04f);
        cents[k] = 1200.0f * log2f(f8 / (8.0f * f0));
    }
    const float B = 4.0f * 3.5e-4f * powf(10.0f, -0.468f); /* level from C3 down to A1 */
    const float want = 1200.0f * log2f(sqrtf((1.0f + 64.0f * B) / (1.0f + B)));
    printf("  C2 eighth partial: %.1f cents (harmonic), %.1f cents (4 x a grand; %.1f expected)\n", (double)cents[0],
           (double)cents[1], (double)want);
    CHECK(fabsf(cents[0]) < 1.0f && fabsf(cents[1] - want) < 2.0f, "eighth partial: %.1f / %.1f cents (0 / %.1f expected)",
          (double)cents[0], (double)cents[1], (double)want);
}

/* the felt: from pp to ff the note gets louder and brighter; loudness grows faster than the velocity (the felt
 * stiffens), and the hammer's hardness brightens it too */
static void hammer(float *L, float *R)
{
    float level[3], bright[3];
    static const int vel[3] = {20, 64, 127};
    for (int k = 0; k < 3; k++) {
        start();
        t_midi3(0x90, 60, (uint8_t)vel[k]);
        t_render(L, R, 9600);
        level[k] = rms(L, 9600);
        bright[k] = centroid(L, 4800);
    }
    printf("  C4 pp / mf / ff: %.1f / %.1f / %.1f dBFS rms, centroid %.0f / %.0f / %.0f Hz\n", (double)(20.0f * log10f(level[0])),
           (double)(20.0f * log10f(level[1])), (double)(20.0f * log10f(level[2])), (double)bright[0], (double)bright[1],
           (double)bright[2]);
    /* a recorded grand (tools/piano_velocity.py, Salamander): about 14 dB from velocity 30 to 124 at C4 */
    CHECK(level[0] < level[1] && level[1] < level[2] && db(level[2], level[0]) > 15.0f, "pp..ff: %.1f dB only",
          (double)db(level[2], level[0]));
    CHECK(bright[0] < bright[1] && bright[1] < bright[2] && bright[2] > 1.5f * bright[0], "pp..ff centroid %.0f .. %.0f Hz",
          (double)bright[0], (double)bright[2]);
    CHECK(20.0f * log10f(level[2]) < -6.0f && 20.0f * log10f(level[2]) > -30.0f, "ff C4 at %.1f dBFS rms (-18 aimed)",
          (double)(20.0f * log10f(level[2])));
    float soft, hard;
    start();
    set_p(PIANO_P_HARDNESS, 0.0f);
    t_midi3(0x90, 60, 90);
    t_render(L, R, 4800);
    soft = centroid(L, 4800);
    start();
    set_p(PIANO_P_HARDNESS, 1.0f);
    t_midi3(0x90, 60, 90);
    t_render(L, R, 4800);
    hard = centroid(L, 4800);
    CHECK(hard > 1.2f * soft, "hardness: centroid %.0f (soft) vs %.0f Hz (hard)", (double)soft, (double)hard);
}

/* three strings: the early decay much steeper than the late one (in-phase motion, then the aftersound); with
 * aftersound at 0, an even decay */
static void double_decay(float *L, float *R)
{
    float contrast[2];
    const int n = 48000 * 4;
    for (int k = 0; k < 2; k++) {
        start();
        set_p(PIANO_P_AFTERSOUND, k ? 1.0f : 0.0f);
        t_midi3(0x90, 60, 100);
        t_render(L, R, n);
        const float a = rms(L + 2400, 4800), b = rms(L + 28800, 4800), c = rms(L + 172800, 4800);
        contrast[k] = (db(a, b) / 0.55f) / (db(b, c) / 3.0f);
    }
    printf("  C4 early / late decay rate: aftersound 0 %.2f, aftersound 1 %.2f\n", (double)contrast[0], (double)contrast[1]);
    CHECK(contrast[1] > 2.0f * contrast[0], "aftersound: early/late %.2f vs %.2f", (double)contrast[1], (double)contrast[0]);
}

/* the dampers stop a released C4 within the damper's time; F6 and above have none and ring on */
static void dampers(float *L, float *R)
{
    /* how much more a released note has fallen 0.2 .. 0.3 s later than the same note held */
    float drop[2];
    static const int note[2] = {60, 96};
    for (int k = 0; k < 2; k++) {
        float after[2];
        for (int held = 0; held < 2; held++) {
            start();
            set_p(PIANO_P_DAMPER, 0.2f);
            t_midi3(0x90, (uint8_t)note[k], 100);
            t_render(L, R, 24000);
            if (!held)
                t_midi3(0x80, (uint8_t)note[k], 0);
            t_render(L, R, 24000);
            after[held] = rms(L + 9600, 4800);
        }
        drop[k] = db(after[1], after[0]);
    }
    printf("  0.25 s after release, below the held note: C4 %.0f dB, C7 (no damper) %.1f dB\n", (double)drop[0], (double)drop[1]);
    CHECK(drop[0] > 40.0f, "C4 damper: only %.0f dB down", (double)drop[0]);
    CHECK(fabsf(drop[1]) < 0.5f, "C7 without damper: %.1f dB down", (double)drop[1]);
    /* the sustain pedal holds the dampers off */
    start();
    t_midi3(0xB0, 64, 127);
    t_midi3(0x90, 60, 100);
    t_render(L, R, 24000);
    const float before = rms(L + 19200, 4800);
    t_midi3(0x80, 60, 0);
    t_render(L, R, 24000);
    CHECK(db(before, rms(L + 9600, 4800)) < 10.0f, "pedal: the released note was damped");
}

/* the phantom partials: the longitudinal part (phantom on minus off: it only adds, it does not act back on the strings)
 * grows with the square of the blow, so its level against the note rises from pp to ff; at full coupling, ff in the bass
 * brings it to about the note's level (the prototype's), never far above (the board radiates little of G1's
 * fundamental, 49 Hz, so the note itself is a few dB lower than its bridge force) */
static void phantom(float *L, float *R)
{
    const int n = 24000;
    float *off = malloc(sizeof(float) * (size_t)n);
    float rel[2];
    static const int vel[2] = {25, 127};
    for (int k = 0; k < 2; k++) {
        for (int on = 0; on < 2; on++) {
            start();
            set_p(PIANO_P_PHANTOM, on ? 1.0f : 0.0f);
            t_midi3(0x90, 31, (uint8_t)vel[k]);
            t_render(on ? L : off, R, n);
        }
        for (int i = 0; i < n; i++)
            L[i] -= off[i];
        rel[k] = db(rms(L, n), rms(off, n));
    }
    printf("  G1 longitudinal part re the note: pp %.1f dB, ff %.1f dB\n", (double)rel[0], (double)rel[1]);
    CHECK(rel[1] - rel[0] > 15.0f, "phantom: %.1f dB at pp, %.1f at ff (not nonlinear enough)", (double)rel[0], (double)rel[1]);
    CHECK(rel[1] > -30.0f && rel[1] < 5.0f, "phantom at ff: %.1f dB re the note", (double)rel[1]);
    CHECK(all_finite_bounded(L, n, 1.0f), "phantom: NaN or > 0 dBFS");
    free(off);
}

/* the soundboard: about the strings' level and brightness, two channels that differ for a centred note, a short body
 * ring after the dampers have stopped the strings, and no longer computed once silent */
static float correlation(const float *a, const float *b, int n)
{
    double ab = 0.0, aa = 0.0, bb = 0.0;
    for (int i = 0; i < n; i++)
        ab += (double)a[i] * (double)b[i], aa += (double)a[i] * (double)a[i], bb += (double)b[i] * (double)b[i];
    return (float)(ab / sqrt(aa * bb + 1e-30));
}
static void soundboard(float *L, float *R)
{
    const int n = 48000;
    float *dry = malloc(sizeof(float) * (size_t)n);
    float lvl[2], cen[2], tail[2], corr = 1.0f;
    for (int on = 0; on < 2; on++) {
        start();
        set_p(PIANO_P_SOUNDBOARD, on ? 1.0f : 0.0f);
        set_p(PIANO_P_DAMPER, 0.03f);
        t_midi3(0x90, 60, 100);
        t_render(L, R, 24000);
        t_midi3(0x80, 60, 0);
        t_render(L + 24000, R + 24000, 24000);
        lvl[on] = rms(L + 2400, 19200);
        cen[on] = centroid(L + 2400, 4800);
        tail[on] = rms(L + 24000 + 2400, 2400); /* 50 .. 100 ms after the release */
        if (on)
            corr = correlation(L + 2400, R + 2400, 19200);
        else
            memcpy(dry, L, sizeof(float) * (size_t)n);
        CHECK(all_finite_bounded(L, n, 1.0f) && all_finite_bounded(R, n, 1.0f), "board %d: NaN or > 0 dBFS", on);
    }
    printf("  C4 through the board: level %+.1f dB, centroid %.0f -> %.0f Hz, L/R correlation %.2f, ring after the "
           "dampers %+.1f dB\n", (double)db(lvl[1], lvl[0]), (double)cen[0], (double)cen[1], (double)corr,
           (double)db(tail[1], tail[0]));
    CHECK(fabsf(db(lvl[1], lvl[0])) < 4.0f, "board level %+.1f dB re the strings", (double)db(lvl[1], lvl[0]));
    CHECK(cen[1] > 0.6f * cen[0] && cen[1] < 1.6f * cen[0], "board centroid %.0f vs %.0f Hz", (double)cen[1], (double)cen[0]);
    CHECK(corr < 0.9f && corr > 0.0f, "board L/R correlation %.2f", (double)corr);
    CHECK(db(tail[1], tail[0]) > 6.0f, "board ring after the dampers: %+.1f dB", (double)db(tail[1], tail[0]));
    free(dry);
}

/* the bass's double decay: with the bridge loss no longer in proportion to the string's own (tiny) losses, a C2's
 * early decay is steeper than its late one; but slower than in the middle, or the bass sounds plucked */
static void bass_double_decay(float *L, float *R)
{
    start();
    set_p(PIANO_P_AFTERSOUND, 0.6f);
    t_midi3(0x90, 36, 100);
    t_render(L, R, 48000 * 7);
    const float a = rms(L + 2400, 4800), b = rms(L + 96000, 4800), c = rms(L + 312000, 4800);
    const float early = db(a, b) / 1.95f, late = db(b, c) / 4.5f, contrast = early / late;
    printf("  C2 early / late decay rate: %.2f (%.1f dB/s, then %.1f dB/s)\n", (double)contrast, (double)early,
           (double)late);
    CHECK(contrast > 1.5f, "C2 double decay: early/late %.2f", (double)contrast);
    CHECK(early < 10.0f, "C2 prompt sound: %.1f dB/s (plucked if it dies as fast as the middle's)", (double)early);
}

/* the voicing settings: each moves the sound the way it says, in a held note (start: 50 ms in; late: from start + 1 s) */
typedef struct { float start, late, cen; } shot_t;
static shot_t shot(float *L, float *R, int id, float value, int note, int vel, int board)
{
    start();
    if (board)
        set_p(PIANO_P_SOUNDBOARD, 0.8f);
    set_p(id, value);
    t_midi3(0x90, (uint8_t)note, (uint8_t)vel);
    t_render(L, R, 48000 * 3);
    return (shot_t){rms(L + 2400, 4800), rms(L + 50400, 4800), centroid(L + 2400, 4800)};
}
static void voicing(float *L, float *R)
{
    shot_t a = shot(L, R, PIANO_P_BRIDGE, 0.0f, 60, 100, 0), b = shot(L, R, PIANO_P_BRIDGE, 6.0f, 60, 100, 0);
    printf("  bridge 0 / 6: C4 loses %.1f / %.1f dB in its first second\n", (double)db(a.start, a.late),
           (double)db(b.start, b.late));
    CHECK(db(b.start, b.late) > db(a.start, a.late) + 6.0f, "bridge: %.1f vs %.1f dB", (double)db(b.start, b.late),
          (double)db(a.start, a.late));
    a = shot(L, R, PIANO_P_BASS_SUSTAIN, 0.0f, 36, 100, 0), b = shot(L, R, PIANO_P_BASS_SUSTAIN, 2.0f, 36, 100, 0);
    printf("  bass_sustain 0 / 2: C2 loses %.1f / %.1f dB in its first second\n", (double)db(a.start, a.late),
           (double)db(b.start, b.late));
    CHECK(db(a.start, a.late) > db(b.start, b.late) + 4.0f, "bass_sustain: %.1f vs %.1f dB", (double)db(a.start, a.late),
          (double)db(b.start, b.late));
    a = shot(L, R, PIANO_P_DECAY_TRACK, 0.0f, 84, 100, 0), b = shot(L, R, PIANO_P_DECAY_TRACK, 2.0f, 84, 100, 0);
    printf("  decay_track 0 / 2: C6 loses %.1f / %.1f dB in its first second\n", (double)db(a.start, a.late),
           (double)db(b.start, b.late));
    CHECK(db(b.start, b.late) > db(a.start, a.late) + 6.0f, "decay_track: %.1f vs %.1f dB", (double)db(b.start, b.late),
          (double)db(a.start, a.late));
    a = shot(L, R, PIANO_P_HAMMER_MASS, 0.25f, 48, 90, 0), b = shot(L, R, PIANO_P_HAMMER_MASS, 4.0f, 48, 90, 0);
    printf("  hammer_mass 0.25 / 4: C3 centroid %.0f / %.0f Hz, level %+.1f dB\n", (double)a.cen, (double)b.cen,
           (double)db(b.start, a.start));
    CHECK(b.cen < 0.8f * a.cen, "hammer_mass: centroid %.0f (light) vs %.0f Hz (heavy)", (double)a.cen, (double)b.cen);
    a = shot(L, R, PIANO_P_VELOCITY_CURVE, 0.5f, 60, 40, 0), b = shot(L, R, PIANO_P_VELOCITY_CURVE, 3.0f, 60, 40, 0);
    printf("  velocity_curve 0.5 / 3: C4 at velocity 40 %+.1f dB apart\n", (double)db(a.start, b.start));
    CHECK(db(a.start, b.start) > 12.0f, "velocity_curve: %.1f dB", (double)db(a.start, b.start));
    a = shot(L, R, PIANO_P_BOARD_TONE, -6.0f, 60, 100, 1), b = shot(L, R, PIANO_P_BOARD_TONE, 6.0f, 60, 100, 1);
    printf("  board_tone -6 / +6: C4 centroid %.0f / %.0f Hz\n", (double)a.cen, (double)b.cen);
    CHECK(b.cen > 1.3f * a.cen, "board_tone: centroid %.0f (dark) vs %.0f Hz (bright)", (double)a.cen, (double)b.cen);
    /* the board's own ring once the note is stopped short: 50 ms after the dampers */
    float ring[2];
    for (int k = 0; k < 2; k++) {
        start();
        set_p(PIANO_P_SOUNDBOARD, 0.8f);
        set_p(PIANO_P_DAMPER, 0.03f);
        set_p(PIANO_P_BOARD_DAMPING, k ? 4.0f : 0.25f);
        t_midi3(0x90, 48, 100);
        t_render(L, R, 24000);
        const float on = rms(L + 19200, 4800);
        t_midi3(0x80, 48, 0);
        t_render(L, R, 4800);
        ring[k] = db(rms(L + 2400, 2400), on);
    }
    printf("  board_damping 0.25 / 4: %.1f / %.1f dB 50 ms after the dampers\n", (double)ring[0], (double)ring[1]);
    CHECK(ring[0] > ring[1] + 3.0f, "board_damping: %.1f vs %.1f dB", (double)ring[0], (double)ring[1]);
}

/* ---- the tine model ---- */

static float amp_at(const float *x, int n, float f)
{
    double a = 0.0, b = 0.0;
    const double w = 6.283185307179586 * (double)f / (double)SR;
    for (int i = 0; i < n; i++) {
        const double h = 0.5 - 0.5 * cos(6.283185307179586 * i / n);
        a += h * (double)x[i] * cos(w * (double)i), b += h * (double)x[i] * sin(w * (double)i);
    }
    return (float)(2.0 * sqrt(a * a + b * b) / n);
}
static void tines_start(void)
{
    start();
    set_p(PIANO_P_MODEL, (float)PIANO_MODEL_TINE);
}
static void tine_note(float *L, float *R, int note, int vel, int samples)
{
    t_midi3(0x90, (uint8_t)note, (uint8_t)vel);
    t_render(L, R, samples);
}

/* in tune from C1 to C7, and the pitch is the tine's (the pickup adds harmonics, never another fundamental) */
static void tines_in_tune(float *L, float *R)
{
    static const int notes[] = {24, 36, 48, 60, 72, 84, 96};
    for (unsigned i = 0; i < sizeof notes / sizeof notes[0]; i++) {
        tines_start();
        tine_note(L, R, notes[i], 90, 48000);
        const float f = fm_mtof((float)notes[i]);
        const float got = peak_between(L + 12000, 24000, f * 0.97f, f * 1.03f);
        CHECK(fabsf(got / f - 1.0f) < 0.002f, "tines note %d: %.2f Hz for %.2f", notes[i], (double)got, (double)f);
    }
}

/* the pickup: played harder, the second and third harmonics grow faster than the fundamental (the bark); centred in
 * front of the pole the octave takes over, offset the fundamental leads */
static void tines_pickup(float *L, float *R)
{
    const float f = fm_mtof(57.0f);
    float h2[2], h3[2], h1[2];
    for (int k = 0; k < 2; k++) {
        tines_start();
        tine_note(L, R, 57, k ? 127 : 30, 24000);
        h1[k] = amp_at(L + 2400, 9600, f), h2[k] = amp_at(L + 2400, 9600, 2.0f * f), h3[k] = amp_at(L + 2400, 9600, 3.0f * f);
    }
    printf("  tines A3 pp / ff: 2nd harmonic %.1f / %.1f dB, 3rd %.1f / %.1f dB under the fundamental\n",
           (double)db(h2[0], h1[0]), (double)db(h2[1], h1[1]), (double)db(h3[0], h1[0]), (double)db(h3[1], h1[1]));
    CHECK(db(h2[1], h1[1]) > db(h2[0], h1[0]) + 6.0f && db(h3[1], h1[1]) > db(h3[0], h1[0]) + 6.0f,
          "tines bark: 2nd %.1f -> %.1f dB, 3rd %.1f -> %.1f dB", (double)db(h2[0], h1[0]), (double)db(h2[1], h1[1]),
          (double)db(h3[0], h1[0]), (double)db(h3[1], h1[1]));
    float oct[2];
    for (int k = 0; k < 2; k++) {
        tines_start();
        set_p(PIANO_P_VOICING, k ? 0.5f : 0.0f);
        tine_note(L, R, 57, 70, 24000);
        oct[k] = db(amp_at(L + 2400, 9600, 2.0f * f), amp_at(L + 2400, 9600, f));
    }
    printf("  tines voicing 0 / 0.5: octave %+.1f / %+.1f dB against the fundamental\n", (double)oct[0], (double)oct[1]);
    CHECK(oct[0] > 6.0f && oct[1] < -6.0f, "tines voicing: octave %+.1f / %+.1f dB", (double)oct[0], (double)oct[1]);
}

/* the bell: the tine's second mode (7.11 x, raised by the tuning spring) at the attack, gone within the bell's decay */
static void tines_bell(float *L, float *R)
{
    const float f = fm_mtof(60.0f) * 7.11f;
    float b[2], late;
    for (int k = 0; k < 2; k++) {
        tines_start();
        set_p(PIANO_P_BELL, k ? 2.0f : 0.0f);
        tine_note(L, R, 60, 100, 48000);
        b[k] = amp_at(L + 240, 2400, f);
        late = amp_at(L + 24000, 2400, f);
    }
    printf("  tines bell 0 / 2: %.1f dB more of the 2nd tine mode at the attack, %.1f dB less 0.5 s later\n",
           (double)db(b[1], b[0]), (double)db(b[1], late));
    CHECK(db(b[1], b[0]) > 12.0f && db(b[1], late) > 15.0f, "tines bell: +%.1f dB, then -%.1f dB", (double)db(b[1], b[0]),
          (double)db(b[1], late));
}

/* the dampers stop a released tine; the tone bar's slower decay with its beat while it is held */
static void tines_decay(float *L, float *R)
{
    tines_start();
    set_p(PIANO_P_DAMPER, 0.1f);
    tine_note(L, R, 60, 100, 24000);
    const float on = rms(L + 19200, 4800);
    t_midi3(0x80, 60, 0);
    t_render(L, R, 9600);
    const float off = rms(L + 4800, 4800);
    printf("  tines damper: %.1f dB 0.1-0.2 s after the release\n", (double)db(off, on));
    CHECK(db(on, off) > 20.0f, "tines damper: only %.1f dB", (double)db(on, off));
    float d[2];
    for (int k = 0; k < 2; k++) {
        tines_start();
        set_p(PIANO_P_TONEBAR, k ? 1.0f : 0.0f);
        set_p(PIANO_P_BEAT, 0.0f); /* the decays alone, without the beat */
        tine_note(L, R, 48, 90, 48000 * 3);
        d[k] = db(rms(L + 4800, 4800), rms(L + 48000 * 2, 4800)) / 1.9f;
    }
    printf("  tines C3 decay with the tone bar 0 / 1: %.1f / %.1f dB/s\n", (double)d[0], (double)d[1]);
    CHECK(d[1] < 0.8f * d[0], "tines tone bar: %.1f vs %.1f dB/s", (double)d[1], (double)d[0]);
}

/* the pickup's nonlinearity is smooth: even a hard C6 at full bark has no harmonic left near Nyquist (nothing folds) */
static void no_aliasing(float *L, float *R, int model, float limit)
{
    const float f = fm_mtof(84.0f);
    start();
    set_p(PIANO_P_MODEL, (float)model);
    set_p(PIANO_P_BARK, 4.0f);
    set_p(PIANO_P_VOICING, 0.2f);
    set_p(PIANO_P_TONE, 16000.0f);
    set_p(PIANO_P_BELL, 0.0f);
    tine_note(L, R, 84, 127, 24000);
    const float h1 = amp_at(L + 4800, 8192, f), h12 = amp_at(L + 4800, 8192, 12.0f * f);
    /* the harmonics above Nyquist fold back between the others: the loudest of those heard (under 16 kHz) */
    float alias = 0.0f;
    for (int k = 23; k <= 60; k++) {
        float fa = fmodf((float)k * f, SR);
        fa = fa > 0.5f * SR ? SR - fa : fa;
        if (fa < 16000.0f)
            alias = fmaxf(alias, amp_at(L + 4800, 8192, fa));
    }
    const char *name = model == PIANO_MODEL_REED ? "reed" : "tines";
    printf("  %s C6 ff at full bark: 12th harmonic (%.1f kHz) %.1f dB, the loudest fold-back %.1f dB under the "
           "fundamental\n", name, (double)(12.0f * f / 1000.0f), (double)db(h12, h1), (double)db(alias, h1));
    CHECK(db(h1, alias) > limit, "%s: aliasing only %.1f dB down", name, (double)db(h1, alias));
}
static void tines_no_aliasing(float *L, float *R)
{
    no_aliasing(L, R, PIANO_MODEL_TINE, 80.0f);
    no_aliasing(L, R, PIANO_MODEL_REED, 70.0f);
}

/* the board falls silent with no note and is no longer computed */
static void board_rests(void)
{
    float l[SYNTH_BLOCK], r[SYNTH_BLOCK];
    piano_engine.init(&engine, SR);
    piano_engine.set_param(&engine, PIANO_P_DAMPER, param_to_norm(&piano_params[PIANO_P_DAMPER], 0.03f));
    vpoly_note_on(piano_engine.poly(&engine), 60, 0.8f);
    for (int b = 0; b < 300; b++)
        piano_engine.render(&engine, l, r);
    const int on = engine.board_on;
    vpoly_note_off(piano_engine.poly(&engine), 60);
    for (int b = 0; b < 3000; b++) /* 2 s */
        piano_engine.render(&engine, l, r);
    CHECK(on && !engine.board_on && vpoly_active_count(piano_engine.poly(&engine)) == 0, "board still computed (%d %d)", on,
          engine.board_on);
}

/* a macro reaches the piano: mapped to the decay, it changes how long a held note rings, while it sounds; the
 * settings a player turns (the hammer, the strings, the board) can all be moved by macros and modulation */
static void mset(int index, float physical)
{
    synth_set_param(synth_default(), SYNTH_MOD_PARAM + index, param_to_norm(&partmod_params[index], physical));
}
static void macros(float *L, float *R)
{
    static const int movable[] = {PIANO_P_HARDNESS, PIANO_P_STRIKE, PIANO_P_DECAY, PIANO_P_DAMPING, PIANO_P_INHARMONICITY,
                                  PIANO_P_UNISON, PIANO_P_AFTERSOUND, PIANO_P_DAMPER, PIANO_P_WIDTH, PIANO_P_PHANTOM,
                                  PIANO_P_SOUNDBOARD, PIANO_P_BOARD_SIZE, PIANO_P_VOLUME};
    for (unsigned i = 0; i < sizeof movable / sizeof movable[0]; i++)
        CHECK(piano_params[movable[i]].realtime, "%s cannot be moved by a macro", piano_params[movable[i]].name);
    float rate[2];
    for (int k = 0; k < 2; k++) {
        start();
        mset(PM_MAP(0, PM_M_MACRO), 1.0f); /* macro1 -> decay, 1 s .. 30 s */
        mset(PM_MAP(0, PM_M_DST), (float)(PIANO_P_DECAY + 1));
        mset(PM_MAP(0, PM_M_FROM), param_to_norm(&piano_params[PIANO_P_DECAY], 1.0f));
        mset(PM_MAP(0, PM_M_TO), param_to_norm(&piano_params[PIANO_P_DECAY], 30.0f));
        mset(PM_MACRO(0), 1.0f);
        t_render(L, R, 4800);
        t_midi3(0x90, 48, 100);
        t_render(L, R, 24000);
        mset(PM_MACRO(0), (float)k); /* while the note rings: stays long, or turned down to 1 s */
        t_render(L, R, 48000);
        rate[k] = db(rms(L + 9600, 4800), rms(L + 38400, 4800)) / 0.6f;
    }
    printf("  macro on the decay of a held C3: %.1f dB/s at 1 s, %.1f dB/s at 30 s\n", (double)rate[0], (double)rate[1]);
    CHECK(rate[0] > 3.0f * rate[1] && rate[0] > 20.0f, "macro on the decay: %.1f vs %.1f dB/s", (double)rate[0], (double)rate[1]);
}

/* random settings, chords, bends, restrikes: always finite and below 0 dBFS, and the same twice to the bit */
static void bounded_and_deterministic(float *L, float *R)
{
    const int n = 48000;
    float *L2 = malloc(sizeof(float) * (size_t)n), *R2 = malloc(sizeof(float) * (size_t)n);
    srand(7);
    for (int trial = 0; trial < 6; trial++) {
        float set[PIANO_P_COUNT];
        for (int i = 0; i < PIANO_P_COUNT; i++)
            set[i] = (float)rand() / (float)RAND_MAX;
        set[PIANO_P_VOLUME] = param_to_norm(&piano_params[PIANO_P_VOLUME], 0.0f);
        for (int pass = 0; pass < 2; pass++) {
            start();
            for (int i = 0; i < PIANO_P_COUNT; i++)
                synth_set_param(synth_default(), i, set[i]);
            float *l = pass ? L2 : L, *r = pass ? R2 : R;
            for (int k = 0; k < 6; k++)
                t_midi3(0x90, (uint8_t)(24 + 13 * k), (uint8_t)(40 + 17 * k));
            t_render(l, r, n / 2);
            const uint8_t bend[3] = {0xE0, 0x00, 0x60};
            synth_midi(synth_default(), bend, 3, 0);
            t_midi3(0x90, 24, 127); /* restrike a sounding string */
            t_render(l + n / 2, r + n / 2, n / 2);
        }
        CHECK(all_finite_bounded(L, n, 1.0f) && all_finite_bounded(R, n, 1.0f), "trial %d: NaN or > 0 dBFS", trial);
        CHECK(!memcmp(L, L2, sizeof(float) * (size_t)n) && !memcmp(R, R2, sizeof(float) * (size_t)n), "trial %d: not deterministic",
              trial);
    }
    free(L2), free(R2);
}

/* the work follows the sound: a long note leaves its high modes out as they die (the engine driven directly) */
static void modes_left_out(void)
{
    float l[SYNTH_BLOCK], r[SYNTH_BLOCK];
    piano_engine.init(&engine, SR);
    vpoly_note_on(piano_engine.poly(&engine), 36, 0.8f);
    int early = 0, late = 0;
    for (int b = 0; b < 300; b++) /* 0.2 s */
        piano_engine.render(&engine, l, r);
    for (int v = 0; v < PIANO_VOICES; v++)
        early += engine.v[v].nact;
    for (int b = 0; b < 9000; b++) /* 6 s more */
        piano_engine.render(&engine, l, r);
    for (int v = 0; v < PIANO_VOICES; v++)
        late += engine.v[v].nact;
    printf("  C2 modes computed: %d after 0.2 s, %d after 6 s\n", early, late);
    CHECK(early > 40 && late < early / 2, "modes: %d then %d", early, late);
}

/* the measured model (a recorded tine piano's modes): in tune from E2 to C7 (the recording is a few cents sharp:
 * 1 %); louder and brighter struck hard (its second harmonic over the fundamental, as recorded); bark doubles the second harmonic's share (+6 dB); finite, bounded, the
 * same twice; the dampers stop it */
static void measured(float *L, float *R)
{
    static const int notes[] = {40, 52, 64, 76, 88, 96};
    for (unsigned i = 0; i < sizeof notes / sizeof notes[0]; i++) {
        start();
        set_p(PIANO_P_MODEL, (float)PIANO_MODEL_MEASURED);
        tine_note(L, R, notes[i], 90, 48000);
        const float f0 = 440.0f * powf(2.0f, (float)(notes[i] - 69) / 12.0f);
        const float f = peak_between(L + 2400, 14400, f0 * 0.98f, f0 * 1.02f);
        CHECK(fabsf(f / f0 - 1.0f) < 0.01f, "measured note %d: %.2f Hz, %.2f expected", notes[i], (double)f, (double)f0);
        CHECK(all_finite_bounded(L, 48000, 1.0f), "measured note %d: not finite or past 0 dBFS", notes[i]);
    }
    float lev[2], h2[2], again[2];
    for (int k = 0; k < 2; k++) { /* soft, hard */
        start();
        set_p(PIANO_P_MODEL, (float)PIANO_MODEL_MEASURED);
        set_p(PIANO_P_VELOCITY_CURVE, 1.5f); /* the layers and their brightness, on a clear range */
        tine_note(L, R, 50, k ? 120 : 30, 24000);
        const float f0 = 440.0f * powf(2.0f, (50.0f - 69.0f) / 12.0f);
        lev[k] = rms(L + 2400, 9600);
        h2[k] = db(amp_at(L + 2400, 9600, 2.0f * f0), amp_at(L + 2400, 9600, f0));
        again[k] = L[12000];
    }
    printf("  measured D3: soft %.4f, hard %.4f rms; second harmonic %.1f / %.1f dB\n", (double)lev[0], (double)lev[1],
           (double)h2[0], (double)h2[1]);
    CHECK(lev[1] > 2.0f * lev[0] && h2[1] > h2[0] + 6.0f, "measured D3: hard not louder (%.4f / %.4f) or not brighter "
          "(%.1f / %.1f dB)", (double)lev[1], (double)lev[0], (double)h2[1], (double)h2[0]);
    start();
    set_p(PIANO_P_MODEL, (float)PIANO_MODEL_MEASURED);
    set_p(PIANO_P_VELOCITY_CURVE, 1.5f);
    tine_note(L, R, 50, 120, 24000);
    CHECK(L[12000] == again[1], "measured: not deterministic");
    float with[2];
    for (int k = 0; k < 2; k++) {
        start();
        set_p(PIANO_P_MODEL, (float)PIANO_MODEL_MEASURED);
        set_p(PIANO_P_BARK, k ? 2.0f : 1.0f);
        tine_note(L, R, 50, 90, 24000);
        const float f0 = 440.0f * powf(2.0f, (50.0f - 69.0f) / 12.0f);
        with[k] = db(amp_at(L + 2400, 9600, 2.0f * f0), amp_at(L + 2400, 9600, f0));
    }
    CHECK(fabsf(with[1] - with[0] - 6.02f) < 0.5f, "measured: bark 2 moves the second harmonic %.2f dB (+6 expected)",
          (double)(with[1] - with[0]));
    start();
    set_p(PIANO_P_MODEL, (float)PIANO_MODEL_MEASURED);
    tine_note(L, R, 64, 100, 4800);
    t_midi3(0x80, 64, 0);
    t_render(L, R, 48000);
    CHECK(max_abs(L + 24000, 24000) < 1e-3f * max_abs(L, 4800), "measured: the damper does not stop the note");
}

/* the magnitude of the strongest component of x between lo and hi (a DFT every 0.5 Hz) */
static float level_between(const float *x, int n, float lo, float hi)
{
    double best = 0.0;
    for (float f = lo; f <= hi; f += 0.5f) {
        double a = 0.0, b = 0.0;
        const double w = 6.283185307179586 * (double)f / (double)SR;
        for (int i = 0; i < n; i++)
            a += (double)x[i] * cos(w * (double)i), b += (double)x[i] * sin(w * (double)i);
        if (a * a + b * b > best)
            best = a * a + b * b;
    }
    return (float)sqrt(best);
}

/* what makes each key and each blow its own: the board's grain spreads the partials' decay rates (some die fast,
 * others ring on); a repeated blow differs from the last with variation, and is a copy without it */
static void irregular(float *L, float *R)
{
    float spread[2];
    const float f0 = 261.6256f;
    for (int g = 0; g < 2; g++) {
        start();
        set_p(PIANO_P_BOARD_GRAIN, g ? 1.0f : 0.0f);
        t_midi3(0x90, 60, 90);
        t_render(L, R, 48000);
        float r[8], mean = 0.0f, var = 0.0f;
        for (int k = 0; k < 8; k++) {
            const float fk = f0 * (float)(k + 1);
            const float a = level_between(L + 2400, 4800, fk * 0.99f, fk * 1.02f);
            const float b = level_between(L + 40000, 4800, fk * 0.99f, fk * 1.02f);
            r[k] = db(a, b + 1e-9f);
            mean += r[k] * 0.125f;
        }
        for (int k = 0; k < 8; k++)
            var += (r[k] - mean) * (r[k] - mean) * 0.125f;
        spread[g] = sqrtf(var);
    }
    printf("  C4 partials 1-8, the spread of their loss in 0.8 s: grain 0 %.1f dB, grain 1 %.1f dB\n",
           (double)spread[0], (double)spread[1]);
    CHECK(spread[1] > 1.3f * spread[0], "board_grain: spread %.1f vs %.1f dB", (double)spread[1], (double)spread[0]);
    const int n = 9600;
    for (int var = 0; var < 2; var++) {
        start();
        set_p(PIANO_P_VARIATION, (float)var);
        t_render(L, R, 4800); /* the settings have reached their values */
        t_midi3(0x90, 60, 90);
        t_render(L, R, n);
        t_midi3(0x80, 60, 0);
        t_render(L, R, 48000); /* the damper stops it */
        t_midi3(0x90, 60, 90);
        t_render(R, L + n, n); /* the second blow into R (L + n: its other channel, unused) */
        start();                /* the first blow again, into L */
        set_p(PIANO_P_VARIATION, (float)var);
        t_render(L, L + n, 4800);
        t_midi3(0x90, 60, 90);
        t_render(L, L + n, n);
        float d = 0.0f;
        for (int i = 0; i < n; i++)
            d = fmaxf(d, fabsf(L[i] - R[i]));
        printf("  variation %d: two blows differ by %.2g at most\n", var, (double)d);
        if (var)
            CHECK(d > 1e-4f * max_abs(L, n), "variation: two blows alike");
        else
            CHECK(d < 1e-3f * max_abs(L, n), "variation 0: two blows differ by %.2g", (double)d);
    }
}

/* the tine piano's keys voiced each its own way: with key_scatter, the timbre (h2 against h1) differs from key to key
 * far more than without (a recorded instrument: about 6.5 dB) */
static void tines_keys(float *L, float *R)
{
    float spread[2];
    for (int s = 0; s < 2; s++) {
        float d[8], mean = 0.0f, var = 0.0f;
        for (int i = 0; i < 8; i++) {
            const int note = 50 + 3 * i;
            const float f = fm_mtof((float)note);
            tines_start();
            set_p(PIANO_P_KEY_SCATTER, (float)s);
            tine_note(L, R, note, 80, 9600);
            d[i] = db(amp_at(L + 2400, 4800, 2.0f * f), amp_at(L + 2400, 4800, f));
            mean += d[i] * 0.125f;
        }
        for (int i = 0; i < 8; i++)
            var += (d[i] - mean) * (d[i] - mean) * 0.125f;
        spread[s] = sqrtf(var);
    }
    printf("  tines h2 - h1 over 8 keys: spread %.1f dB (key_scatter 0), %.1f dB (1)\n", (double)spread[0],
           (double)spread[1]);
    CHECK(spread[1] > 2.0f * spread[0] && spread[1] > 2.0f, "key_scatter: %.1f vs %.1f dB", (double)spread[1],
          (double)spread[0]);
}

/* the instrument: another seed is another piano (its board, its keys), the same seed the same one, to the bit; with
 * deviation it departs from the model but stays in tune (the fundamental keeps its place) and bounded */
static void instrument(float *L, float *R)
{
    const int n = 24000;
    float *a = malloc(sizeof(float) * (size_t)n), *b = malloc(sizeof(float) * (size_t)n);
    float *dst[3] = {a, b, L};
    static const float seed[3] = {1.0f, 2.0f, 2.0f};
    for (int model = 0; model < 2; model++) {
        for (int i = 0; i < 3; i++) {
            start();
            set_p(PIANO_P_MODEL, model ? (float)PIANO_MODEL_TINE : 0.0f);
            set_p(PIANO_P_BOARD_GRAIN, 1.0f);
            set_p(PIANO_P_KEY_SCATTER, 1.0f);
            set_p(PIANO_P_SEED, seed[i]);
            set_p(PIANO_P_DEVIATION, 0.6f);
            t_render(dst[i], R, 4800); /* the settings in place, the instrument built */
            t_midi3(0x90, 60, 90);
            t_render(dst[i], R, n);
        }
        float d12 = 0.0f, d22 = 0.0f;
        for (int i = 0; i < n; i++)
            d12 = fmaxf(d12, fabsf(a[i] - b[i])), d22 = fmaxf(d22, fabsf(b[i] - L[i]));
        printf("  %s: seed 1 vs 2 differ by %.2g, seed 2 twice by %.2g\n", model ? "tines" : "acoustic", (double)d12,
               (double)d22);
        CHECK(d12 > 1e-3f * max_abs(a, n), "%s: seeds 1 and 2 sound alike", model ? "tines" : "acoustic");
        CHECK(d22 == 0.0f, "%s: the same seed twice differs", model ? "tines" : "acoustic");
        CHECK(all_finite_bounded(b, n, 1.0f), "%s: deviation: NaN or > 0 dBFS", model ? "tines" : "acoustic");
        const float f = peak_between(b + 4800, 14400, 261.63f * 0.99f, 261.63f * 1.01f);
        CHECK(fabsf(f / 261.63f - 1.0f) < 2e-3f, "%s: deviation: C4 at %.2f Hz", model ? "tines" : "acoustic", (double)f);
    }
    free(a), free(b);
}

/* the sympathetic strings: under the pedal, a struck C3 sets the free strings ringing (its partials on theirs): the
 * difference sympathy makes is clear, and grows as the note dies; without the pedal only the top strings (no dampers)
 * answer, far below */
static void sympathy(float *L, float *R)
{
    const int n = 48000 * 3;
    float *off = malloc(sizeof(float) * (size_t)n), halo[2];
    for (int pedal = 0; pedal < 2; pedal++) {
        for (int on = 0; on < 2; on++) {
            start();
            set_p(PIANO_P_SYMPATHY, on ? 1.0f : 0.0f);
            if (pedal)
                t_midi3(0xB0, 64, 127);
            t_midi3(0x90, 48, 100);
            t_render(on ? L : off, R, 24000);
            t_midi3(0x80, 48, 0);
            t_render((on ? L : off) + 24000, R, n - 24000);
        }
        for (int i = 0; i < n; i++)
            L[i] -= off[i];
        halo[pedal] = db(rms(L + 48000, 48000), rms(off + 2400, 12000)); /* against the note while held */
    }
    printf("  C3 held 0.5 s, the strings ringing with it 1-2 s: %.1f dB under the note with the pedal, %.1f dB without\n",
           (double)halo[1], (double)halo[0]);
    CHECK(halo[1] > -40.0f && halo[1] < -10.0f, "sympathy under the pedal: %.1f dB", (double)halo[1]);
    CHECK(halo[0] < halo[1] - 15.0f, "sympathy without the pedal: %.1f dB (with: %.1f)", (double)halo[0], (double)halo[1]);
    free(off);
}

/* optimized: what cannot be heard left out (the partials 70 dB under the blow, the phantom partials 40 dB down): a
 * C2-E3-G4 chord held 4 s computes far fewer modes and stays the same sound, its difference with the full model 50 dB
 * under it */
static void optimized(float *L, float *R)
{
    const int blocks = 4 * 48000 / SYNTH_BLOCK;
    float l[SYNTH_BLOCK], r[SYNTH_BLOCK];
    long work[2] = {0, 0};
    for (int opt = 0; opt < 2; opt++) {
        piano_engine.init(&engine, SR);
        piano_engine.set_param(&engine, PIANO_P_OPTIMIZED, (float)opt);
        vpoly_note_on(piano_engine.poly(&engine), 36, 0.8f);
        vpoly_note_on(piano_engine.poly(&engine), 52, 0.7f);
        vpoly_note_on(piano_engine.poly(&engine), 67, 0.7f);
        float *out = opt ? R : L;
        for (int b = 0; b < blocks; b++) {
            for (int i = 0; i < SYNTH_BLOCK; i++)
                l[i] = r[i] = 0.0f;
            piano_engine.render(&engine, l, r);
            for (int i = 0; i < SYNTH_BLOCK; i++)
                out[b * SYNTH_BLOCK + i] = l[i] + r[i];
            for (int v = 0; v < PIANO_VOICES; v++)
                if (vpoly_active(&engine.poly, v))
                    work[opt] += engine.v[v].nact + engine.v[v].nsec_act;
        }
    }
    const int n = blocks * SYNTH_BLOCK;
    double e = 0.0, d = 0.0;
    for (int i = 0; i < n; i++) {
        const double a = (double)L[i], b = (double)R[i];
        e += a * a, d += (a - b) * (a - b);
    }
    const float snr = (float)(10.0 * log10(e / (d + 1e-30)));
    const float saved = 100.0f * (1.0f - (float)work[1] / (float)work[0]);
    printf("  optimized: %.0f %% fewer modes computed over a held chord, the difference %.1f dB under the sound\n",
           (double)saved, (double)snr);
    CHECK(saved > 25.0f, "optimized saves only %.0f %% of the modes", (double)saved);
    CHECK(snr > 50.0f, "optimized differs: %.1f dB", (double)snr);
}

/* ---- the reed model ---- */

/* in tune from C2 to C7; played harder, the electrostatic pickup barks (2nd and 3rd harmonics up); no tone bar (no
 * beat: its fundamental's envelope is smooth); finite, the same twice */
static void reed(float *L, float *R)
{
    static const int notes[] = {36, 48, 60, 72, 84, 96};
    for (unsigned i = 0; i < sizeof notes / sizeof notes[0]; i++) {
        start();
        set_p(PIANO_P_MODEL, (float)PIANO_MODEL_REED);
        tine_note(L, R, notes[i], 90, 48000);
        const float f = fm_mtof((float)notes[i]);
        const float got = peak_between(L + 6000, 24000, f * 0.97f, f * 1.03f);
        CHECK(fabsf(got / f - 1.0f) < 0.002f, "reed note %d: %.2f Hz for %.2f", notes[i], (double)got, (double)f);
        CHECK(all_finite_bounded(L, 48000, 1.0f), "reed note %d: NaN or |y| > 1", notes[i]);
    }
    const float f = fm_mtof(57.0f);
    float h1[2], h2[2], h3[2];
    for (int k = 0; k < 2; k++) {
        start();
        set_p(PIANO_P_MODEL, (float)PIANO_MODEL_REED);
        tine_note(L, R, 57, k ? 127 : 30, 24000);
        h1[k] = amp_at(L + 2400, 9600, f), h2[k] = amp_at(L + 2400, 9600, 2.0f * f), h3[k] = amp_at(L + 2400, 9600, 3.0f * f);
    }
    printf("  reed A3 pp / ff: 2nd harmonic %.1f / %.1f dB, 3rd %.1f / %.1f dB under the fundamental\n",
           (double)db(h2[0], h1[0]), (double)db(h2[1], h1[1]), (double)db(h3[0], h1[0]), (double)db(h3[1], h1[1]));
    CHECK(db(h2[1], h1[1]) > db(h2[0], h1[0]) + 6.0f && db(h3[1], h1[1]) > db(h3[0], h1[0]) + 6.0f,
          "reed bark: 2nd %.1f -> %.1f dB, 3rd %.1f -> %.1f dB", (double)db(h2[0], h1[0]), (double)db(h2[1], h1[1]),
          (double)db(h3[0], h1[0]), (double)db(h3[1], h1[1]));
    /* no tone bar: the fundamental's level 0.2 .. 1.2 s falls evenly (no beat), within 1.5 dB of a straight line */
    start();
    set_p(PIANO_P_MODEL, (float)PIANO_MODEL_REED);
    tine_note(L, R, 60, 80, 72000);
    float lv[10], dev = 0.0f;
    for (int j = 0; j < 10; j++)
        lv[j] = 20.0f * log10f(amp_at(L + 9600 + 4800 * j, 4800, fm_mtof(60.0f)) + 1e-12f);
    const float slope = (lv[9] - lv[0]) / 9.0f;
    for (int j = 0; j < 10; j++)
        dev = fmaxf(dev, fabsf(lv[j] - (lv[0] + slope * (float)j)));
    printf("  reed C4: its fundamental within %.2f dB of a straight decay (no tone bar, no beat)\n", (double)dev);
    CHECK(dev < 1.5f, "reed: the fundamental wavers by %.1f dB", (double)dev);
    start();
    set_p(PIANO_P_MODEL, (float)PIANO_MODEL_REED);
    tine_note(L, R, 64, 100, 24000);
    float *again = malloc(sizeof(float) * 24000);
    start();
    set_p(PIANO_P_MODEL, (float)PIANO_MODEL_REED);
    tine_note(again, R, 64, 100, 24000);
    CHECK(memcmp(L, again, sizeof(float) * 24000) == 0, "reed not deterministic");
    free(again);
}

/* each instrument's decay along the keys: from C3 to C5 a piano's strings ring much shorter (decay_track as set), a
 * tine piano's tines about half as much (as measured on a recorded one), a reed piano's as much as a piano's */
static float t60_of(int model, int note, float *L, float *R)
{
    start();
    set_p(PIANO_P_MODEL, (float)model);
    set_p(PIANO_P_DECAY_TRACK, 0.9f);
    set_p(PIANO_P_KEY_SCATTER, 0.0f);
    set_p(PIANO_P_BEAT, 0.0f);
    tine_note(L, R, note, 30, 96000); /* softly: the pickups nearly linear, the fundamental follows the motion */
    const float f = fm_mtof((float)note);
    const float a = amp_at(L + 24000, 9600, f), b = amp_at(L + 72000, 9600, f);
    return 60.0f / (db(a, b) / 1.0f); /* 1 s apart */
}
static void decay_laws(float *L, float *R)
{
    float ratio[3];
    static const int models[3] = {PIANO_MODEL_ACOUSTIC, PIANO_MODEL_TINE, PIANO_MODEL_REED};
    for (int k = 0; k < 3; k++)
        ratio[k] = t60_of(models[k], 48, L, R) / t60_of(models[k], 72, L, R);
    printf("  T60 C3 / C5: acoustic %.2f, tines %.2f, reed %.2f (decay_track 0.9)\n", (double)ratio[0], (double)ratio[1],
           (double)ratio[2]);
    CHECK(ratio[1] < 0.8f * ratio[0] && ratio[1] > 1.1f, "tines' decay law: C3 / C5 %.2f (acoustic %.2f)",
          (double)ratio[1], (double)ratio[0]);
    CHECK(ratio[2] > 1.3f * ratio[1], "reed's decay law: C3 / C5 %.2f (tines %.2f)", (double)ratio[2], (double)ratio[1]);
}

void suite_piano(void)
{
    const int n = 48000 * 7; /* the longest test: the bass double decay */
    float *L = malloc(sizeof(float) * (size_t)n), *R = malloc(sizeof(float) * (size_t)n);
    in_tune(L, R);
    stiffness(L, R);
    hammer(L, R);
    double_decay(L, R);
    dampers(L, R);
    phantom(L, R);
    soundboard(L, R);
    bass_double_decay(L, R);
    voicing(L, R);
    irregular(L, R);
    instrument(L, R);
    sympathy(L, R);
    tines_in_tune(L, R);
    tines_pickup(L, R);
    tines_bell(L, R);
    tines_decay(L, R);
    tines_no_aliasing(L, R);
    tines_keys(L, R);
    measured(L, R);
    reed(L, R);
    decay_laws(L, R);
    board_rests();
    macros(L, R);
    bounded_and_deterministic(L, R);
    modes_left_out();
    optimized(L, R);
    free(L), free(R);
}
