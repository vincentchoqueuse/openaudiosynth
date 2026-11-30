/* notefx.c — chord, scale, arpeggiator and random on a part's notes (see notefx.h). */
#include "notefx.h"
#include "../core/fastmath.h"

const char *const notefx_chord_labels[NOTEFX_CHORD_COUNT + 1] = {
    "off", "octave", "fifth", "power", "major", "minor", "sus2", "sus4", "maj7", "min7", "dom7", "triad", "seventh", NULL};
const char *const notefx_scale_labels[NOTEFX_SCALE_COUNT + 1] = {
    "off", "major", "minor", "dorian", "phrygian", "lydian", "mixolydian", "harmonic_minor", "pentatonic_major",
    "pentatonic_minor", "blues", NULL};
const char *const notefx_arp_labels[NOTEFX_ARP_COUNT + 1] = {"off", "up", "down", "updown", "played", "random", NULL};
const char *const notefx_rate_labels[NOTEFX_RATE_COUNT + 1] = {"1/4", "1/8", "1/8t", "1/16", "1/16t", "1/32", NULL};
static const float RATE_BEATS[NOTEFX_RATE_COUNT] = {1.0f, 0.5f, 1.0f / 3.0f, 0.25f, 1.0f / 6.0f, 0.125f};

/* the fixed chords: semitones added (0 ends the list); the last two are built on the scale (steps of it) */
static const int8_t CHORDS[NOTEFX_CHORD_COUNT][3] = {
    {0}, {12}, {7}, {7, 12}, {4, 7}, {3, 7}, {2, 7}, {5, 7}, {4, 7, 11}, {3, 7, 10}, {4, 7, 10}, {0}, {0}};
/* the scales: the semitones of their notes above the root */
static const uint16_t SCALES[NOTEFX_SCALE_COUNT] = {
    0xFFF, /* off: every note */
    (1 << 0) | (1 << 2) | (1 << 4) | (1 << 5) | (1 << 7) | (1 << 9) | (1 << 11),
    (1 << 0) | (1 << 2) | (1 << 3) | (1 << 5) | (1 << 7) | (1 << 8) | (1 << 10),
    (1 << 0) | (1 << 2) | (1 << 3) | (1 << 5) | (1 << 7) | (1 << 9) | (1 << 10),
    (1 << 0) | (1 << 1) | (1 << 3) | (1 << 5) | (1 << 7) | (1 << 8) | (1 << 10),
    (1 << 0) | (1 << 2) | (1 << 4) | (1 << 6) | (1 << 7) | (1 << 9) | (1 << 11),
    (1 << 0) | (1 << 2) | (1 << 4) | (1 << 5) | (1 << 7) | (1 << 9) | (1 << 10),
    (1 << 0) | (1 << 2) | (1 << 3) | (1 << 5) | (1 << 7) | (1 << 8) | (1 << 11),
    (1 << 0) | (1 << 2) | (1 << 4) | (1 << 7) | (1 << 9),
    (1 << 0) | (1 << 3) | (1 << 5) | (1 << 7) | (1 << 10),
    (1 << 0) | (1 << 3) | (1 << 5) | (1 << 6) | (1 << 7) | (1 << 10),
};

static inline int clampn(int n) { return n < 0 ? 0 : n > 127 ? 127 : n; }
/* the scale the chords of the scale and the random steps follow: the one chosen, or major when none is */
static inline uint16_t mask_of(const notefx_cfg_t *c) { return SCALES[c->scale > 0 ? c->scale : NOTEFX_SCALE_MAJOR]; }
static inline int in_mask(uint16_t m, int root, int n) { return (m >> (((n - root) % 12 + 12) % 12)) & 1; }

/* the nearest note of the scale (a tie goes down) */
static int quantize(const notefx_cfg_t *c, int n)
{
    if (c->scale <= 0)
        return n;
    const uint16_t m = SCALES[c->scale];
    for (int d = 0; d < 7; d++) {
        if (in_mask(m, c->root, n - d))
            return clampn(n - d);
        if (in_mask(m, c->root, n + d))
            return clampn(n + d);
    }
    return n;
}

/* `steps` notes of the scale up (or down, negative) from n, itself in the scale */
static int scale_step(const notefx_cfg_t *c, int n, int steps)
{
    const uint16_t m = mask_of(c);
    const int dir = steps < 0 ? -1 : 1;
    for (int k = 0; k != steps && n > 0 && n < 127;) {
        n += dir;
        if (in_mask(m, c->root, n))
            k += dir;
    }
    return clampn(n);
}

/* a key's notes, after the chord and the scale: written to out (0xFF after the last), how many */
static int expand(const notefx_cfg_t *c, int key, uint8_t out[NOTEFX_MAX_OUT])
{
    int n = 0;
    const int base = quantize(c, clampn(key + c->transpose));
    out[n++] = (uint8_t)base;
    if (c->chord == NOTEFX_CHORD_TRIAD || c->chord == NOTEFX_CHORD_SEVENTH) {
        const int b = c->scale > 0 ? base : scale_step(c, scale_step(c, base, -1), 1); /* on the scale itself */
        for (int k = 1; k <= (c->chord == NOTEFX_CHORD_SEVENTH ? 3 : 2); k++)
            out[n++] = (uint8_t)scale_step(c, b, 2 * k);
    } else if (c->chord > 0 && c->chord < NOTEFX_CHORD_COUNT)
        for (int k = 0; k < 3 && CHORDS[c->chord][k]; k++)
            out[n++] = (uint8_t)clampn(quantize(c, base + CHORDS[c->chord][k]));
    int m = 0; /* each note once */
    for (int i = 0; i < n; i++) {
        int dup = 0;
        for (int j = 0; j < m; j++)
            dup |= out[j] == out[i];
        if (!dup)
            out[m++] = out[i];
    }
    for (int i = m; i < NOTEFX_MAX_OUT; i++)
        out[i] = 0xFF;
    return m;
}

static void out_on(notefx_t *f, int note, float v, int offset, notefx_emit_fn emit, void *ctx)
{
    if (f->count[note] < 255)
        f->count[note]++;
    emit(ctx, note, v, 1, offset);
}

static void out_off(notefx_t *f, int note, notefx_emit_fn emit, void *ctx)
{
    if (f->count[note] && --f->count[note] == 0)
        emit(ctx, note, 0.0f, 0, 0);
}

/* random: the velocity varied, or the note moved a step of the scale (draws in a fixed order: deterministic) */
static float rnd_velocity(notefx_t *f, float v)
{
    if (!f->c.random || f->c.rnd_velocity <= 0.0f)
        return v;
    return dsp_clampf(v * (1.0f + f->c.rnd_velocity * 0.6f * dsp_rand_bipolar(&f->rng)), 0.05f, 1.0f);
}
static int rnd_skip(notefx_t *f) { return f->c.random && f->c.rnd_skip > 0.0f && dsp_rand_unipolar(&f->rng) < f->c.rnd_skip; }
static int rnd_pitch(notefx_t *f, int n)
{
    if (!f->c.random || f->c.rnd_pitch <= 0.0f || dsp_rand_unipolar(&f->rng) >= f->c.rnd_pitch)
        return n;
    return scale_step(&f->c, quantize(&f->c, n), dsp_rand_unipolar(&f->rng) < 0.5f ? -1 : 1);
}

void notefx_reset(notefx_t *f)
{
    for (int k = 0; k < 128; k++) {
        for (int i = 0; i < NOTEFX_MAX_OUT; i++)
            f->out[k][i] = 0xFF;
        f->count[k] = 0;
    }
    f->nheld = f->keys_down = f->latched = 0;
    f->velocity = 0.8f;
    f->next = 0.0f;
    f->off_at = -1.0f;
    f->step = 0;
    f->playing = -1;
    f->rng = dsp_seed(f->seed);
}

void notefx_init(notefx_t *f, float sr, uint32_t seed)
{
    f->sr = sr;
    f->seed = seed;
    f->c = (notefx_cfg_t){.rate = 3, .octaves = 1, .gate = 0.5f, .rnd_velocity = 0.3f};
    notefx_reset(f);
}

float notefx_velocity(const notefx_cfg_t *c, float v)
{
    if (!c->dynamics)
        return v;
    if (c->vel_curve != 0.0f && v > 0.0f) /* v^(2^(-1.58 curve)): a curve of +1 is v^(1/3), -1 is v^3 */
        v = fm_exp2(fm_exp2(-1.5849625f * c->vel_curve) * fm_log2(v));
    const float mid = 64.0f / 127.0f;
    v = mid + (v - mid) * (1.0f - c->vel_compress) + c->vel_gain * (1.0f / 127.0f);
    const float lo = c->vel_min * (1.0f / 127.0f), hi = dsp_maxf(c->vel_max, c->vel_min) * (1.0f / 127.0f);
    return dsp_clampf(v, lo, hi);
}

int notefx_active(const notefx_cfg_t *c) { return c->chord > 0 || c->scale > 0 || c->arp > 0 || c->random; }

static void arp_stop(notefx_t *f, notefx_emit_fn emit, void *ctx)
{
    if (f->playing >= 0)
        out_off(f, f->playing, emit, ctx);
    f->playing = -1;
    f->off_at = -1.0f;
}

void notefx_set(notefx_t *f, const notefx_cfg_t *c, notefx_emit_fn emit, void *ctx)
{
    const int arp_was = f->c.arp;
    f->c = *c;
    f->c.octaves = dsp_clampi(c->octaves, 1, 4);
    f->c.rate = dsp_clampi(c->rate, 0, NOTEFX_RATE_COUNT - 1);
    f->c.gate = dsp_clampf(c->gate, 0.05f, 1.0f);
    if (arp_was && !f->c.arp) { /* the keys still held fall silent: pressed again they play */
        arp_stop(f, emit, ctx);
        f->nheld = f->latched = 0;
    }
}

void notefx_note_on(notefx_t *f, int key, float v, int offset, notefx_emit_fn emit, void *ctx)
{
    if (key < 0 || key > 127)
        return;
    if (f->c.arp) {
        if (f->latched && f->keys_down == 0) /* hold: a new chord replaces the one kept */
            f->nheld = f->latched = 0;
        f->keys_down++;
        for (int i = 0; i < f->nheld; i++)
            if (f->held[i] == key)
                return;
        if (f->nheld == NOTEFX_HELD) { /* the oldest forgotten */
            for (int i = 1; i < NOTEFX_HELD; i++)
                f->held[i - 1] = f->held[i];
            f->nheld--;
        }
        f->held[f->nheld++] = (uint8_t)key;
        f->velocity = v;
        if (f->nheld == 1 && f->playing < 0) { /* the first key starts the grid, on it */
            f->next = -(float)offset; /* negative: samples into this block, turned into beats by notefx_block */
            f->step = 0;
        }
        return;
    }
    for (int i = 0; i < NOTEFX_MAX_OUT; i++) /* a key pressed again: its old notes end first */
        if (f->out[key][i] != 0xFF)
            out_off(f, f->out[key][i], emit, ctx), f->out[key][i] = 0xFF;
    if (rnd_skip(f))
        return;
    uint8_t notes[NOTEFX_MAX_OUT];
    const int n = expand(&f->c, key, notes);
    const float vel = rnd_velocity(f, v);
    for (int i = 0; i < n; i++) {
        const int note = rnd_pitch(f, notes[i]);
        f->out[key][i] = (uint8_t)note;
        out_on(f, note, vel, offset, emit, ctx);
    }
}

void notefx_note_off(notefx_t *f, int key, notefx_emit_fn emit, void *ctx)
{
    if (key < 0 || key > 127)
        return;
    for (int i = 0; i < NOTEFX_MAX_OUT; i++)
        if (f->out[key][i] != 0xFF)
            out_off(f, f->out[key][i], emit, ctx), f->out[key][i] = 0xFF;
    if (!f->c.arp)
        return;
    if (f->keys_down > 0)
        f->keys_down--;
    if (f->c.hold) {
        if (f->keys_down == 0)
            f->latched = 1; /* the notes kept until the next key */
        return;
    }
    for (int i = 0; i < f->nheld; i++)
        if (f->held[i] == key) {
            for (int j = i + 1; j < f->nheld; j++)
                f->held[j - 1] = f->held[j];
            f->nheld--;
            break;
        }
    if (f->nheld == 0)
        arp_stop(f, emit, ctx);
}

void notefx_all_off(notefx_t *f, notefx_emit_fn emit, void *ctx)
{
    arp_stop(f, emit, ctx);
    for (int k = 0; k < 128; k++)
        for (int i = 0; i < NOTEFX_MAX_OUT; i++)
            if (f->out[k][i] != 0xFF)
                out_off(f, f->out[k][i], emit, ctx), f->out[k][i] = 0xFF;
    f->nheld = f->keys_down = f->latched = 0;
}

/* the note of step `step`: the keys' notes (chord and scale), over the octaves, in the arpeggiator's order */
static int arp_note(notefx_t *f, int step)
{
    uint8_t base[NOTEFX_HELD * NOTEFX_MAX_OUT];
    int n = 0;
    for (int i = 0; i < f->nheld; i++) {
        uint8_t notes[NOTEFX_MAX_OUT];
        const int m = expand(&f->c, f->held[i], notes);
        for (int j = 0; j < m; j++) {
            int dup = 0;
            for (int k = 0; k < n; k++)
                dup |= base[k] == notes[j];
            if (!dup)
                base[n++] = notes[j];
        }
    }
    if (!n)
        return -1;
    if (f->c.arp != NOTEFX_ARP_PLAYED) /* low to high (insertion sort: a few notes) */
        for (int i = 1; i < n; i++)
            for (int j = i; j > 0 && base[j - 1] > base[j]; j--) {
                const uint8_t t = base[j];
                base[j] = base[j - 1], base[j - 1] = t;
            }
    const int len = n * f->c.octaves;
    int k;
    switch (f->c.arp) {
    case NOTEFX_ARP_DOWN: k = len - 1 - step % len; break;
    case NOTEFX_ARP_UPDOWN: {
        const int period = len > 1 ? 2 * len - 2 : 1, p = step % period;
        k = p < len ? p : period - p;
        break;
    }
    case NOTEFX_ARP_RANDOM: k = (int)(dsp_rand_unipolar(&f->rng) * (float)len) % len; break;
    default: k = step % len; break; /* up, played */
    }
    return clampn(base[k % n] + 12 * (k / n));
}

void notefx_block(notefx_t *f, float bpm, int n, notefx_emit_fn emit, void *ctx)
{
    if (!f->c.arp)
        return;
    const float spb = 60.0f * f->sr / dsp_maxf(bpm, 1.0f), bps = 1.0f / spb; /* samples per beat, beats per sample */
    const float len = RATE_BEATS[f->c.rate], span = (float)n * bps;
    if (f->next < 0.0f) /* started by a key `-next` samples into this block */
        f->next = -f->next * bps;
    for (int guard = 0; guard < 64; guard++) { /* the steps and ends due in this block, in time order */
        const int has_off = f->playing >= 0 && f->off_at >= 0.0f && f->off_at < span;
        const int has_step = f->nheld > 0 && f->next < span;
        if (!has_off && !has_step)
            break;
        if (has_off && (!has_step || f->off_at <= f->next)) {
            out_off(f, f->playing, emit, ctx);
            f->playing = -1;
            f->off_at = -1.0f;
            continue;
        }
        if (f->playing >= 0) /* a gate of 1: ends as the next starts */
            out_off(f, f->playing, emit, ctx), f->playing = -1;
        const int note = arp_note(f, f->step++);
        if (note >= 0 && !rnd_skip(f)) {
            const int at = (int)(f->next * spb);
            f->playing = rnd_pitch(f, note);
            out_on(f, f->playing, rnd_velocity(f, f->velocity), at < n ? at : n - 1, emit, ctx);
            f->off_at = f->next + len * f->c.gate;
        }
        f->next += len;
    }
    f->next -= span;
    if (f->off_at >= 0.0f)
        f->off_at -= span;
}
