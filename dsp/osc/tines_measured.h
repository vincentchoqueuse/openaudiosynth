/* tines_measured.h — the modes of a note of the measured tine piano (the piano engine's model "measured"), from the
 * table measured with ESPRIT on a recorded instrument (tines_data.c): the nearest sampled note's modes, transposed,
 * and the two velocity layers around the blow crossfaded; then the player's settings on top (more or less bark:
 * the harmonics above the fundamental; more or less bell: the tine's inharmonic modes; longer or shorter decays).
 * Reference: the table's (jRhodes3d by Jeff Learman, CC-BY 4.0); ESPRIT (Roy & Kailath, IEEE TASSP 1989). */
#ifndef TINES_MEASURED_H
#define TINES_MEASURED_H

#include "tines_data.h"

#define TINES_MEASURED_MAX (2 * TINES_DATA_MODES) /* two layers crossfaded */

typedef struct {
    float ratio; /* frequency / the note's f0 */
    float decay; /* 1/s */
    float amp;   /* at the blow (normalized: about 1 for the whole note) */
    float phase; /* rad, of a sine */
} tines_measured_mode_t;

/* note (MIDI), velocity 0..1; bark and bell: 1 as recorded (the harmonics above the fundamental and the bell scaled
 * by bark^log2(ratio) and bell); decay_scale multiplies every decay time. Writes up to TINES_MEASURED_MAX modes,
 * returns how many. */
int tines_measured_modes(float note, float velocity, float bark, float bell, float decay_scale,
                         tines_measured_mode_t *out);

#endif /* TINES_MEASURED_H */
