/* test_notefx.c — the note effects (dsp/mod/notefx.h): chords (fixed and of the scale), the scale's nearest note,
 * an output note shared by two keys ending only with the second, the arpeggiator (order, octaves, its grid on the
 * tempo to the sample, gate, hold), random (skip, determinism), and through the synth: an arpeggio sounds, and
 * every voice ends after the keys. */
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "engines/micro.h"
#include "global_params.h"
#include "mod/notefx.h"
#include "synth.h"
#include "test.h"

#define SR 48000.0f

typedef struct { int note, on, offset; long t; } ev_t;
static ev_t evs[4096];
static int nev;
static long now; /* sample at the start of the block, for the events' times */

static void emit(void *ctx, int note, float v, int on, int offset)
{
    (void)ctx, (void)v;
    if (nev < 4096)
        evs[nev++] = (ev_t){note, on, offset, now + offset};
}

static notefx_t f;
static void setup(notefx_cfg_t c)
{
    notefx_init(&f, SR, 7u);
    notefx_set(&f, &c, emit, 0);
    nev = 0;
    now = 0;
}
static int ons(int *out, int max) /* the notes switched on, in order */
{
    int k = 0;
    for (int i = 0; i < nev && k < max; i++)
        if (evs[i].on)
            out[k++] = evs[i].note;
    return k;
}
static void run(float bpm, long samples)
{
    for (long t = 0; t < samples; t += 32) {
        notefx_block(&f, bpm, 32, emit, 0);
        now += 32;
    }
}

static void test_chords(void)
{
    int o[8], k;
    setup((notefx_cfg_t){.chord = NOTEFX_CHORD_MAJOR, .rate = 3, .octaves = 1, .gate = 0.5f});
    notefx_note_on(&f, 60, 0.8f, 0, emit, 0);
    k = ons(o, 8);
    CHECK(k == 3 && o[0] == 60 && o[1] == 64 && o[2] == 67, "major chord: %d notes %d %d %d", k, o[0], o[1], o[2]);
    notefx_note_off(&f, 60, emit, 0);
    int offs = 0;
    for (int i = 0; i < nev; i++)
        offs += !evs[i].on;
    CHECK(offs == 3, "major chord: %d notes ended of 3", offs);

    /* the triad of C major on D: D F A */
    setup((notefx_cfg_t){.chord = NOTEFX_CHORD_TRIAD, .scale = NOTEFX_SCALE_MAJOR, .root = 0, .rate = 3, .octaves = 1, .gate = 0.5f});
    notefx_note_on(&f, 62, 0.8f, 0, emit, 0);
    k = ons(o, 8);
    CHECK(k == 3 && o[0] == 62 && o[1] == 65 && o[2] == 69, "triad of the scale on D: %d %d %d", o[0], o[1], o[2]);

    /* the scale: C# in C major goes to C (a tie goes down), F# in A minor to F, E stays */
    setup((notefx_cfg_t){.scale = NOTEFX_SCALE_MAJOR, .root = 0, .rate = 3, .octaves = 1, .gate = 0.5f});
    notefx_note_on(&f, 61, 0.8f, 0, emit, 0);
    notefx_note_on(&f, 64, 0.8f, 0, emit, 0);
    k = ons(o, 8);
    CHECK(k == 2 && o[0] == 60 && o[1] == 64, "C major: C# -> %d, E -> %d", o[0], o[1]);
    setup((notefx_cfg_t){.scale = NOTEFX_SCALE_MINOR, .root = 9, .rate = 3, .octaves = 1, .gate = 0.5f});
    notefx_note_on(&f, 66, 0.8f, 0, emit, 0);
    k = ons(o, 8);
    CHECK(k == 1 && o[0] == 65, "A minor: F# -> %d (F)", o[0]);

    /* an octave chord on C4 and C5 share C5: it ends with the second key only */
    setup((notefx_cfg_t){.chord = NOTEFX_CHORD_OCTAVE, .rate = 3, .octaves = 1, .gate = 0.5f});
    notefx_note_on(&f, 60, 0.8f, 0, emit, 0);
    notefx_note_on(&f, 72, 0.8f, 0, emit, 0);
    nev = 0;
    notefx_note_off(&f, 60, emit, 0);
    CHECK(nev == 1 && evs[0].note == 60 && !evs[0].on, "shared note: releasing C4 ends %d notes (first %d)", nev, evs[0].note);
    nev = 0;
    notefx_note_off(&f, 72, emit, 0);
    CHECK(nev == 2, "shared note: releasing C5 ends %d notes of 2", nev);
}

static void test_arp(void)
{
    int o[64], k;
    /* up over two octaves, 1/16 at 120 bpm: a step every 6000 samples, from the key's own sample */
    setup((notefx_cfg_t){.arp = NOTEFX_ARP_UP, .rate = 3, .octaves = 2, .gate = 0.5f});
    notefx_note_on(&f, 64, 0.8f, 10, emit, 0);
    notefx_note_on(&f, 60, 0.8f, 10, emit, 0);
    notefx_note_on(&f, 67, 0.8f, 10, emit, 0);
    run(120.0f, 48000);
    k = ons(o, 64);
    static const int want[8] = {60, 64, 67, 72, 76, 79, 60, 64};
    int same = k == 8;
    for (int i = 0; same && i < 8; i++)
        same = o[i] == want[i];
    CHECK(same, "arp up, 2 octaves: %d notes, %d %d %d %d %d %d", k, o[0], o[1], o[2], o[3], o[4], o[5]);
    int grid = 1, gate = 1, on_t = -1;
    for (int i = 0, s = 0; i < nev; i++) {
        if (evs[i].on) {
            grid &= evs[i].t == 10 + 6000L * s++;
            on_t = (int)evs[i].t;
        } else if (on_t >= 0)
            gate &= labs(evs[i].t - (on_t + 3000)) <= 32; /* ends are block-accurate */
    }
    CHECK(grid, "arp up: the steps are not on the grid of 6000 samples from the key");
    CHECK(gate, "arp up: a gate of 0.5 does not end each note half a step later (within a block)");

    /* up-down over C E G: C E G E C E ... */
    setup((notefx_cfg_t){.arp = NOTEFX_ARP_UPDOWN, .rate = 3, .octaves = 1, .gate = 0.5f});
    notefx_note_on(&f, 60, 0.8f, 0, emit, 0), notefx_note_on(&f, 64, 0.8f, 0, emit, 0), notefx_note_on(&f, 67, 0.8f, 0, emit, 0);
    run(120.0f, 36000);
    k = ons(o, 64);
    CHECK(k == 6 && o[0] == 60 && o[1] == 64 && o[2] == 67 && o[3] == 64 && o[4] == 60 && o[5] == 64,
          "arp updown: %d %d %d %d %d %d", o[0], o[1], o[2], o[3], o[4], o[5]);

    /* released: it stops; with hold it goes on, and the next key starts a new arpeggio */
    setup((notefx_cfg_t){.arp = NOTEFX_ARP_UP, .rate = 3, .octaves = 1, .gate = 0.5f});
    notefx_note_on(&f, 60, 0.8f, 0, emit, 0);
    run(120.0f, 12000);
    notefx_note_off(&f, 60, emit, 0);
    nev = 0;
    run(120.0f, 24000);
    CHECK(ons(o, 64) == 0, "arp: notes after the keys are released");
    setup((notefx_cfg_t){.arp = NOTEFX_ARP_UP, .rate = 3, .octaves = 1, .gate = 0.5f, .hold = 1});
    notefx_note_on(&f, 60, 0.8f, 0, emit, 0), notefx_note_on(&f, 64, 0.8f, 0, emit, 0);
    notefx_note_off(&f, 60, emit, 0), notefx_note_off(&f, 64, emit, 0);
    run(120.0f, 24000);
    CHECK(ons(o, 64) == 4, "arp hold: %d notes after release, 4 wanted", ons(o, 64));
    notefx_note_on(&f, 67, 0.8f, 0, emit, 0);
    nev = 0;
    run(120.0f, 12000);
    k = ons(o, 64);
    CHECK(k == 2 && o[0] == 67 && o[1] == 67, "arp hold: the next key alone (%d notes, %d)", k, o[0]);
}

static void test_random(void)
{
    int o[64];
    setup((notefx_cfg_t){.random = 1, .rnd_skip = 1.0f, .rate = 3, .octaves = 1, .gate = 0.5f});
    for (int n = 60; n < 72; n++)
        notefx_note_on(&f, n, 0.8f, 0, emit, 0);
    CHECK(ons(o, 64) == 0, "random skip 1: %d notes played", ons(o, 64));
    /* the same keys twice: the same notes */
    int a[64], na, b[64], nb;
    for (int run2 = 0; run2 < 2; run2++) {
        setup((notefx_cfg_t){.random = 1, .rnd_skip = 0.3f, .rnd_pitch = 0.5f, .scale = NOTEFX_SCALE_MINOR, .root = 9,
                             .arp = NOTEFX_ARP_RANDOM, .rate = 4, .octaves = 3, .gate = 0.8f});
        notefx_note_on(&f, 57, 0.8f, 0, emit, 0), notefx_note_on(&f, 60, 0.8f, 0, emit, 0);
        run(130.0f, 96000);
        if (run2 == 0)
            na = ons(a, 64);
        else
            nb = ons(b, 64);
    }
    CHECK(na == nb && na > 10 && memcmp(a, b, sizeof(int) * (size_t)na) == 0, "random arp not deterministic (%d, %d notes)", na, nb);
}

/* through the synth: a held chord arpeggiated sounds; the keys released, every voice ends */
static void test_synth_arp(void)
{
    static float L[96000], R[96000];
    synth_t *s = synth_default();
    synth_init(s, SR);
    synth_set_engine(s, SYNTH_ENGINE_VA);
    synth_part_param(s, 0, SYNTH_PART_ARP, 1.0f / 5.0f);         /* up */
    synth_part_param(s, 0, SYNTH_PART_ARP_OCTAVES, 1.0f / 3.0f); /* 2 */
    const uint8_t on1[3] = {0x90, 48, 100}, on2[3] = {0x90, 55, 100}, off1[3] = {0x80, 48, 0}, off2[3] = {0x80, 55, 0};
    synth_midi(s, on1, 3, 0), synth_midi(s, on2, 3, 0);
    for (int i = 0; i < 48000; i += 64)
        synth_render(s, L + i, R + i, 64);
    synth_midi(s, off1, 3, 0), synth_midi(s, off2, 3, 0);
    for (int i = 48000; i < 96000; i += 64)
        synth_render(s, L + i, R + i, 64);
    float held = 0.0f, after = 0.0f;
    for (int i = 0; i < 48000; i++)
        held = fmaxf(held, fabsf(L[i]));
    for (int i = 90000; i < 96000; i++)
        after = fmaxf(after, fabsf(L[i]));
    printf("  synth arp: peak %.3f while held, %.5f a second after\n", (double)held, (double)after);
    CHECK(held > 0.05f && after < 1e-3f, "synth arp: peak %.3f held, %.5f after release", (double)held, (double)after);
}

/* dynamics: off, or on at their neutral settings, a velocity is untouched; the gain adds steps, the compression
 * halves the spread around 64, the curve softens or hardens the touch, min and max bound it */
static void test_dynamics(void)
{
    notefx_cfg_t c = {0};
    c.vel_min = 1.0f, c.vel_max = 127.0f;
    const float v100 = 100.0f / 127.0f, v20 = 20.0f / 127.0f;
    CHECK(notefx_velocity(&c, v100) == v100, "dynamics off changed a velocity");
    c.dynamics = 1;
    CHECK(fabsf(notefx_velocity(&c, v100) - v100) < 1e-6f, "dynamics at rest changed a velocity: %g",
          (double)(127.0f * notefx_velocity(&c, v100)));
    c.vel_gain = -20.0f;
    CHECK(fabsf(127.0f * notefx_velocity(&c, v100) - 80.0f) < 0.01f, "dynamics gain -20: 100 -> %.2f",
          (double)(127.0f * notefx_velocity(&c, v100)));
    c.vel_gain = 0.0f, c.vel_compress = 0.5f;
    CHECK(fabsf(127.0f * notefx_velocity(&c, v100) - 82.0f) < 0.01f && fabsf(127.0f * notefx_velocity(&c, v20) - 42.0f) < 0.01f,
          "dynamics compress 0.5: 100 -> %.2f, 20 -> %.2f (82, 42 expected)", (double)(127.0f * notefx_velocity(&c, v100)),
          (double)(127.0f * notefx_velocity(&c, v20)));
    c.vel_compress = 0.0f, c.vel_curve = -1.0f;
    const float soft = notefx_velocity(&c, 0.5f);
    c.vel_curve = 1.0f;
    const float hard = notefx_velocity(&c, 0.5f);
    CHECK(fabsf(soft - 0.125f) < 1e-3f && fabsf(hard - 0.7937f) < 1e-3f, "dynamics curve: 0.5 -> %.4f (softer), %.4f (harder)",
          (double)soft, (double)hard);
    c.vel_curve = 0.0f, c.vel_min = 30.0f, c.vel_max = 90.0f;
    CHECK(fabsf(127.0f * notefx_velocity(&c, v100) - 90.0f) < 0.01f && fabsf(127.0f * notefx_velocity(&c, v20) - 30.0f) < 0.01f,
          "dynamics min 30 max 90: 100 -> %.2f, 20 -> %.2f", (double)(127.0f * notefx_velocity(&c, v100)),
          (double)(127.0f * notefx_velocity(&c, v20)));

    /* in a part: the dynamics on with a gain of -60 play a note of velocity 127 like one of 67 (micro: level follows
     * velocity) */
    float lev[2];
    for (int k = 0; k < 2; k++) {
        static float l[9600], r[9600];
        synth_t *s = synth_default();
        synth_init(s, 48000.0f);
        synth_set_engine(s, SYNTH_ENGINE_MICRO);
        synth_set_param(s, MICRO_P_VELOCITY, 1.0f);
        synth_set_param(s, MICRO_P_SUSTAIN, 1.0f);
        if (k) {
            synth_set_param(s, SYNTH_PART_DYNAMICS, 1.0f);
            synth_set_param(s, SYNTH_PART_VELOCITY_GAIN, param_to_norm(synth_part_param_info(SYNTH_PART_VELOCITY_GAIN -
                                                                                              SYNTH_PART_PARAM), -60.0f));
        }
        const uint8_t on[3] = {0x90, 69, 127};
        synth_midi(s, on, 3, 0);
        for (int i = 0; i < 9600; i += 64)
            synth_render(s, l + i, r + i, 64);
        lev[k] = rms(l + 4800, 4800);
    }
    CHECK(fabsf(lev[1] / lev[0] - 67.0f / 127.0f) < 0.05f, "dynamics in a part: level x%.3f (x%.3f expected)",
          (double)(lev[1] / lev[0]), (double)(67.0f / 127.0f));
}

void suite_notefx(void)
{
    test_dynamics();
    test_chords();
    test_arp();
    test_random();
    test_synth_arp();
}
