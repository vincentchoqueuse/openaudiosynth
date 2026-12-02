/* seq.c — an offline sequencer: events are sorted by time and fed to the synth with their sample offset
 * inside each SYNTH_BLOCK chunk (see seq.h). */
#include "seq.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "mod/params.h"

void seq_init(seq_t *s)
{
    s->n = 0;
    s->cap = 256;
    s->ev = malloc(sizeof(seq_event_t) * (size_t)s->cap);
}

void seq_free(seq_t *s)
{
    free(s->ev);
    s->ev = NULL;
    s->n = s->cap = 0;
}

static seq_event_t *seq_add(seq_t *s, float t, int kind)
{
    if (s->n == s->cap) {
        s->cap *= 2;
        s->ev = realloc(s->ev, sizeof(seq_event_t) * (size_t)s->cap);
    }
    seq_event_t *e = &s->ev[s->n];
    memset(e, 0, sizeof *e);
    e->t = t;
    e->order = s->n++;
    e->kind = (uint8_t)kind;
    return e;
}

void seq_midi(seq_t *s, float t, uint8_t a, uint8_t b, uint8_t c)
{
    seq_event_t *e = seq_add(s, t, SEQ_MIDI);
    e->len = ((a & 0xF0) == 0xC0 || (a & 0xF0) == 0xD0) ? 2 : 3;
    e->msg[0] = a;
    e->msg[1] = b;
    e->msg[2] = c;
}

void seq_note(seq_t *s, float t, int note, int vel, float dur)
{
    seq_midi(s, t, 0x90, (uint8_t)note, (uint8_t)vel);
    seq_midi(s, t + dur, 0x80, (uint8_t)note, 0);
}

void seq_param_norm(seq_t *s, float t, int id, float norm)
{
    seq_event_t *e = seq_add(s, t, SEQ_PARAM);
    e->id = id;
    e->value = norm;
}

void seq_engine(seq_t *s, float t, synth_engine_t eng)
{
    seq_event_t *e = seq_add(s, t, SEQ_ENGINE);
    e->id = (int)eng;
}

void seq_kit(seq_t *s, float t, const void *kit, size_t bytes)
{
    seq_event_t *e = seq_add(s, t, SEQ_KIT);
    e->kit = kit;
    e->kit_bytes = bytes;
}

static int cmp_ev(const void *a, const void *b)
{
    const seq_event_t *x = a, *y = b;
    if (x->t != y->t)
        return x->t < y->t ? -1 : 1;
    return x->order - y->order;
}

int seq_render(seq_t *s, float sr, float seconds, float **Lp, float **Rp)
{
    const int frames = seconds > 0.0f ? (int)(seconds * sr) : 0;
    float *L = calloc((size_t)frames + 1, sizeof(float)), *R = calloc((size_t)frames + 1, sizeof(float));
    if (!L || !R) {
        free(L);
        free(R);
        *Lp = *Rp = NULL;
        return -1;
    }
    qsort(s->ev, (size_t)s->n, sizeof(seq_event_t), cmp_ev);
    synth_init(synth_default(), sr);
    int next = 0;
    for (int pos = 0; pos < frames; pos += SYNTH_BLOCK) {
        const int n = frames - pos < SYNTH_BLOCK ? frames - pos : SYNTH_BLOCK;
        while (next < s->n && (int)(s->ev[next].t * sr) < pos + n) {
            const seq_event_t *e = &s->ev[next++];
            int off = (int)(e->t * sr) - pos;
            if (off < 0)
                off = 0;
            switch (e->kind) {
            case SEQ_MIDI: synth_midi(synth_default(), e->msg, e->len, off); break;
            case SEQ_PARAM: synth_set_param(synth_default(), e->id, e->value); break;
            case SEQ_KIT: synth_part_kit(synth_default(), 0, e->kit, e->kit_bytes); break;
            default: synth_set_engine(synth_default(), (synth_engine_t)e->id); break;
            }
        }
        synth_render(synth_default(), L + pos, R + pos, n);
    }
    *Lp = L;
    *Rp = R;
    return frames;
}
