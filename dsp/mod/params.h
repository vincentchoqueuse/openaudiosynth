/* params.h — parameter descriptors: the single source of truth for UIs, MIDI learn, presets, the
 * generated catalog and AI agents. Each descriptor carries its range, default, unit, curve, the names
 * of enumerated values and a one-line description of its effect on the sound.
 * The only place where 0..1 normalization exists; the DSP itself works in physical units. */
#ifndef PARAMS_H
#define PARAMS_H

#include "../core/dsp.h"

typedef enum {
    PARAM_LIN = 0, /* min + n*(max-min) */
    PARAM_EXP,     /* min*(max/min)^n, min > 0 (Hz, seconds, Q) */
    PARAM_DB,      /* linear in dB: the physical value is in dB */
    PARAM_INT      /* rounded integer (enumerations use labels) */
} param_curve_t;

typedef struct {
    uint16_t id;
    const char *name;           /* snake_case, unique within its table: used in patches */
    float min, max, def;        /* physical units */
    uint8_t curve;
    const char *unit;
    uint8_t realtime;           /* 1: can move continuously while playing (CC, modulation) without
                                   clicks; 0: a setting (model, mode, voice count...) */
    const char *const *labels;  /* NULL-terminated names of the values of an enumeration, or NULL */
    const char *role;           /* meaning in the shared vocabulary (spec/roles.json), e.g. "filter.cutoff" */
    const char *help;           /* effect on the sound, one line (NULL if DSP_PARAM_TEXT is 0) */
} param_desc_t;

/* Help strings cost flash; a target may drop them with -DDSP_PARAM_TEXT=0. */
#ifndef DSP_PARAM_TEXT
#define DSP_PARAM_TEXT 1
#endif
#if DSP_PARAM_TEXT
#define PARAM_HELP(s) (s)
#else
#define PARAM_HELP(s) NULL
#endif

/* Table entry: PARAM(ID, "name", "role", min, max, default, curve, "unit", realtime, labels, "help") */
#define PARAM(id_, name_, role_, min_, max_, def_, curve_, unit_, rt_, labels_, help_) \
    { (id_), (name_), (min_), (max_), (def_), (curve_), (unit_), (rt_), (labels_), (role_), PARAM_HELP(help_) }

/* The two settings of a physical engine's character (dsp_deviate in dsp/core/dsp.h): its serial number, and how far
 * it departs from its model; what_ says what moves, in this engine's words. */
#define PARAM_SEED(id_, role_, what_)                                                                               \
    PARAM(id_, "seed", role_, 1.0f, 9999.0f, 1.0f, PARAM_INT, "", 0, NULL,                                         \
          "the instrument's serial number: the same model made again, with its own small differences (" what_ ");" \
          " the same seed always gives the same one, 1 = the instrument as designed")
#define PARAM_DEVIATION(id_, role_, what_)                                                                        \
    PARAM(id_, "deviation", role_, 0.0f, 1.0f, 0.0f, PARAM_LIN, "", 1, NULL,                                      \
          "how far this instrument departs from its model, drawn from its seed: " what_ "; 0 = the model, 0.3 = " \
          "plausible but unknown, 1 = no such instrument")

/* Normalized value (clamped to 0..1) -> physical value. */
float param_from_norm(const param_desc_t *d, float norm);
/* Physical value -> normalized value 0..1. */
float param_to_norm(const param_desc_t *d, float value);
/* Index of the parameter called name in a table, or -1. */
int param_find(const param_desc_t *table, int count, const char *name);
/* Index of the parameter with this role in a table, or -1 (first match). */
int param_find_role(const param_desc_t *table, int count, const char *role);
/* Index of a label of an enumerated parameter, or -1. */
int param_label(const param_desc_t *d, const char *label);

/* Labels of every on/off switch (min 0, max 1, PARAM_INT). */
extern const char *const param_onoff_labels[];
/* The 128 MIDI notes by name (C-1 .. G9). */
extern const char *const param_note_labels[];
/* A key zone of a source: on/off, its lowest and highest notes, and a fade in semitones beyond them (the four
 * parameters of a source's MIDI filter; see keyzone_weight). */
#define PARAM_ZONE(ID, P, R, help)                                                                                  \
    PARAM((ID), P "_zone", R ".zone", 0.0f, 1.0f, 0.0f, PARAM_INT, "", 0, param_onoff_labels,                       \
          help ": its MIDI filter, the notes it plays on (off: every note)"),                                         \
    PARAM((ID) + 1, P "_key_low", R ".key_low", 0.0f, 127.0f, 0.0f, PARAM_INT, "", 0, param_note_labels,              \
          help ": the lowest note it plays on (with its filter on)"),                                                 \
    PARAM((ID) + 2, P "_key_high", R ".key_high", 0.0f, 127.0f, 127.0f, PARAM_INT, "", 0, param_note_labels,          \
          help ": the highest note it plays on (with its filter on)"),                                                \
    PARAM((ID) + 3, P "_key_fade", R ".key_fade", 0.0f, 24.0f, 0.0f, PARAM_LIN, "st", 0, NULL,                         \
          help ": how gradually it fades out past its lowest and highest notes, in semitones (0: at once)")
/* how much of a source a note plays: 1 inside its zone [lo, hi], falling linearly to 0 over `fade` semitones
 * beyond it (0: none beyond), 1 everywhere when its zone is off. */
static inline float keyzone_weight(int on, float note, float lo, float hi, float fade)
{
    if (!on)
        return 1.0f;
    const float out = note < lo ? lo - note : note > hi ? note - hi : 0.0f;
    if (out <= 0.0f)
        return 1.0f;
    return fade > 0.0f && out < fade ? 1.0f - out / fade : 0.0f;
}
extern const char *const param_voice_mode_labels[]; /* poly, mono, legato */
extern const char *const param_glide_mode_labels[]; /* always, legato */
extern const char *const param_lfo_wave_labels[];   /* sine, tri, saw, square, sh */
/* Labels of the oversampling setting of the nonlinear filters (0..2 -> 1x, 2x, 4x; factor = 1 << value). */
extern const char *const param_oversample_labels[];
#define PARAM_OVERSAMPLE(ID, def, help) \
    PARAM(ID, "oversample", "filter.oversample", 0.0f, 2.0f, def, PARAM_INT, "", 0, param_oversample_labels, help)

/* The analog imperfections shared by the analog oscillators (dsp/voice/analog.h), after an engine's "drift" (the
 * walk's deviation): the parts' tolerance, the drift's time constant, the phase jitter. */
#define ANALOG_PARAMS(TOL, TIME, JIT)                                                                              \
    PARAM(TOL, "tolerance", "voice.tolerance", 0.0f, 10.0f, 2.0f, PARAM_LIN, "cent", 0, NULL,                    \
          "static offset of each oscillator, drawn once (the tolerance of its parts): up to this many cents"),     \
    PARAM(TIME, "drift_time", "voice.drift_time", 0.5f, 20.0f, 3.0f, PARAM_EXP, "s", 0, NULL,                    \
          "time constant of the drift: how slowly each oscillator wanders"),                                      \
    PARAM(JIT, "jitter", "voice.jitter", 0.0f, 3.0f, 0.2f, PARAM_LIN, "cent", 0, NULL,                          \
          "phase jitter: a little white noise on each oscillator's pitch, irregular beats (keep it very light)")

#endif /* PARAMS_H */
