/* params.c — normalized <-> physical conversions according to the descriptor's curve. */
#include "params.h"
#include "../core/fastmath.h"

const char *const param_onoff_labels[] = {"off", "on", NULL};
/* the 128 MIDI notes by name, C-1 .. G9 (60 = C4) */
const char *const param_note_labels[] = {
    "C-1", "C#-1", "D-1", "D#-1", "E-1", "F-1", "F#-1", "G-1", "G#-1", "A-1", "A#-1", "B-1", "C0", "C#0", "D0",
    "D#0", "E0", "F0", "F#0", "G0", "G#0", "A0", "A#0", "B0", "C1", "C#1", "D1", "D#1", "E1", "F1", "F#1", "G1",
    "G#1", "A1", "A#1", "B1", "C2", "C#2", "D2", "D#2", "E2", "F2", "F#2", "G2", "G#2", "A2", "A#2", "B2", "C3",
    "C#3", "D3", "D#3", "E3", "F3", "F#3", "G3", "G#3", "A3", "A#3", "B3", "C4", "C#4", "D4", "D#4", "E4", "F4",
    "F#4", "G4", "G#4", "A4", "A#4", "B4", "C5", "C#5", "D5", "D#5", "E5", "F5", "F#5", "G5", "G#5", "A5", "A#5",
    "B5", "C6", "C#6", "D6", "D#6", "E6", "F6", "F#6", "G6", "G#6", "A6", "A#6", "B6", "C7", "C#7", "D7", "D#7",
    "E7", "F7", "F#7", "G7", "G#7", "A7", "A#7", "B7", "C8", "C#8", "D8", "D#8", "E8", "F8", "F#8", "G8", "G#8",
    "A8", "A#8", "B8", "C9", "C#9", "D9", "D#9", "E9", "F9", "F#9", "G9", NULL};
const char *const param_voice_mode_labels[] = {"poly", "mono", "legato", NULL};
const char *const param_glide_mode_labels[] = {"always", "legato", NULL};
const char *const param_lfo_wave_labels[] = {"sine", "tri", "saw", "square", "sh", NULL};
const char *const param_oversample_labels[] = {"1x", "2x", "4x", NULL};

float param_from_norm(const param_desc_t *d, float norm)
{
    const float n = dsp_clampf(norm, 0.0f, 1.0f);
    switch (d->curve) {
    case PARAM_EXP: /* the ends exactly (the approximate log and exp would land a hair short) */
        return n <= 0.0f ? d->min : n >= 1.0f ? d->max : d->min * fm_exp2(n * fm_log2(d->max / d->min));
    case PARAM_INT: {
        const float v = d->min + n * (d->max - d->min);
        return (float)(int32_t)(v >= 0.0f ? v + 0.5f : v - 0.5f);
    }
    case PARAM_LIN:
    case PARAM_DB:
    default:
        return d->min + n * (d->max - d->min);
    }
}

float param_to_norm(const param_desc_t *d, float value)
{
    const float v = dsp_clampf(value, d->min, d->max);
    if (d->max == d->min)
        return 0.0f;
    if (d->curve == PARAM_EXP)
        return fm_log2(v / d->min) / fm_log2(d->max / d->min);
    return (v - d->min) / (d->max - d->min);
}

/* Small strcmp: dsp/ does not depend on the C library. */
static int same(const char *a, const char *b)
{
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return *a == *b;
}

int param_find(const param_desc_t *table, int count, const char *name)
{
    for (int i = 0; i < count; i++)
        if (same(table[i].name, name))
            return i;
    return -1;
}

int param_label(const param_desc_t *d, const char *label)
{
    for (int i = 0; d->labels && d->labels[i]; i++)
        if (same(d->labels[i], label))
            return i;
    return -1;
}

int param_find_role(const param_desc_t *table, int count, const char *role)
{
    for (int i = 0; i < count; i++)
        if (table[i].role && same(table[i].role, role))
            return i;
    return -1;
}
