/* oasynth.h — the engine behind one small C interface, for hosts written in another language (the oasynth Python
 * package calls it through ctypes): an instance with its mixer, tracks that take a patch (JSON text), settings by
 * name in physical units, notes, and the render. One track is one part of the synth and one strip of its mixer.
 * Host side: it allocates, and reads patches and kits like the other tools (host/patch.h, host/kitfile.h). */
#ifndef OASYNTH_H
#define OASYNTH_H

#if defined(_WIN32)
#define OA_API __declspec(dllexport)
#else
#define OA_API __attribute__((visibility("default")))
#endif

typedef struct oa oa_t;

enum { OA_TRACK = 0, OA_BUS, OA_MASTER }; /* what a setting is on (oa_set) */

/* Version of this interface: the package checks it against the library it loads. */
OA_API int oa_abi(void);
/* Tracks and buses an instance has. */
OA_API int oa_tracks(void);
OA_API int oa_buses(void);
/* The effects of a rack as JSON text: [{"id": "comp", "prefix": "comp_", "enable": "comp_mix", "on": 1}, ...], in
 * their usual order; "prefix" may hold several, separated by a space. */
OA_API const char *oa_effects(void);
/* A directory where the kits named by patches are looked for (NAME.oidk, or a directory of WAV files). */
OA_API void oa_kit_dir(const char *dir);

/* A new instance at this sample rate, every track off; NULL if out of memory. */
OA_API oa_t *oa_new(float sample_rate);
OA_API void oa_free(oa_t *o);
/* The message of the last call that returned -1, and the warnings gathered since they were last read (clamped
 * values, settings left out): reading them empties them. */
OA_API const char *oa_error(const oa_t *o);
OA_API const char *oa_warnings(oa_t *o);

/* Gives a track its instrument from a patch (JSON text, docs/patch_format.md): the engine, its settings, the
 * modulation and the macros on the part; the patch's effects on the track's strip; its master level added to the
 * track's level; its kit by name. Returns 0, or -1 (oa_error). */
OA_API int oa_track_patch(oa_t *o, int track, const char *patch_json);
/* Name of macro k (0..7) of the track's patch, "" if it has none. */
OA_API const char *oa_track_macro(const oa_t *o, int track, int k);
/* MIDI note of a name for this track: a note ("C2", "F#3"), or one of its engine's named notes ("kick"); -1 if
 * unknown. */
OA_API int oa_note(const oa_t *o, int track, const char *name);

/* Sets a parameter by name ("cutoff") or role ("filter.cutoff"), its value as text: a number in the parameter's
 * units or one of its labels. On a track (OA_TRACK, index 0..): its engine's, part's and modulation's parameters,
 * its strip's effects and the mixer's (mix_out, mix_key, mix_send1..). On a bus (OA_BUS): its effects, mix_level,
 * mix_mute, mix_key. On the master (OA_MASTER, index ignored): the synth's effects, master, tempo, tuning. Returns
 * 0, or -1 (oa_error); a value out of range is clamped (oa_warnings). */
OA_API int oa_set(oa_t *o, int scope, int index, const char *name, const char *value);

/* A MIDI message for a track (status: 0x90 note on, 0x80 note off, 0xB0 control change, 0xE0 pitch bend; the
 * channel is the track's), `offset` samples into the next oa_render. */
OA_API void oa_midi(oa_t *o, int track, int status, int data1, int data2, int offset);
/* Renders n frames into L and R. */
OA_API void oa_render(oa_t *o, float *L, float *R, int n);

/* Every setting of a track (its instrument off, its part, modulation, strip effects and mixer settings), of a bus
 * (its effects and mixer settings) or of the master (its level and effects; not the tempo or the tuning) back to its
 * default, as in a new instance: a track then takes a new patch as if it were the first. Returns 0, or -1. */
OA_API int oa_reset(oa_t *o, int scope, int index);
/* Live playing (on = 1): when many settings, or a kit, need a block rendered to go in, that block is kept and
 * served by the next oa_render instead of being dropped, so the sound never skips; off (the default), it is
 * dropped, as while setting up before playing. */
OA_API void oa_live(oa_t *o, int on);
/* Frames rendered ahead in live playing and not yet served: the instance's time runs that far ahead of the frames
 * served (a note sent now starts that much later than its offset says). */
OA_API int oa_ahead(const oa_t *o);

#endif /* OASYNTH_H */
