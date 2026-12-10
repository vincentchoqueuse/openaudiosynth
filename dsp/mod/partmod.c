/* partmod.c — modulation layer of a part (see partmod.h). */
#include "partmod.h"
#include "../core/fastmath.h"

static const char *const src_labels[] = {"none", "macro1", "macro2", "macro3", "macro4", "macro5", "macro6", "macro7",
                                         "macro8", "mlfo1", "mlfo2", "mseg1", "mseg2", "mod_wheel", "aftertouch",
                                         "pitch_bend", "velocity", "note", "random", "wander", "seq1", "seq2", "slip",
                                         NULL};
static const char *const wave_labels[] = {"sine", "tri", "saw", "square", "sh", "fourier", "wiener", NULL};
static const char *const mlfo_wave_labels[] = {"sine", "tri", "saw", "square", "sh", "fourier", "wiener", NULL};
static const char *const slip_curve_labels[] = {"linear", "exp", "log", "random", NULL};
static const char *const slip_dir_labels[] = {"both", "up", "down", NULL};
static const char *const mode_labels[] = {"oneshot", "loop_held", "loop_free", NULL};
static const char *const time_labels[] = {"seconds", "beats", NULL};
static const char *const vsrc_labels[] = {"none", "vmseg", "vlfo", "velocity", "note", "random", "pressure",
                                          "slide", NULL};
static const char *const vdst_labels[] = {"pitch", "level", "pan", "brightness", "timbre", NULL};
static const char *const point_labels[] = {"none", "1", "2", "3", "4", "5", "6", "7", "8",
                                           "9", "10", "11", "12", "13", "14", "15", "16", NULL};


#define MACRO(K) PARAM(PM_MACRO(K - 1), "macro" #K, "macro" #K ".value", 0.0f, 1.0f, 0.0f, PARAM_LIN, "", 1, NULL, \
                       "macro knob " #K ": moves its targets (map*) and drives the routes whose source is macro" #K)
/* part MSEG K locked to the grid */
#define MSEG_LOCK(K)                                                                                                  \
    PARAM(PM_MSEG_LOCK(K - 1), "mseg" #K "_lock", "mseg" #K ".lock", 0.0f, 1.0f, 0.0f, PARAM_INT, "", 0,             \
          param_onoff_labels, "locked to the tempo grid: the whole shape repeats over its length (in beats when "      \
          "synced) from the song's start, whatever the notes: a periodic envelope, as a side-chain pump on every beat")
#define SQV(K, I)                                                                                                    \
    PARAM(PM_SEQ(K - 1, PM_SQ_VALUE + I - 1), "seq" #K "_s" #I, "seq" #K ".step" #I ".value", 0.0f, 1.0f, 0.0f, PARAM_LIN, "", 1, \
          NULL, "step sequencer " #K ": the value of step " #I " (0..1, like every source)")
#define SEQ(K, def_steps)                                                                                            \
    PARAM(PM_SEQ(K - 1, PM_SQ_STEPS), "seq" #K "_steps", "seq" #K ".steps", 1.0f, 16.0f, def_steps, PARAM_INT, "", 0,  \
          NULL, "step sequencer " #K ": how many steps it plays before it starts again"),                            \
    PARAM(PM_SEQ(K - 1, PM_SQ_SYNC), "seq" #K "_sync", "seq" #K ".sync", 1.0f, (float)(TEMPO_DIV_COUNT - 1), 3.0f,      \
          PARAM_INT, "", 0, tempo_div_labels + 1, "step sequencer " #K ": the length of a step, a tempo division "  \
          "(locked to the beat from the song's start)"),                                                              \
    PARAM(PM_SEQ(K - 1, PM_SQ_GLIDE), "seq" #K "_glide", "seq" #K ".glide", 0.0f, 1.0f, 0.0f, PARAM_LIN, "", 1, NULL,  \
          "step sequencer " #K ": how much of each step it spends gliding to the next (0: steps, 1: a smooth line)"), \
    SQV(K, 1), SQV(K, 2), SQV(K, 3), SQV(K, 4), SQV(K, 5), SQV(K, 6), SQV(K, 7), SQV(K, 8), SQV(K, 9), SQV(K, 10),     \
    SQV(K, 11), SQV(K, 12), SQV(K, 13), SQV(K, 14), SQV(K, 15), SQV(K, 16)
#define LFO(K, rate)                                                                                                \
    PARAM(PM_LFO(K - 1, PM_LFO_RATE), "mlfo" #K "_rate", "mlfo" #K ".rate", 0.01f, 50.0f, rate, PARAM_EXP, "Hz", 1,  \
          NULL, "part LFO " #K " rate when not synced"),                                                           \
    PARAM(PM_LFO(K - 1, PM_LFO_SYNC), "mlfo" #K "_sync", "mlfo" #K ".sync", 0.0f, (float)(TEMPO_DIV_COUNT - 1),     \
          0.0f, PARAM_INT, "", 0, tempo_div_labels, "off = free rate; a division = one cycle per division, locked to the beat"), \
    PARAM(PM_LFO(K - 1, PM_LFO_WAVE), "mlfo" #K "_wave", "mlfo" #K ".waveform", 0.0f, 6.0f, 0.0f, PARAM_INT, "", 0,  \
          mlfo_wave_labels, "part LFO " #K " shape (bipolar; sh = random steps; fourier = its harmonics; wiener = a periodic random walk; a side-chain pump: a part MSEG's Duck shape, locked to the grid)"), \
    PARAM(PM_LFO(K - 1, PM_LFO_RETRIG), "mlfo" #K "_retrig", "mlfo" #K ".retrigger", 0.0f, 1.0f, 0.0f, PARAM_INT,  \
          "", 0, param_onoff_labels, "free LFO restarts when a note starts on a silent part")

/* Fourier coefficients of harmonic H of LFO L (named "<lfo>_a<H>", "<lfo>_b<H>"); default: b1 = 1 (a sine) */
#define FOURIER(L, NAME, H)                                                                                        \
    PARAM(PM_FOURIER(L, H - 1, 0), NAME "_a" #H, NAME ".harmonic" #H ".a", -1.0f, 1.0f, 0.0f, PARAM_LIN, "", 1, NULL,    \
          "Fourier shape: cosine coefficient of harmonic " #H),                                                     \
    PARAM(PM_FOURIER(L, H - 1, 1), NAME "_b" #H, NAME ".harmonic" #H ".b", -1.0f, 1.0f, H == 1 ? 1.0f : 0.0f, PARAM_LIN, \
          "", 1, NULL, "Fourier shape: sine coefficient of harmonic " #H)

#define PT(K, I, t, l)                                                                                               \
    PARAM(PM_MSEG_PT(K - 1, I - 1, PM_PT_TIME), "mseg" #K "_t" #I, "mseg" #K ".point" #I ".time", 0.0f, 32.0f, t,    \
          PARAM_LIN, "", 1, NULL, "time to reach point " #I " from the previous one (seconds or beats, see sync)"), \
    PARAM(PM_MSEG_PT(K - 1, I - 1, PM_PT_LEVEL), "mseg" #K "_l" #I, "mseg" #K ".point" #I ".level", 0.0f, 1.0f, l,   \
          PARAM_LIN, "", 1, NULL, "level of point " #I),                                                           \
    PARAM(PM_MSEG_PT(K - 1, I - 1, PM_PT_CURVE), "mseg" #K "_c" #I, "mseg" #K ".point" #I ".curve", -1.0f, 1.0f,     \
          0.0f, PARAM_LIN, "", 1, NULL, "curve of the segment ending at point " #I " (0 straight, + fast start, - slow start)")

#define MSEG(K)                                                                                                      \
    PARAM(PM_MSEG(K - 1, PM_MSEG_MODE), "mseg" #K "_mode", "mseg" #K ".mode", 0.0f, 2.0f, 0.0f, PARAM_INT, "", 0,    \
          mode_labels, "oneshot; loop_held = repeat loop_start..loop_end while a note is held; loop_free = always"), \
    PARAM(PM_MSEG(K - 1, PM_MSEG_SYNC), "mseg" #K "_sync", "mseg" #K ".sync", 0.0f, 1.0f, 0.0f, PARAM_INT, "", 0,    \
          time_labels, "point times in seconds or in beats (follows the tempo)"),                                  \
    PARAM(PM_MSEG(K - 1, PM_MSEG_POINTS), "mseg" #K "_points", "mseg" #K ".points", 2.0f, 16.0f, 4.0f, PARAM_INT, "",\
          0, NULL, "number of points used"),                                                                        \
    PARAM(PM_MSEG(K - 1, PM_MSEG_SUSTAIN), "mseg" #K "_sustain", "mseg" #K ".sustain", 0.0f, 16.0f, 3.0f, PARAM_INT, \
          "", 0, point_labels, "point held while a note is held (none = no hold)"),                                \
    PARAM(PM_MSEG(K - 1, PM_MSEG_LOOP_START), "mseg" #K "_loop_start", "mseg" #K ".loop_start", 0.0f, 16.0f, 0.0f,   \
          PARAM_INT, "", 0, point_labels, "first point of the loop"),                                              \
    PARAM(PM_MSEG(K - 1, PM_MSEG_LOOP_END), "mseg" #K "_loop_end", "mseg" #K ".loop_end", 0.0f, 16.0f, 0.0f,         \
          PARAM_INT, "", 0, point_labels, "last point of the loop"),                                               \
    PT(K, 1, 0.0f, 0.0f), PT(K, 2, 0.01f, 1.0f), PT(K, 3, 0.3f, 0.6f), PT(K, 4, 0.5f, 0.0f), PT(K, 5, 0.1f, 0.0f),     \
    PT(K, 6, 0.1f, 0.0f), PT(K, 7, 0.1f, 0.0f), PT(K, 8, 0.1f, 0.0f), PT(K, 9, 0.1f, 0.0f), PT(K, 10, 0.1f, 0.0f),     \
    PT(K, 11, 0.1f, 0.0f), PT(K, 12, 0.1f, 0.0f), PT(K, 13, 0.1f, 0.0f), PT(K, 14, 0.1f, 0.0f), PT(K, 15, 0.1f, 0.0f), \
    PT(K, 16, 0.1f, 0.0f)

#define ROUTE(R)                                                                                                     \
    PARAM(PM_ROUTE(R - 1, PM_R_SRC), "route" #R "_source", "route" #R ".source", 0.0f, (float)(PM_SRC_COUNT - 1),    \
          0.0f, PARAM_INT, "", 0, src_labels, "route " #R ": modulation source"),                                   \
    PARAM(PM_ROUTE(R - 1, PM_R_DST), "route" #R "_destination", "route" #R ".destination", 0.0f,                    \
          (float)PM_MAP_DST_MAX, 0.0f, PARAM_INT, "", 0, NULL,                                                      \
          "route " #R ": the parameter modulated, the engine's or an effect's (by name in patches; must be "      \
          "realtime), none = 0"),                                                                                    \
    PARAM(PM_ROUTE(R - 1, PM_R_FROM), "route" #R "_from", "route" #R ".from", -1.0f, 2.0f, 0.0f, PARAM_LIN, "", 1, \
          NULL, "route " #R ": where the source at 0 takes the destination, in its normalized range (in patches, in "  \
          "its units)"),                                                                                           \
    PARAM(PM_ROUTE(R - 1, PM_R_VIA), "route" #R "_via", "route" #R ".via", 0.0f, (float)(PM_SRC_COUNT - 1), 0.0f,    \
          PARAM_INT, "", 0, src_labels, "route " #R ": optional second source scaling the route's move")
#define ROUTE_TO(R)                                                                                                  \
    PARAM(PM_ROUTE_TO(R - 1), "route" #R "_to", "route" #R ".to", -1.0f, 2.0f, 0.0f, PARAM_LIN, "", 1, NULL,           \
          "route " #R ": where the source at 1 takes the destination (from = to: the route does nothing)")

static const char *const macro_labels[] = {"none", "macro1", "macro2", "macro3", "macro4", "macro5", "macro6", "macro7",
                                           "macro8", NULL};

/* A macro target: while its macro is set, the destination follows the macro from `from` (macro at 0) to `to`
 * (macro at 1), in fractions of the destination's range, so it moves along the destination's own curve (Hz
 * exponentially...). Several targets on one destination add their travel to the first one's `from`. Routes add
 * on top. In patches: the "macros" section (docs/patch_format.md), physical values. */
#define MAP(K)                                                                                                       \
    PARAM(PM_MAP(K - 1, PM_M_MACRO), "map" #K "_macro", "map" #K ".macro", 0.0f, (float)PM_MACROS, 0.0f, PARAM_INT,  \
          "", 0, macro_labels, "macro target " #K ": the macro that drives it (none = off)"),                      \
    PARAM(PM_MAP(K - 1, PM_M_DST), "map" #K "_destination", "map" #K ".destination", 0.0f, (float)PM_MAP_DST_MAX,    \
          0.0f, PARAM_INT, "", 0, NULL,                                                                             \
          "macro target " #K ": the parameter moved, an engine one or the master / an effect (by name in patches)"), \
    PARAM(PM_MAP(K - 1, PM_M_FROM), "map" #K "_from", "map" #K ".from", 0.0f, 1.0f, 0.0f, PARAM_LIN, "", 1, NULL,      \
          "macro target " #K ": the destination's value with the macro at 0, as a fraction of its range"),          \
    PARAM(PM_MAP(K - 1, PM_M_TO), "map" #K "_to", "map" #K ".to", 0.0f, 1.0f, 1.0f, PARAM_LIN, "", 1, NULL,            \
          "macro target " #K ": the destination's value with the macro at 1, as a fraction of its range")

#define VPT(I, t, l)                                                                                                \
    PARAM(PM_VMSEG_PT(I - 1, PM_PT_TIME), "vmseg_t" #I, "vmseg.point" #I ".time", 0.0f, 32.0f, t, PARAM_LIN, "", 1,   \
          NULL, "per-voice MSEG: time to reach point " #I " (seconds or beats)"),                                  \
    PARAM(PM_VMSEG_PT(I - 1, PM_PT_LEVEL), "vmseg_l" #I, "vmseg.point" #I ".level", 0.0f, 1.0f, l, PARAM_LIN, "", 1, \
          NULL, "per-voice MSEG: level of point " #I),                                                              \
    PARAM(PM_VMSEG_PT(I - 1, PM_PT_CURVE), "vmseg_c" #I, "vmseg.point" #I ".curve", -1.0f, 1.0f, 0.0f, PARAM_LIN, "", \
          1, NULL, "per-voice MSEG: curve of the segment ending at point " #I)
#define VROUTE(R)                                                                                                    \
    PARAM(PM_VROUTE(R - 1, PM_VR_SRC), "vroute" #R "_source", "vroute" #R ".source", 0.0f, (float)(VM_SRC_COUNT - 1), \
          0.0f, PARAM_INT, "", 0, vsrc_labels, "per-voice route " #R ": source (each note has its own value)"),     \
    PARAM(PM_VROUTE(R - 1, PM_VR_DST), "vroute" #R "_destination", "vroute" #R ".destination", 0.0f,                 \
          (float)(VM_DST_COUNT - 1), 0.0f, PARAM_INT, "", 0, vdst_labels,                                           \
          "per-voice route " #R ": pitch (+/-12 st), level (+/-24 dB), pan, brightness (+/-4 oct), timbre"),       \
    PARAM(PM_VROUTE(R - 1, PM_VR_FROM), "vroute" #R "_from", "vroute" #R ".from", -1.0f, 1.0f, 0.0f, PARAM_LIN, "",  \
          1, NULL, "per-voice route " #R ": the move at source 0, in fractions of the destination's full scale")
#define VROUTE_TO(R)                                                                                                 \
    PARAM(PM_VROUTE_TO(R - 1), "vroute" #R "_to", "vroute" #R ".to", -1.0f, 1.0f, 0.0f, PARAM_LIN, "", 1, NULL,       \
          "per-voice route " #R ": the move at source 1 (from = to: the route does nothing)")

#define MACRO_CC(K)                                                                                                  \
    PARAM(PM_MACRO_CC(K - 1), "macro" #K "_cc", "macro" #K ".cc", 0.0f, 119.0f, (float)(101 + K), PARAM_INT, "", 0,  \
          NULL, "MIDI CC that turns macro " #K " (0 = none; default 102..109, a free range)")

const param_desc_t partmod_params[PM_COUNT] = {
    MACRO(1), MACRO(2), MACRO(3), MACRO(4), MACRO(5), MACRO(6), MACRO(7), MACRO(8),
    LFO(1, 0.5f), LFO(2, 0.1f),
    MSEG(1), MSEG(2),
    ROUTE(1), ROUTE(2), ROUTE(3), ROUTE(4), ROUTE(5), ROUTE(6), ROUTE(7), ROUTE(8),
    PARAM(PM_VMSEG(PM_MSEG_MODE), "vmseg_mode", "vmseg.mode", 0.0f, 2.0f, 0.0f, PARAM_INT, "", 0, mode_labels,
          "per-voice MSEG (one per note, starts with the note): oneshot, loop_held, loop_free"),
    PARAM(PM_VMSEG(PM_MSEG_SYNC), "vmseg_sync", "vmseg.sync", 0.0f, 1.0f, 0.0f, PARAM_INT, "", 0, time_labels,
          "per-voice MSEG times in seconds or beats"),
    PARAM(PM_VMSEG(PM_MSEG_POINTS), "vmseg_points", "vmseg.points", 2.0f, 16.0f, 4.0f, PARAM_INT, "", 0, NULL,
          "per-voice MSEG: number of points"),
    PARAM(PM_VMSEG(PM_MSEG_SUSTAIN), "vmseg_sustain", "vmseg.sustain", 0.0f, 16.0f, 3.0f, PARAM_INT, "", 0, point_labels,
          "per-voice MSEG: point held while the key is down"),
    PARAM(PM_VMSEG(PM_MSEG_LOOP_START), "vmseg_loop_start", "vmseg.loop_start", 0.0f, 16.0f, 0.0f, PARAM_INT, "", 0,
          point_labels, "per-voice MSEG: first point of the loop"),
    PARAM(PM_VMSEG(PM_MSEG_LOOP_END), "vmseg_loop_end", "vmseg.loop_end", 0.0f, 16.0f, 0.0f, PARAM_INT, "", 0,
          point_labels, "per-voice MSEG: last point of the loop"),
    VPT(1, 0.0f, 0.0f), VPT(2, 0.01f, 1.0f), VPT(3, 0.3f, 0.6f), VPT(4, 0.5f, 0.0f), VPT(5, 0.1f, 0.0f), VPT(6, 0.1f, 0.0f),
    VPT(7, 0.1f, 0.0f), VPT(8, 0.1f, 0.0f), VPT(9, 0.1f, 0.0f), VPT(10, 0.1f, 0.0f), VPT(11, 0.1f, 0.0f),
    VPT(12, 0.1f, 0.0f), VPT(13, 0.1f, 0.0f), VPT(14, 0.1f, 0.0f), VPT(15, 0.1f, 0.0f), VPT(16, 0.1f, 0.0f),
    PARAM(PM_VLFO(PM_VLFO_RATE), "vlfo_rate", "vlfo.rate", 0.01f, 50.0f, 5.0f, PARAM_EXP, "Hz", 1, NULL,
          "per-voice LFO rate (each note's LFO starts at its note-on)"),
    PARAM(PM_VLFO(PM_VLFO_SYNC), "vlfo_sync", "vlfo.sync", 0.0f, (float)(TEMPO_DIV_COUNT - 1), 0.0f, PARAM_INT, "", 0,
          tempo_div_labels, "per-voice LFO: off = free rate, or a tempo division"),
    PARAM(PM_VLFO(PM_VLFO_WAVE), "vlfo_wave", "vlfo.waveform", 0.0f, 6.0f, 0.0f, PARAM_INT, "", 0, wave_labels,
          "per-voice LFO shape (fourier = its harmonics; wiener = a periodic random walk)"),
    VROUTE(1), VROUTE(2), VROUTE(3), VROUTE(4),
    MAP(1),  MAP(2),  MAP(3),  MAP(4),  MAP(5),  MAP(6),  MAP(7),  MAP(8),
    MAP(9),  MAP(10), MAP(11), MAP(12), MAP(13), MAP(14), MAP(15), MAP(16),
    MAP(17), MAP(18), MAP(19), MAP(20), MAP(21), MAP(22), MAP(23), MAP(24),
    MAP(25), MAP(26), MAP(27), MAP(28), MAP(29), MAP(30), MAP(31), MAP(32),
    MACRO_CC(1), MACRO_CC(2), MACRO_CC(3), MACRO_CC(4), MACRO_CC(5), MACRO_CC(6), MACRO_CC(7), MACRO_CC(8),
    FOURIER(0, "mlfo1", 1), FOURIER(0, "mlfo1", 2), FOURIER(0, "mlfo1", 3), FOURIER(0, "mlfo1", 4),
    FOURIER(0, "mlfo1", 5), FOURIER(0, "mlfo1", 6), FOURIER(0, "mlfo1", 7), FOURIER(0, "mlfo1", 8),
    FOURIER(1, "mlfo2", 1), FOURIER(1, "mlfo2", 2), FOURIER(1, "mlfo2", 3), FOURIER(1, "mlfo2", 4),
    FOURIER(1, "mlfo2", 5), FOURIER(1, "mlfo2", 6), FOURIER(1, "mlfo2", 7), FOURIER(1, "mlfo2", 8),
    FOURIER(2, "vlfo", 1), FOURIER(2, "vlfo", 2), FOURIER(2, "vlfo", 3), FOURIER(2, "vlfo", 4),
    FOURIER(2, "vlfo", 5), FOURIER(2, "vlfo", 6), FOURIER(2, "vlfo", 7), FOURIER(2, "vlfo", 8),
    PARAM(PM_WANDER, "wander", "wander.amount", 0.0f, 1.0f, 0.0f, PARAM_LIN, "", 1, NULL,
          "slow random drift of the eight macros, each on its own walk: the sound moves by itself through what its macros reach and never comes back the same way (0.2 alive, 0.5 always changing, 1 = up to a third of each macro's travel)"),
    PARAM(PM_WANDER_RATE, "wander_rate", "wander.rate", 0.01f, 2.0f, 0.08f, PARAM_EXP, "Hz", 1, NULL,
          "how often the walks change direction: 0.02 Hz glacial, 0.08 Hz a slow breath, 0.5 Hz and more restless"),
    MSEG_LOCK(1), MSEG_LOCK(2),
    ROUTE_TO(1), ROUTE_TO(2), ROUTE_TO(3), ROUTE_TO(4), ROUTE_TO(5), ROUTE_TO(6), ROUTE_TO(7), ROUTE_TO(8),
    VROUTE_TO(1), VROUTE_TO(2), VROUTE_TO(3), VROUTE_TO(4),
    SEQ(1, 8.0f), SEQ(2, 16.0f),
    PARAM(PM_SLIP(PM_SL_PAUSE), "slip_pause", "slip.pause", 0.1f, 60.0f, 4.0f, PARAM_EXP, "s", 1, NULL,
          "slip, a source that rests then moves now and then: the mean rest between two movements (0.5 s restless, 4 s now and then, 20 s and more rare events)"),
    PARAM(PM_SLIP(PM_SL_VARY), "slip_vary", "slip.vary", 0.0f, 1.0f, 0.6f, PARAM_LIN, "", 1, NULL,
          "how much each rest and each depth is left to chance: 0 a regular movement always as deep, 1 rests from nothing to twice the mean and depths from nothing to full"),
    PARAM(PM_SLIP(PM_SL_CHANCE), "slip_chance", "slip.chance", 0.0f, 1.0f, 1.0f, PARAM_LIN, "", 1, NULL,
          "the chance that a rest ends in a movement (1: always, 0.5: one time in two, 0: never)"),
    PARAM(PM_SLIP(PM_SL_TIME), "slip_time", "slip.time", 0.02f, 10.0f, 0.5f, PARAM_EXP, "s", 1, NULL,
          "how long a movement lasts, out and back (0.05 s a hiccup, 0.5 s a bend, 3 s and more a slow dive)"),
    PARAM(PM_SLIP(PM_SL_CURVE), "slip_curve", "slip.curve", 0.0f, 3.0f, 0.0f, PARAM_INT, "", 0, slip_curve_labels,
          "the way out and back: a line, exp (leaves slowly, arrives fast: a drop), log (leaves at once, settles: a "
          "bend), or one of the three drawn at each movement"),
    PARAM(PM_SLIP(PM_SL_DIR), "slip_direction", "slip.direction", 0.0f, 2.0f, 0.0f, PARAM_INT, "", 0, slip_dir_labels,
          "which way the movements go: either way, only above the rest value or only below it"),
};
_Static_assert(VM_ROUTES == 4, "partmod_params lists 4 per-voice routes");

/* An MSEG shape from its block of parameters (the part's MSEGs and the notes' share the layout); sustain and loop
 * points are 1-based in the parameters, 0 = none. */
static void shape_from(mseg_shape_t *s, const float *p)
{
    s->count = (int)p[PM_MSEG_POINTS];
    s->mode = (int)p[PM_MSEG_MODE];
    s->sustain = (int)p[PM_MSEG_SUSTAIN] - 1;
    s->loop_start = (int)p[PM_MSEG_LOOP_START] - 1;
    s->loop_end = (int)p[PM_MSEG_LOOP_END] - 1;
    for (int i = 0; i < MSEG_POINTS; i++) {
        s->time[i] = p[PM_MSEG_HEAD + i * PM_PT_COUNT + PM_PT_TIME];
        s->level[i] = p[PM_MSEG_HEAD + i * PM_PT_COUNT + PM_PT_LEVEL];
        s->curve[i] = p[PM_MSEG_HEAD + i * PM_PT_COUNT + PM_PT_CURVE];
    }
}

static void build_vcfg(partmod_t *m)
{
    voicemod_cfg_t *c = &m->vcfg;
    shape_from(&c->shape, &m->p[PM_VMSEG(0)]);
    c->mseg_sync = (int)m->p[PM_VMSEG(PM_MSEG_SYNC)];
    c->lfo_div = (int)m->p[PM_VLFO(PM_VLFO_SYNC)];
    c->lfo_rate = c->lfo_div > 0 ? tempo_div_beats[c->lfo_div] : m->p[PM_VLFO(PM_VLFO_RATE)];
    c->lfo_wave = (int)m->p[PM_VLFO(PM_VLFO_WAVE)];
    for (int i = 0; i < 2 * PM_FOURIER_H; i++)
        c->fourier[i] = m->p[PM_FOURIER(PM_LFOS, 0, 0) + i];
    c->routes = 0;
    for (int r = 0; r < VM_ROUTES; r++) {
        c->src[r] = (int)m->p[PM_VROUTE(r, PM_VR_SRC)];
        c->dst[r] = (int)m->p[PM_VROUTE(r, PM_VR_DST)];
        /* the range as offset + slope on the source's own values: a bipolar source folded to 0..1 */
        const float from = m->p[PM_VROUTE(r, PM_VR_FROM)], span = m->p[PM_VROUTE_TO(r)] - from;
        const int bi = voicemod_src_bipolar(c->src[r]);
        c->offset[r] = span == 0.0f ? 0.0f : bi ? from + 0.5f * span : from;
        c->slope[r] = bi ? 0.5f * span : span;
        if (c->src[r] > 0 && span != 0.0f)
            c->routes++;
    }
    m->vcfg_dirty = 0;
}

void partmod_tuning(partmod_t *m, const float *offsets, int root)
{
    m->vcfg.tuning = offsets;
    m->vcfg.tuning_root = root;
}

void partmod_mpe(partmod_t *m, int on, float bend_range)
{
    m->vcfg.mpe = on;
    m->vcfg.mpe_bend_range = bend_range;
}

static void count_routes(partmod_t *m)
{
    m->n_routes = 0;
    for (int r = 0; r < PM_ROUTES; r++)
        if ((int)m->p[PM_ROUTE(r, PM_R_SRC)] > 0 && (int)m->p[PM_ROUTE(r, PM_R_DST)] > 0 &&
            m->p[PM_ROUTE(r, PM_R_FROM)] != m->p[PM_ROUTE_TO(r)])
            m->n_routes++;
}

static void count_maps(partmod_t *m)
{
    m->n_maps = 0;
    for (int k = 0; k < PM_MAPS; k++)
        if ((int)m->p[PM_MAP(k, PM_M_MACRO)] > 0 && (int)m->p[PM_MAP(k, PM_M_DST)] > 0)
            m->n_maps++;
}

static void build_shapes(partmod_t *m)
{
    for (int k = 0; k < PM_MSEGS; k++)
        shape_from(&m->shape[k], &m->p[PM_MSEG(k, 0)]);
    m->shape_dirty = 0;
}

void partmod_init(partmod_t *m, float sample_rate, uint32_t seed)
{
    m->sr = sample_rate;
    m->rng = dsp_seed(seed);
    for (int i = 0; i < PM_COUNT; i++)
        m->p[i] = partmod_params[i].def;
    for (int i = 0; i < PM_SRC_COUNT; i++)
        m->src[i] = 0.0f;
    for (int k = 0; k < PM_LFOS; k++)
        m->lfo_phase[k] = m->lfo_sh[k] = 0.0f;
    m->wd_rng = dsp_seed(seed * 131u + 0x3A7Du);
    for (int k = 0; k < PM_MACROS; k++) { /* each walk starts somewhere else in its first segment */
        m->wd_from[k] = 0.0f;
        m->wd_to[k] = dsp_rand_bipolar(&m->wd_rng);
        m->wd_ph[k] = 0.5f * (dsp_rand_bipolar(&m->wd_rng) + 1.0f);
        m->wd[k] = 0.0f;
    }
    m->sl_rng = dsp_seed(seed * 257u + 0x51D9u);
    m->sl_ph = 1.0f, m->sl_t = -1.0f, m->sl_amp = 0.0f, m->sl_curve = PM_SLIP_LINEAR;
    for (int k = 0; k <= PM_LFOS; k++) /* a different walk for each LFO, the same at every start */
        voicemod_wiener_build(m->wiener[k], seed * 31u + 0x5717u + (uint32_t)k);
    for (int i = 0; i < VM_WIENER_N; i++)
        m->vcfg.wiener[i] = m->wiener[PM_LFOS][i];
    build_shapes(m);
    for (int k = 0; k < PM_MSEGS; k++)
        mseg_reset(&m->mseg[k], &m->shape[k]);
    m->n_live = m->n_routes = m->n_maps = m->held = 0;
    for (int i = 0; i < PM_ENGINE_PARAMS; i++)
        m->base[i] = m->cur[i] = 0.0f, m->is_live[i] = 0;
    m->smooth_k = fm_onepole((float)SYNTH_BLOCK / (PM_SMOOTH_S * sample_rate));
    m->vcfg.tuning = 0;
    m->vcfg.tuning_root = 0;
    m->vcfg.mpe = 0;
    m->vcfg.mpe_bend_range = 48.0f;
    m->vcfg.dt = (float)SYNTH_BLOCK / sample_rate;
    m->vcfg.beats_per_s = 2.0f;
    build_vcfg(m);
}

void partmod_engine(partmod_t *m, const engine_ops_t *ops)
{
    m->n_live = 0;
    m->held = 0;
    for (int i = 0; i < PM_ENGINE_PARAMS; i++) {
        m->base[i] = m->cur[i] = ops && i < ops->param_count ? param_to_norm(&ops->params[i], ops->params[i].def) : 0.0f;
        m->is_live[i] = 0;
    }
    /* a route's destination is an index into the previous engine's parameters: it means something else (or
     * nothing) in this one, so the routes lose their destination (sources and ranges stay); one on the master or
     * an effect (a global id) is the same whatever the engine, and stays */
    for (int r = 0; r < PM_ROUTES; r++)
        if ((int)m->p[PM_ROUTE(r, PM_R_DST)] - 1 < SYNTH_PARAM_GLOBAL)
            m->p[PM_ROUTE(r, PM_R_DST)] = 0.0f;
    for (int k = 0; k < PM_MAPS; k++) /* the same for the macro targets */
        if ((int)m->p[PM_MAP(k, PM_M_DST)] - 1 < SYNTH_PARAM_GLOBAL)
            m->p[PM_MAP(k, PM_M_DST)] = 0.0f;
    count_routes(m);
    count_maps(m);
}

void partmod_set(partmod_t *m, int index, float norm)
{
    if (index < 0 || index >= PM_COUNT)
        return;
    m->p[index] = param_from_norm(&partmod_params[index], norm);
    if (index >= PM_MSEG(0, 0) && index < PM_ROUTE(0, 0))
        m->shape_dirty = 1;
    else if (index >= PM_ROUTE_TO(0) && index < PM_VROUTE_TO(0))
        count_routes(m);
    else if (index >= PM_MAP(0, 0) && index < PM_MACRO_CC(0))
        count_maps(m);
    else if (index >= PM_VBASE)
        m->vcfg_dirty = 1;
    else if (index >= PM_ROUTE(0, 0))
        count_routes(m);
}

static int make_live(partmod_t *m, int id)
{
    if (m->is_live[id])
        return 1;
    if (m->n_live >= PM_LIVE_MAX)
        return 0;
    m->live[m->n_live++] = (int16_t)id;
    m->is_live[id] = 1;
    return 1;
}

int partmod_base(partmod_t *m, const engine_ops_t *ops, int id, float norm, int sounding)
{
    if (!ops || id < 0 || id >= PM_ENGINE_PARAMS || id >= ops->param_count)
        return 0;
    m->base[id] = norm;
    if (m->is_live[id])
        return 1; /* already gliding or modulated: the block applies the new target */
    if (sounding && ops->params[id].realtime && make_live(m, id))
        return 1;
    m->cur[id] = norm; /* switches, or nothing sounding: at once */
    return 0;
}

void partmod_note_on(partmod_t *m, int note, float velocity)
{
    m->src[PM_SRC_VELOCITY] = velocity;
    m->src[PM_SRC_NOTE] = ((float)note - 60.0f) * (1.0f / 60.0f);
    m->src[PM_SRC_RANDOM] = dsp_rand_bipolar(&m->rng);
    if (m->held++ == 0) { /* first note on a silent part (legato: later notes do not retrigger) */
        if (m->shape_dirty)
            build_shapes(m);
        for (int k = 0; k < PM_MSEGS; k++)
            mseg_gate(&m->mseg[k], &m->shape[k], 1);
        for (int k = 0; k < PM_LFOS; k++)
            if ((int)m->p[PM_LFO(k, PM_LFO_RETRIG)])
                m->lfo_phase[k] = 0.0f;
    }
}

void partmod_note_off(partmod_t *m)
{
    if (m->held > 0 && --m->held == 0)
        for (int k = 0; k < PM_MSEGS; k++)
            mseg_gate(&m->mseg[k], &m->shape[k], 0);
}

void partmod_all_notes_off(partmod_t *m)
{
    if (m->held > 0) {
        m->held = 1;
        partmod_note_off(m);
    }
}

/* a route's move from base: where its range puts the destination for the source now (0..1), minus base, times its
 * via (one route alone: exactly its range) */
static inline float route_move(const partmod_t *m, int s, int via, float from, float to, float base)
{
    const float x = m->src[s], u = pm_src_bipolar(s) ? 0.5f + 0.5f * x : x;
    return (from - base + (to - from) * u) * (via > 0 && via < PM_SRC_COUNT ? m->src[via] : 1.0f);
}

/* a macro as the targets and routes see it: its value, plus its walk (nothing while wander is 0) */
static inline float macro_value(const partmod_t *m, int k)
{
    return m->wd[k] == 0.0f ? m->p[PM_MACRO(k)] : dsp_clampf(m->p[PM_MACRO(k)] + m->wd[k], 0.0f, 1.0f);
}

/* Wander: each walk goes from one random point to the next along a smooth step, at a rate a little apart from the
 * others' (no common period); it adds to its macro in proportion to `wander`. */
static void wander_step(partmod_t *m, float dt_s)
{
    const float wamt = m->p[PM_WANDER] * PM_WANDER_REACH, wrate = m->p[PM_WANDER_RATE] * dt_s;
    for (int k = 0; k < PM_MACROS; k++) {
        m->wd_ph[k] += wrate * (1.0f + 0.137f * (float)k);
        if (m->wd_ph[k] >= 1.0f) {
            m->wd_ph[k] -= 1.0f;
            m->wd_from[k] = m->wd_to[k];
            m->wd_to[k] = dsp_rand_bipolar(&m->wd_rng);
        }
        const float x = dsp_clampf(m->wd_ph[k], 0.0f, 1.0f), sm = x * x * (3.0f - 2.0f * x);
        const float w = m->wd_from[k] + (m->wd_to[k] - m->wd_from[k]) * sm;
        m->wd[k] = wamt * w;
        if (k == 0)
            m->src[PM_SRC_WANDER] = w;
    }
}

/* Slip: at rest (0) for a pause drawn around the mean, then, if chance allows, one movement: out to a drawn depth
 * over the first half of its time along its curve, and back the same way over the second. Pause and time are read
 * as it goes, so a knob turned shortens or lengthens the one under way. */
static void slip_step(partmod_t *m, float dt_s)
{
    const float *q = &m->p[PM_SLIP(0)];
    float v = 0.0f;
    if (m->sl_t < 0.0f) {
        m->sl_ph -= dt_s / q[PM_SL_PAUSE];
        if (m->sl_ph <= 0.0f) {
            const float vary = q[PM_SL_VARY];
            const int dir = (int)q[PM_SL_DIR], curve = (int)q[PM_SL_CURVE];
            const float len = 1.0f + vary * dsp_rand_bipolar(&m->sl_rng); /* every movement draws the same four */
            const float depth = 1.0f - vary * dsp_rand_unipolar(&m->sl_rng);
            const uint32_t coin = dsp_rand_u32(&m->sl_rng);
            const float luck = dsp_rand_unipolar(&m->sl_rng);
            m->sl_ph = len < 0.05f ? 0.05f : len;
            if (luck < q[PM_SL_CHANCE]) {
                m->sl_t = 0.0f;
                m->sl_amp = dir == PM_SLIP_UP ? depth : dir == PM_SLIP_DOWN ? -depth : (coin & 1u) ? depth : -depth;
                m->sl_curve = curve == PM_SLIP_RANDOM ? (int)((coin >> 8) % 3u) : curve;
            }
        }
    }
    if (m->sl_t >= 0.0f) {
        m->sl_t += dt_s / q[PM_SL_TIME];
        if (m->sl_t >= 1.0f)
            m->sl_t = -1.0f;
        else {
            const float x = m->sl_t < 0.5f ? 2.0f * m->sl_t : 2.0f - 2.0f * m->sl_t, y = 1.0f - x;
            v = m->sl_amp * (m->sl_curve == PM_SLIP_EXP ? x * x * x : m->sl_curve == PM_SLIP_LOG ? 1.0f - y * y * y : x);
        }
    }
    m->src[PM_SRC_SLIP] = v;
}

/* The block's value of every source: the macros, the LFOs, the MSEGs and the step sequencers (on the tempo grid: the
 * step the beat is in, gliding into the next over its last part). */
static void sources_step(partmod_t *m, const tempo_t *t, float dt_s)
{
    for (int k = 0; k < PM_MACROS; k++)
        m->src[PM_SRC_MACRO1 + k] = macro_value(m, k);
    for (int k = 0; k < PM_LFOS; k++) {
        const int div = (int)m->p[PM_LFO(k, PM_LFO_SYNC)];
        const float prev = m->lfo_phase[k];
        if (div > 0)
            m->lfo_phase[k] = fm_frac(t->beat / tempo_div_beats[div]);
        else
            m->lfo_phase[k] = fm_frac(m->lfo_phase[k] + m->p[PM_LFO(k, PM_LFO_RATE)] * dt_s);
        if (m->lfo_phase[k] < prev) /* new cycle */
            m->lfo_sh[k] = dsp_rand_bipolar(&m->rng);
        const int wave = (int)m->p[PM_LFO(k, PM_LFO_WAVE)];
        m->src[PM_SRC_LFO1 + k] = voicemod_lfo_shape(wave, m->lfo_phase[k], m->lfo_sh[k], &m->p[PM_FOURIER(k, 0, 0)],
                                                     m->wiener[k]);
    }
    const float dt_beats = t->bpm * (1.0f / 60.0f) * dt_s;
    for (int k = 0; k < PM_MSEGS; k++) {
        const int sync = (int)m->p[PM_MSEG(k, PM_MSEG_SYNC)];
        if ((int)m->p[PM_MSEG_LOCK(k)]) { /* on the grid: the whole shape, one cycle per its length */
            if (m->shape_dirty)
                build_shapes(m);
            const float len = mseg_length(&m->shape[k]), x = sync ? (float)t->beat : (float)t->beat * 60.0f / t->bpm;
            m->src[PM_SRC_MSEG1 + k] = mseg_at(&m->shape[k], fm_frac(x / len) * len);
        } else
            m->src[PM_SRC_MSEG1 + k] = mseg_advance(&m->mseg[k], &m->shape[k], sync ? dt_beats : dt_s);
    }
    for (int k = 0; k < PM_SEQS; k++) {
        const float *q = &m->p[PM_SEQ(k, 0)];
        const int steps = dsp_clampi((int)q[PM_SQ_STEPS], 1, PM_SEQ_STEPS);
        const float pos = t->beat / tempo_div_beats[dsp_clampi((int)q[PM_SQ_SYNC], 1, TEMPO_DIV_COUNT - 1)];
        const int whole = (int)pos, i = whole % steps;
        const float x = pos - (float)whole, g = q[PM_SQ_GLIDE];
        float v = q[PM_SQ_VALUE + i];
        if (g > 0.0f && x > 1.0f - g)
            v += (q[PM_SQ_VALUE + (i + 1) % steps] - v) * (x - (1.0f - g)) / g;
        m->src[PM_SRC_SEQ1 + k] = v;
    }
}

/* The engine's parameters follow: the macro targets and the routes gathered per destination, then every live
 * parameter glides to its base value plus its modulation. */
static void apply(partmod_t *m, const engine_ops_t *ops, void *eng)
{
    /* macro targets, gathered per destination: the first one's `from`, plus each one's travel x its macro */
    float mval[PM_MAPS];
    int mdst[PM_MAPS], nm = 0;
    for (int k = 0; m->n_maps && k < PM_MAPS; k++) {
        const int mac = (int)m->p[PM_MAP(k, PM_M_MACRO)], d = (int)m->p[PM_MAP(k, PM_M_DST)] - 1;
        if (mac <= 0 || mac > PM_MACROS || d < 0 || d >= ops->param_count || !ops->params[d].realtime)
            continue;
        const float from = m->p[PM_MAP(k, PM_M_FROM)], to = m->p[PM_MAP(k, PM_M_TO)];
        int j = 0;
        while (j < nm && mdst[j] != d)
            j++;
        if (j == nm) {
            if (!make_live(m, d))
                continue;
            mdst[nm] = d, mval[nm++] = from;
        }
        mval[j] += (to - from) * macro_value(m, mac - 1);
    }

    /* route departures from base, gathered per destination (destinations join the live list) */
    float off[PM_ROUTES];
    int dst[PM_ROUTES], nd = 0;
    for (int r = 0; r < PM_ROUTES; r++) {
        const int s = (int)m->p[PM_ROUTE(r, PM_R_SRC)], d = (int)m->p[PM_ROUTE(r, PM_R_DST)] - 1;
        const int via = (int)m->p[PM_ROUTE(r, PM_R_VIA)];
        const float from = m->p[PM_ROUTE(r, PM_R_FROM)], to = m->p[PM_ROUTE_TO(r)];
        if (s <= 0 || s >= PM_SRC_COUNT || d < 0 || d >= ops->param_count || from == to || !ops->params[d].realtime)
            continue;
        const float v = route_move(m, s, via, from, to, m->base[d]);
        int j = 0;
        while (j < nd && dst[j] != d)
            j++;
        if (j == nd) {
            if (!make_live(m, d))
                continue;
            dst[nd] = d, off[nd++] = 0.0f;
        }
        off[j] += v;
    }
    /* every live parameter glides to base + its modulation; settled, unmodulated ones leave the list */
    for (int a = 0; a < m->n_live;) {
        const int id = m->live[a];
        float target = m->base[id];
        int routed = 0;
        for (int j = 0; j < nm; j++)
            if (mdst[j] == id) /* a macro target replaces the base value */
                target = dsp_clampf(mval[j], 0.0f, 1.0f), routed = 1;
        for (int j = 0; j < nd; j++)
            if (dst[j] == id)
                target = dsp_clampf(target + off[j], 0.0f, 1.0f), routed = 1;
        float c = m->cur[id] + (target - m->cur[id]) * m->smooth_k;
        if (dsp_absf(target - c) < 1e-5f)
            c = target;
        if (c != m->cur[id]) {
            m->cur[id] = c;
            ops->set_param(eng, id, c);
        }
        if (!routed && c == target) {
            m->is_live[id] = 0;
            m->live[a] = m->live[--m->n_live];
            continue;
        }
        a++;
    }
}

void partmod_block(partmod_t *m, const tempo_t *t, int n, const engine_ops_t *ops, void *eng)
{
    if (m->shape_dirty)
        build_shapes(m);
    if (m->vcfg_dirty)
        build_vcfg(m);
    const float dt_s = (float)n / m->sr;
    m->vcfg.dt = dt_s;
    m->vcfg.beats_per_s = t->bpm * (1.0f / 60.0f);
    wander_step(m, dt_s);
    slip_step(m, dt_s);
    sources_step(m, t, dt_s);
    if (!ops || (m->n_routes == 0 && m->n_live == 0 && m->n_maps == 0))
        return; /* nothing moving: the engine is untouched */

    apply(m, ops, eng);
}

int partmod_macro_cc(const partmod_t *m, int cc)
{
    for (int k = 0; cc > 0 && k < PM_MACROS; k++)
        if ((int)m->p[PM_MACRO_CC(k)] == cc)
            return k;
    return -1;
}

void partmod_global_targets(const partmod_t *m, const float *base, float *val, uint8_t *set, float *off,
                            uint8_t *routed)
{
    for (int k = 0; m->n_maps && k < PM_MAPS; k++) {
        const int mac = (int)m->p[PM_MAP(k, PM_M_MACRO)], id = (int)m->p[PM_MAP(k, PM_M_DST)] - 1;
        if (mac <= 0 || mac > PM_MACROS || !pm_global_target(id))
            continue;
        const int g = id - SYNTH_PARAM_GLOBAL;
        const float from = m->p[PM_MAP(k, PM_M_FROM)], to = m->p[PM_MAP(k, PM_M_TO)];
        if (!set[g])
            val[g] = from, set[g] = 1;
        val[g] += (to - from) * macro_value(m, mac - 1);
    }
    for (int r = 0; m->n_routes && r < PM_ROUTES; r++) {
        const int src = (int)m->p[PM_ROUTE(r, PM_R_SRC)], id = (int)m->p[PM_ROUTE(r, PM_R_DST)] - 1;
        const int via = (int)m->p[PM_ROUTE(r, PM_R_VIA)];
        const float from = m->p[PM_ROUTE(r, PM_R_FROM)], to = m->p[PM_ROUTE_TO(r)];
        if (src <= 0 || src >= PM_SRC_COUNT || from == to || !pm_global_target(id))
            continue;
        const int g = id - SYNTH_PARAM_GLOBAL;
        off[g] += route_move(m, src, via, from, to, base[g]);
        routed[g] = 1;
    }
}
