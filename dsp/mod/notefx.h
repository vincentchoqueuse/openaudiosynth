/* notefx.h — the note effects of a part, between the keys and the engine, in a fixed order: chord (up to three
 * notes added to each, fixed intervals or the chords of the scale), scale (each note brought to the nearest note of
 * a scale), arpeggiator (the notes held played one at a time on the tempo's grid: up, down, up-down, as played or
 * random, over 1 to 4 octaves, with a gate and a hold) and random (velocity, a chance to skip, a chance to move a
 * note one step of the scale). What it plays goes out through a callback, each output note counted so that two
 * keys giving the same note end it only when both are released. No allocation; random draws from its own seed, so
 * the same input gives the same output.
 * References: the usual arpeggiator and scale-quantiser of hardware synths (behaviour, not code). */
#ifndef NOTEFX_H
#define NOTEFX_H

#include "../core/dsp.h"

#define NOTEFX_MAX_OUT 4 /* notes out of one key: itself and up to three added */
#define NOTEFX_HELD 16   /* keys the arpeggiator remembers */

enum { NOTEFX_CHORD_OFF = 0, NOTEFX_CHORD_OCTAVE, NOTEFX_CHORD_FIFTH, NOTEFX_CHORD_POWER, NOTEFX_CHORD_MAJOR,
       NOTEFX_CHORD_MINOR, NOTEFX_CHORD_SUS2, NOTEFX_CHORD_SUS4, NOTEFX_CHORD_MAJ7, NOTEFX_CHORD_MIN7, NOTEFX_CHORD_DOM7,
       NOTEFX_CHORD_TRIAD, NOTEFX_CHORD_SEVENTH, NOTEFX_CHORD_COUNT };
enum { NOTEFX_SCALE_OFF = 0, NOTEFX_SCALE_MAJOR, NOTEFX_SCALE_MINOR, NOTEFX_SCALE_DORIAN, NOTEFX_SCALE_PHRYGIAN,
       NOTEFX_SCALE_LYDIAN, NOTEFX_SCALE_MIXOLYDIAN, NOTEFX_SCALE_HARMONIC, NOTEFX_SCALE_PENTA_MAJOR,
       NOTEFX_SCALE_PENTA_MINOR, NOTEFX_SCALE_BLUES, NOTEFX_SCALE_COUNT };
enum { NOTEFX_ARP_OFF = 0, NOTEFX_ARP_UP, NOTEFX_ARP_DOWN, NOTEFX_ARP_UPDOWN, NOTEFX_ARP_PLAYED, NOTEFX_ARP_RANDOM,
       NOTEFX_ARP_COUNT };
#define NOTEFX_RATE_COUNT 6 /* 1/4, 1/8, 1/8t, 1/16, 1/16t, 1/32 */

extern const char *const notefx_chord_labels[NOTEFX_CHORD_COUNT + 1];
extern const char *const notefx_scale_labels[NOTEFX_SCALE_COUNT + 1];
extern const char *const notefx_arp_labels[NOTEFX_ARP_COUNT + 1];
extern const char *const notefx_rate_labels[NOTEFX_RATE_COUNT + 1];

typedef struct {
    int transpose;                  /* semitones added to each key first */
    int chord, scale, root;         /* NOTEFX_CHORD_*, NOTEFX_SCALE_*, 0..11 (C..B) */
    int arp, rate, octaves, hold;   /* NOTEFX_ARP_*, 0..NOTEFX_RATE_COUNT-1, 1..4, 0/1 */
    float gate;                     /* share of a step the arpeggiated note lasts, 0.05..1 */
    int random;                     /* 0/1 */
    float rnd_velocity, rnd_skip, rnd_pitch; /* 0..1 each */
    int dynamics;                   /* 0/1: the velocities reshaped as they come in (notefx_velocity) */
    float vel_gain, vel_compress, vel_curve, vel_min, vel_max; /* steps (of 127), 0..1, -1..1, 1..127, 1..127 */
} notefx_cfg_t;

/* an output note: on (velocity 0..1, at `offset` samples into the block) or off */
typedef void (*notefx_emit_fn)(void *ctx, int note, float velocity, int on, int offset);

typedef struct {
    notefx_cfg_t c;
    float sr;
    uint32_t rng, seed;
    uint8_t out[128][NOTEFX_MAX_OUT]; /* per key: the notes it plays now (0xFF: none) */
    uint8_t count[128];               /* per output note: how many keys or steps hold it */
    /* arpeggiator */
    uint8_t held[NOTEFX_HELD];        /* the keys, in the order played */
    int nheld, keys_down, latched;
    float velocity;                   /* of the last key */
    float next, off_at;               /* beats until the next step, until the sounding step ends (< 0: none) */
    int step, playing;                /* steps played; the note sounding (-1: none) */
} notefx_t;

void notefx_init(notefx_t *f, float sample_rate, uint32_t seed);
/* every note forgotten (nothing emitted: the caller silences the engine) */
void notefx_reset(notefx_t *f);
/* new settings; the arpeggiator switched off ends its note */
void notefx_set(notefx_t *f, const notefx_cfg_t *c, notefx_emit_fn emit, void *ctx);
/* a key's velocity (0..1) through the dynamics, when they are on: the touch's curve, the compression toward the
 * middle, the gain, then the floor and the ceiling; untouched when off */
float notefx_velocity(const notefx_cfg_t *c, float velocity);
/* is there anything to do (some effect on)? off: notes go straight through */
int notefx_active(const notefx_cfg_t *c);
void notefx_note_on(notefx_t *f, int key, float velocity, int offset, notefx_emit_fn emit, void *ctx);
void notefx_note_off(notefx_t *f, int key, notefx_emit_fn emit, void *ctx);
/* every key released and every output note ended */
void notefx_all_off(notefx_t *f, notefx_emit_fn emit, void *ctx);
/* the arpeggiator's clock: n samples at bpm (once per block, after the block's notes) */
void notefx_block(notefx_t *f, float bpm, int n, notefx_emit_fn emit, void *ctx);

#endif /* NOTEFX_H */
