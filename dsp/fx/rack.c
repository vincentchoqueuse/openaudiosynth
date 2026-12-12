/* rack.c — the effect rack (see rack.h): descriptors, the order of the places, and the seven effects as stages run
 * in that order. The delay leaves its echoes pending: the reverb right after it takes them into its send (the
 * echoes are reverberated too), anything else has them added first (flush). Mix levels are smoothed at control
 * rate and ramped per sample. */
#include "rack.h"
#include "../core/fastmath.h"
#include "../mod/tempo.h"

#define SHIMMER_K 5.0f /* gain of the shimmer's return at amount 1, times (1 - decay) */
#define IDLE_AFTER_S 20.0f /* keep computing a muted effect this long so its tail empties */

static const char *const chorus_labels[] = {"off", "I", "II", "I+II", "ensemble", NULL};

static const char *const phaser_stage_labels[] = {"2", "4", "6", "8", "10", "12", NULL};
/* the effects of the rack, by the id of their stage (synth_fx_stages) */
static const char *const rack_labels[] = {"phaser", "flanger", "chorus", "delay", "reverb", "tape", "gain", "drive",
                                          "outfilter", "crush", "limiter", "eq", "autopan", "width", "rotary", "comp", "duck", "none", NULL};
static const char *const drive_labels[] = {"soft", "tube", "hard", "fold", NULL};
static const char *const shimmer_labels[] = {"octave_up", "fifth_up", "twelfth_up", "octave_down", NULL};
static const float shimmer_semitones[4] = {12.0f, 7.0f, 19.0f, -12.0f};
/* a place's default names the effect of its number; the places 9 .. 16 name none (so the output filter and the
 * crush stay in front, the equalizer and the limiter at the end) */
#define SLOT(K, N) PARAM((K) < 6 ? RACK_P_SLOT_1 + (K) : (K) == 6 ? RACK_P_SLOT_7 : (K) == 7 ? RACK_P_SLOT_8 : (K) < 12 ? RACK_P_SLOT_9 + (K) - 8 : (K) < 15 ? RACK_P_SLOT_13 + (K) - 12 : (K) == 15 ? RACK_P_SLOT_16 : RACK_P_SLOT_17, "fx_slot" #N, "fx.rack.slot" #N, 0.0f, (float)RACK_UNITS, (K) < 8 ? (float)(K) : (float)RACK_UNITS, PARAM_INT, "", 0, \
                           rack_labels, "the effect at this place of the rack (the signal goes through the places in order); an effect named twice keeps its first place, one not named goes just before the effect that usually follows it")

static const char *const reverb_type_labels[] = {"plate", "room", "hall", "spring", "concert", NULL};
static const char *const pan_shape_labels[] = {"sine", "triangle", NULL};
static const char *const rotary_speed_labels[] = {"stop", "slow", "fast", NULL};
static const char *const comp_detector_labels[] = {"peak", "rms", NULL};
const param_desc_t rack_params[RACK_P_COUNT] = {
    PARAM(RACK_P_CHORUS_MODE, "chorus_mode", "fx.chorus.mode", 0.0f, 4.0f, 0.0f, PARAM_INT, "", 0, chorus_labels,
          "chorus: I = slow and deep, II = faster, I+II = both, ensemble = 3-phase string-machine shimmer"),
    PARAM(RACK_P_CHORUS_MIX, "chorus_mix", "fx.chorus.mix", 0.0f, 1.0f, 0.5f, PARAM_LIN, "", 1, NULL,
          "chorus wet amount added to the dry sound (width, analog lushness)"),
    PARAM(RACK_P_DELAY_MIX, "delay_mix", "fx.delay.mix", 0.0f, 1.0f, 0.0f, PARAM_LIN, "", 1, NULL,
          "tape echo level (0 = off): 0.2-0.4 ambient, more for dub"),
    PARAM(RACK_P_DELAY_TIME, "delay_time", "fx.delay.time", 0.02f, 2.0f, 0.375f, PARAM_EXP, "s", 1, NULL,
          "echo time; changing it bends the repeats like a tape machine. Tempo: 60/bpm x beats"),
    PARAM(RACK_P_DELAY_RATIO, "delay_ratio", "fx.delay.stereo_ratio", 0.25f, 2.0f, 1.0f, PARAM_LIN, "", 0, NULL,
          "right echo time = left x ratio (1.5 = dotted feel, 0.75 ...); ignored in ping-pong"),
    PARAM(RACK_P_DELAY_FEEDBACK, "delay_feedback", "fx.delay.feedback", 0.0f, 0.98f, 0.4f, PARAM_LIN, "", 1, NULL,
          "amount of repeats: 0.3 few, 0.6 long trail, 0.9+ near self-oscillation"),
    PARAM(RACK_P_DELAY_TONE, "delay_tone", "fx.delay.tone", 300.0f, 16000.0f, 3500.0f, PARAM_EXP, "Hz", 1, NULL,
          "low-pass inside the loop: each repeat gets darker (tape); 2-4 kHz = warm, 10k+ = digital"),
    PARAM(RACK_P_DELAY_DRIVE, "delay_drive", "fx.delay.drive", 0.0f, 1.0f, 0.2f, PARAM_LIN, "", 1, NULL,
          "tape saturation inside the loop: repeats get grainier and compressed"),
    PARAM(RACK_P_DELAY_WOW, "delay_wow", "fx.delay.wow", 0.0f, 1.0f, 0.25f, PARAM_LIN, "", 1, NULL,
          "tape wow and flutter: pitch wobble of the repeats (0.2 subtle, 0.6+ seasick)"),
    PARAM(RACK_P_DELAY_PINGPONG, "delay_pingpong", "fx.delay.pingpong", 0.0f, 1.0f, 0.0f, PARAM_INT, "", 0, param_onoff_labels,
          "repeats alternate left / right"),
    PARAM(RACK_P_REVERB_MIX, "reverb_mix", "fx.reverb.mix", 0.0f, 1.0f, 0.0f, PARAM_LIN, "", 1, NULL,
          "plate reverb level (0 = off): 0.2 room-ish, 0.5 ambient, 0.8+ washed out"),
    PARAM(RACK_P_REVERB_DECAY, "reverb_decay", "fx.reverb.decay", 0.0f, 0.99f, 0.85f, PARAM_LIN, "", 1, NULL,
          "tail length: 0.5 ~1.8 s, 0.85 ~5 s, 0.93 ~10 s, 0.97+ endless"),
    PARAM(RACK_P_REVERB_DAMPING, "reverb_damping", "fx.reverb.damping", 500.0f, 16000.0f, 4500.0f, PARAM_EXP, "Hz", 1, NULL,
          "high-frequency loss in the tail: lower = darker, softer"),
    PARAM(RACK_P_REVERB_PREDELAY, "reverb_predelay", "fx.reverb.predelay", 0.0f, 0.25f, 0.03f, PARAM_LIN, "s", 0, NULL,
          "gap before the reverb: keeps the dry sound clear"),
    PARAM(RACK_P_REVERB_FREEZE, "reverb_freeze", "fx.reverb.freeze", 0.0f, 1.0f, 0.0f, PARAM_INT, "", 1, param_onoff_labels,
          "freeze: the current tail holds forever and new sound stays dry on top (CC 69)"),
    PARAM(RACK_P_PHASER_MIX, "phaser_mix", "fx.phaser.mix", 0.0f, 1.0f, 0.0f, PARAM_LIN, "", 1, NULL,
          "phaser amount: 0 = off, 1 = half dry, half phased (the deepest notches)"),
    PARAM(RACK_P_PHASER_RATE, "phaser_rate", "fx.phaser.rate", 0.02f, 10.0f, 0.3f, PARAM_EXP, "Hz", 1, NULL,
          "speed of the sweep: 0.05-0.5 Hz = slow swirl, several Hz = a vibrato-like warble"),
    PARAM(RACK_P_PHASER_CENTER, "phaser_center", "fx.phaser.center", 100.0f, 5000.0f, 800.0f, PARAM_EXP, "Hz", 1, NULL,
          "middle of the sweep: low = throaty, high = airy"),
    PARAM(RACK_P_PHASER_DEPTH, "phaser_depth", "fx.phaser.depth", 0.0f, 1.0f, 0.6f, PARAM_LIN, "", 1, NULL,
          "width of the sweep, up to 4 octaves (2 each side of the centre)"),
    PARAM(RACK_P_PHASER_FEEDBACK, "phaser_feedback", "fx.phaser.feedback", -0.9f, 0.9f, 0.5f, PARAM_LIN, "", 1, NULL,
          "resonance of the notches: 0 = gentle, high = a sharp, singing sweep; negative = the peaks move between the notches"),
    PARAM(RACK_P_PHASER_STAGES, "phaser_stages", "fx.phaser.stages", 0.0f, 5.0f, 1.0f, PARAM_INT, "", 0, phaser_stage_labels,
          "all-pass stages: 4 = the classic small phaser (2 notches), more = more notches, a denser swirl"),
    PARAM(RACK_P_FLANGER_MIX, "flanger_mix", "fx.flanger.mix", 0.0f, 1.0f, 0.0f, PARAM_LIN, "", 1, NULL,
          "flanger amount: 0 = off, 1 = half dry, half delayed (the deepest notches, the jet)"),
    PARAM(RACK_P_FLANGER_RATE, "flanger_rate", "fx.flanger.rate", 0.02f, 10.0f, 0.15f, PARAM_EXP, "Hz", 1, NULL,
          "speed of the sweep: 0.05-0.3 Hz = the slow jet, faster = a wobble"),
    PARAM(RACK_P_FLANGER_DELAY, "flanger_delay", "fx.flanger.delay", 0.5f, 10.0f, 4.0f, PARAM_EXP, "ms", 1, NULL,
          "the longest delay of the sweep: short = high, metallic notches, long = lower, towards a chorus"),
    PARAM(RACK_P_FLANGER_DEPTH, "flanger_depth", "fx.flanger.depth", 0.0f, 1.0f, 0.8f, PARAM_LIN, "", 1, NULL,
          "how far the sweep goes, down to a twentieth of the delay"),
    PARAM(RACK_P_FLANGER_FEEDBACK, "flanger_feedback", "fx.flanger.feedback", -0.9f, 0.9f, 0.6f, PARAM_LIN, "", 1, NULL,
          "resonance: high = metallic, ringing; negative = hollow (the resonances at the odd multiples of half the delay's frequency)"),
    SLOT(0, 1), SLOT(1, 2), SLOT(2, 3), SLOT(3, 4), SLOT(4, 5), SLOT(5, 6),
    PARAM(RACK_P_TAPE, "tape", "fx.tape.mode", 0.0f, 1.0f, 0.0f, PARAM_INT, "", 1, param_onoff_labels,
          "a worn tape machine on the whole signal: pitch that wanders, soft saturation, dull highs, hiss"),
    PARAM(RACK_P_TAPE_WOW, "tape_wow", "fx.tape.wow", 0.0f, 1.0f, 0.3f, PARAM_LIN, "", 1, NULL,
          "wow: slow pitch wander of everything, never twice the same (0.2 alive, 0.5 worn cassette, 0.8 and more a tape that detunes, 1 = about 2 %)"),
    PARAM(RACK_P_TAPE_FLUTTER, "tape_flutter", "fx.tape.flutter", 0.0f, 1.0f, 0.2f, PARAM_LIN, "", 1, NULL,
          "flutter: fast pitch tremble (about 7 Hz), the grain of a cheap transport"),
    PARAM(RACK_P_TAPE_DRIVE, "tape_drive", "fx.tape.drive", 0.0f, 1.0f, 0.3f, PARAM_LIN, "", 1, NULL,
          "level onto the tape: 0 clean, 0.3 rounded peaks and glue, 0.7 and more compressed and gritty (level kept)"),
    PARAM(RACK_P_TAPE_HISS, "tape_hiss", "fx.tape.hiss", 0.0f, 1.0f, 0.15f, PARAM_LIN, "", 1, NULL,
          "tape hiss under the sound (0 = none; it stays after the notes, like a real machine left running)"),
    PARAM(RACK_P_TAPE_TONE, "tape_tone", "fx.tape.tone", 1000.0f, 18000.0f, 9000.0f, PARAM_EXP, "Hz", 1, NULL,
          "loss of highs: 12 kHz and more a good machine, 6-9 kHz a cassette, 2-4 kHz a tape left in the sun"),
    PARAM(RACK_P_REVERB_SHIMMER, "reverb_shimmer", "fx.reverb.shimmer", 0.0f, 1.0f, 0.0f, PARAM_LIN, "", 1, NULL,
          "shimmer: the tail comes back into the reverb transposed, so it climbs and glows (0.3 a halo, 0.6 an organ of light, 1 = it keeps rising); needs a long decay"),
    PARAM(RACK_P_REVERB_SHIMMER_PITCH, "reverb_shimmer_pitch", "fx.reverb.shimmer_pitch", 0.0f, 3.0f, 0.0f, PARAM_INT, "", 0, shimmer_labels,
          "interval of the shimmer: an octave up (the classic), a fifth up (stacks into chords), a twelfth up, or an octave down (the tail sinks)"),
    SLOT(6, 7),
    PARAM(RACK_P_GAIN, "gain_level", "fx.gain.level", -24.0f, 24.0f, 0.0f, PARAM_LIN, "dB", 1, NULL,
          "a plain gain at its place of the rack: louder or softer into what follows (a reverb, the tape's saturation), or after it"),
    PARAM(RACK_P_REVERB_TYPE, "reverb_type", "fx.reverb.type", 0.0f, (float)(REVERB_TYPES - 1), 0.0f, PARAM_INT, "", 0,
          reverb_type_labels,
          "the kind of space: plate (dense and bright, the studio classic), room (small, early reflections, close), "
          "hall (large, slow to build, wide), spring (the guitar amp's tank: metallic, it drips), concert (a real "
          "concert hall heard from the stalls: its reflections from its walls, a tail longer in the bass than in "
          "the treble; set the predelay near 0, the hall has its own)"),
    PARAM(RACK_P_REVERB_SIZE, "reverb_size", "fx.reverb.size", 0.0f, 1.0f, 0.5f, PARAM_LIN, "", 0, NULL,
          "size of the space around its type's own (0.5): half as big at 0, twice at 1; moving it slides the echoes"),
    PARAM(RACK_P_REVERB_LOWCUT, "reverb_lowcut", "fx.reverb.lowcut", 20.0f, 1000.0f, 20.0f, PARAM_EXP, "Hz", 1, NULL,
          "low cut before the reverb: 20 Hz = off; 150-300 Hz keeps a bass or a kick out of the tail (less mud)"),
    PARAM(RACK_P_REVERB_WIDTH, "reverb_width", "fx.reverb.width", 0.0f, 1.0f, 1.0f, PARAM_LIN, "", 1, NULL,
          "stereo width of the tail: 1 its own, 0 mono (centred, behind the sound)"),
    PARAM(RACK_P_TAPE_MIX, "tape_mix", "fx.tape.mix", 0.0f, 1.0f, 1.0f, PARAM_LIN, "", 1, NULL,
          "dry / wet of the tape: 1 all through the machine, lower blends the clean signal back in"),
    SLOT(7, 8),
    PARAM(RACK_P_DRIVE_MODE, "drive_mode", "fx.drive.mode", 0.0f, 3.0f, 0.0f, PARAM_INT, "", 0, drive_labels,
          "the distortion's shape: soft (tanh: warm, round), tube (asymmetric: even harmonics, a valve's), hard (clipped: "
          "flat tops, brighter, buzzier), fold (wavefolder: folds back as it gets louder, metallic, growls when moved)"),
    PARAM(RACK_P_DRIVE_AMOUNT, "drive_amount", "fx.drive.amount", 0.0f, 36.0f, 12.0f, PARAM_LIN, "dB", 1, NULL,
          "gain into the shape, the level kept: 0-6 dB a touch of colour, 12-18 dB driven, 24 dB and more a fuzz"),
    PARAM(RACK_P_DRIVE_TONE, "drive_tone", "fx.drive.tone", 500.0f, 20000.0f, 8000.0f, PARAM_EXP, "Hz", 1, NULL,
          "low-pass after the shape: lower tames the fizz of the new harmonics (3-6 kHz an amp's speaker)"),
    PARAM(RACK_P_DRIVE_MIX, "drive_mix", "fx.drive.mix", 0.0f, 1.0f, 0.0f, PARAM_LIN, "", 1, NULL,
          "dry / wet of the distortion (0 = off): lower keeps the clean attack under the drive, a parallel distortion"),
    PARAM(RACK_P_TAPE_RATE, "tape_rate", "fx.tape.rate", 0.1f, 4.0f, 0.55f, PARAM_EXP, "Hz", 1, NULL,
          "speed of the wow: 0.2-0.6 Hz a cassette that breathes, 1-2 Hz a warped record, 3-4 Hz a seasick vibrato"),
    PARAM(RACK_P_TAPE_SAG, "tape_sag", "fx.tape.sag", 0.0f, 1.0f, 0.0f, PARAM_LIN, "", 1, NULL,
          "now and then the tape drags: the pitch dips and comes back (0 = never, 0.3 a sag every few seconds, 1 about one a second)"),
    SLOT(8, 9), SLOT(9, 10), SLOT(10, 11), SLOT(11, 12),
    PARAM(RACK_P_EQ, "eq", "fx.eq.mode", 0.0f, 1.0f, 0.0f, PARAM_INT, "", 1, param_onoff_labels,
          "a four-band equalizer on the whole signal: a low shelf, two bells, a high shelf (a band at 0 dB does nothing)"),
    PARAM(RACK_P_EQ_LOW_FREQ, "eq_low_freq", "fx.eq.low_freq", 20.0f, 1000.0f, 100.0f, PARAM_EXP, "Hz", 1, NULL,
          "corner of the low shelf: below it everything is raised or lowered (80-150 Hz the weight of a bass, a kick)"),
    PARAM(RACK_P_EQ_LOW_GAIN, "eq_low_gain", "fx.eq.low_gain", -18.0f, 18.0f, 0.0f, PARAM_LIN, "dB", 1, NULL,
          "the low shelf: + more body and weight, - less mud and boom"),
    PARAM(RACK_P_EQ_MID1_FREQ, "eq_mid1_freq", "fx.eq.mid1_freq", 30.0f, 16000.0f, 500.0f, PARAM_EXP, "Hz", 1, NULL,
          "centre of the first bell: 200-500 Hz warmth or boxiness, 800 Hz-1.5 kHz the nasal, honky part"),
    PARAM(RACK_P_EQ_MID1_GAIN, "eq_mid1_gain", "fx.eq.mid1_gain", -18.0f, 18.0f, 0.0f, PARAM_LIN, "dB", 1, NULL,
          "the first bell: + a peak at its centre, - a dip (cut what is too much rather than boost the rest)"),
    PARAM(RACK_P_EQ_MID1_Q, "eq_mid1_q", "fx.eq.mid1_q", 0.3f, 12.0f, 1.0f, PARAM_EXP, "", 1, NULL,
          "width of the first bell: 0.5 broad and musical, 1-2 a region, 6 and more a narrow notch or a whistle"),
    PARAM(RACK_P_EQ_MID2_FREQ, "eq_mid2_freq", "fx.eq.mid2_freq", 30.0f, 16000.0f, 2500.0f, PARAM_EXP, "Hz", 1, NULL,
          "centre of the second bell: 2-5 kHz presence and bite (and harshness), 6-9 kHz sibilance, the edge"),
    PARAM(RACK_P_EQ_MID2_GAIN, "eq_mid2_gain", "fx.eq.mid2_gain", -18.0f, 18.0f, 0.0f, PARAM_LIN, "dB", 1, NULL,
          "the second bell: + a peak at its centre, - a dip"),
    PARAM(RACK_P_EQ_MID2_Q, "eq_mid2_q", "fx.eq.mid2_q", 0.3f, 12.0f, 1.0f, PARAM_EXP, "", 1, NULL,
          "width of the second bell: 0.5 broad, 6 and more narrow"),
    PARAM(RACK_P_EQ_HIGH_FREQ, "eq_high_freq", "fx.eq.high_freq", 1000.0f, 20000.0f, 8000.0f, PARAM_EXP, "Hz", 1, NULL,
          "corner of the high shelf: above it everything is raised or lowered (8-12 kHz the air)"),
    PARAM(RACK_P_EQ_HIGH_GAIN, "eq_high_gain", "fx.eq.high_gain", -18.0f, 18.0f, 0.0f, PARAM_LIN, "dB", 1, NULL,
          "the high shelf: + air and sparkle, - darker, softer, further away"),
    PARAM(RACK_P_DRIVE_LEVEL, "drive_level", "fx.drive.level", -24.0f, 12.0f, 0.0f, PARAM_LIN, "dB", 1, NULL,
          "output level of the distortion, like a pedal's level knob: lower it when a high drive comes out too loud "
          "(it follows the mix: at mix 0 the signal is untouched)"),
    PARAM(RACK_P_AUTOPAN_DEPTH, "autopan_depth", "fx.autopan.depth", 0.0f, 1.0f, 0.0f, PARAM_LIN, "", 1, NULL,
          "how far the auto-pan moves the sound from the centre: 0 off, 0.3 a gentle sway, 1 from one side to the other"),
    PARAM(RACK_P_AUTOPAN_RATE, "autopan_rate", "fx.autopan.rate", 0.05f, 10.0f, 0.5f, PARAM_EXP, "Hz", 1, NULL,
          "speed of the auto-pan when free: 0.1-0.5 Hz a slow drift, 2-6 Hz a rotating speaker's tremble"),
    PARAM(RACK_P_AUTOPAN_SYNC, "autopan_sync", "fx.autopan.sync", 0.0f, (float)(TEMPO_DIV_COUNT - 1), 0.0f, PARAM_INT, "",
          0, tempo_div_labels, "off = its own rate, or one cycle per tempo division, locked to the beat"),
    PARAM(RACK_P_AUTOPAN_SHAPE, "autopan_shape", "fx.autopan.shape", 0.0f, 1.0f, 0.0f, PARAM_INT, "", 0, pan_shape_labels,
          "sine (smooth) or triangle (it travels at a constant speed and turns at the sides)"),
    PARAM(RACK_P_WIDTH, "stereo_width", "fx.width.amount", 0.0f, 2.0f, 1.0f, PARAM_LIN, "", 1, NULL,
          "stereo width (mid / side): 0 mono, 1 as it is, 2 twice as wide (what is only on one side, made more so)"),
    SLOT(12, 13), SLOT(13, 14), SLOT(14, 15),
    PARAM(RACK_P_ROTARY_MIX, "rotary_mix", "fx.rotary.mix", 0.0f, 1.0f, 0.0f, PARAM_LIN, "", 1, NULL,
          "how much of the sound goes through the rotary speaker cabinet: 0 off, 1 all of it (the cabinet sums to "
          "mono, its two microphones give the stereo back)"),
    PARAM(RACK_P_ROTARY_SPEED, "rotary_speed", "fx.rotary.speed", 0.0f, 2.0f, 1.0f, PARAM_INT, "", 1,
          rotary_speed_labels, "the rotors: stopped, slow (chorale, under 1 Hz) or fast (tremolo, about 6 Hz); "
          "switching makes them speed up or slow down with their inertia, the horn quicker than the drum"),
    PARAM(RACK_P_ROTARY_ACCEL, "rotary_accel", "fx.rotary.accel", 0.25f, 4.0f, 1.0f, PARAM_EXP, "", 1, NULL,
          "how quickly the rotors reach a new speed: 1 as a real cabinet (the horn in about a second, the drum in "
          "several), higher quicker, lower a slower, wider ramp"),
    PARAM(RACK_P_ROTARY_DRIVE, "rotary_drive", "fx.rotary.drive", 0.0f, 1.0f, 0.0f, PARAM_LIN, "", 1, NULL,
          "the cabinet's tube amplifier pushed harder: 0 clean, 0.3 a warm edge, 1 a growl"),
    PARAM(RACK_P_ROTARY_BALANCE, "rotary_balance", "fx.rotary.balance", -1.0f, 1.0f, 0.0f, PARAM_LIN, "", 1, NULL,
          "the drum (lows, below 800 Hz) against the horn (highs): -1 the drum only, 0 both, 1 the horn only"),
    PARAM(RACK_P_ROTARY_SPREAD, "rotary_spread", "fx.rotary.spread", 0.0f, 1.0f, 0.8f, PARAM_LIN, "", 1, NULL,
          "how far apart the two microphones are around the cabinet: 0 at one place (mono), 1 on opposite sides "
          "(the widest swirl)"),
    PARAM(RACK_P_ROTARY_SLOW, "rotary_slow", "fx.rotary.slow", 0.2f, 3.0f, 0.8f, PARAM_EXP, "Hz", 1, NULL,
          "how fast the horn turns at the slow speed (chorale): 0.8 Hz as the cabinet; the drum a little slower"),
    PARAM(RACK_P_ROTARY_FAST, "rotary_fast", "fx.rotary.fast", 2.0f, 10.0f, 6.7f, PARAM_EXP, "Hz", 1, NULL,
          "how fast the horn turns at the fast speed (tremolo): 6.7 Hz as the cabinet; the drum a little slower"),
    SLOT(15, 16),
    PARAM(RACK_P_COMP_MIX, "comp_mix", "fx.comp.mix", 0.0f, 1.0f, 0.0f, PARAM_LIN, "", 1, NULL,
          "how much of the sound is the compressed one: 0 off, 1 all of it, between the two parallel compression "
          "(the dry sound keeps its transients, the compressed one fills in under it)"),
    PARAM(RACK_P_COMP_THRESHOLD, "comp_threshold", "fx.comp.threshold", -60.0f, 0.0f, -18.0f, PARAM_LIN, "dB", 1, NULL,
          "the level (dBFS) above which the compressor turns the sound down: lower = more of the sound is held"),
    PARAM(RACK_P_COMP_RATIO, "comp_ratio", "fx.comp.ratio", 1.0f, 20.0f, 4.0f, PARAM_EXP, "", 1, NULL,
          "how firmly: above the threshold the level rises 1 dB for this many dB coming in (2 gentle glue, 4 firm, "
          "10 and more close to a limiter)"),
    PARAM(RACK_P_COMP_KNEE, "comp_knee", "fx.comp.knee", 0.0f, 24.0f, 6.0f, PARAM_LIN, "dB", 1, NULL,
          "how gradually the compression starts around the threshold: 0 at once (audible, punchy), 6-12 dB smooth"),
    PARAM(RACK_P_COMP_ATTACK, "comp_attack", "fx.comp.attack", 0.0001f, 0.3f, 0.010f, PARAM_EXP, "s", 1, NULL,
          "time to turn down when the sound gets louder: short (1 ms) catches the transients, 10-30 ms lets them "
          "through (punch)"),
    PARAM(RACK_P_COMP_RELEASE, "comp_release", "fx.comp.release", 0.01f, 2.0f, 0.15f, PARAM_EXP, "s", 1, NULL,
          "time to come back when the sound gets quieter: short = louder and denser but pumping, long = smooth"),
    PARAM(RACK_P_COMP_AUTO_RELEASE, "comp_auto_release", "fx.comp.auto_release", 0.0f, 1.0f, 1.0f, PARAM_INT, "", 0,
          param_onoff_labels, "two releases at once: a peak is let go at the release time, a dense passage is held "
          "ten times longer, so the mix does not breathe"),
    PARAM(RACK_P_COMP_MAKEUP, "comp_makeup", "fx.comp.makeup", -12.0f, 24.0f, 0.0f, PARAM_LIN, "dB", 1, NULL,
          "gain after the compression, to bring the level back"),
    PARAM(RACK_P_COMP_AUTO_MAKEUP, "comp_auto_makeup", "fx.comp.auto_makeup", 0.0f, 1.0f, 1.0f, PARAM_INT, "", 0,
          param_onoff_labels, "adds half of what the threshold and the ratio take off a full-scale sound, so that "
          "turning the compressor on keeps about the same loudness"),
    PARAM(RACK_P_COMP_DETECTOR, "comp_detector", "fx.comp.detector", 0.0f, 1.0f, 0.0f, PARAM_INT, "", 0,
          comp_detector_labels, "what is measured: the peaks (exact, firm) or the RMS over 10 ms (closer to the "
          "loudness, gentler)"),
    PARAM(RACK_P_COMP_SIDECHAIN, "comp_sidechain", "fx.comp.sidechain", 20.0f, 500.0f, 60.0f, PARAM_EXP, "Hz", 1, NULL,
          "the lows below this are not measured (they still play): higher = the kick and the bass pump the mix less"),
    SLOT(16, 17),
    PARAM(RACK_P_DUCK_DEPTH, "duck_depth", "fx.duck.depth", 0.0f, 48.0f, 0.0f, PARAM_LIN, "dB", 1, NULL,
          "how far the sound is turned down at each hit of the key (the kick): 0 off, 6-10 a gentle pump, 15-20 the "
          "progressive house bass, 30 and more a gate; the same curve whatever the levels, unlike a compressor"),
    PARAM(RACK_P_DUCK_ATTACK, "duck_attack", "fx.duck.attack", 0.0005f, 0.05f, 0.002f, PARAM_EXP, "s", 1, NULL,
          "how fast it goes down after the hit: 1-3 ms clean, 10 ms and more a softer dip"),
    PARAM(RACK_P_DUCK_HOLD, "duck_hold", "fx.duck.hold", 0.0f, 0.25f, 0.01f, PARAM_LIN, "s", 1, NULL,
          "how long it stays fully down before coming back (the kick's body: 10-40 ms)"),
    PARAM(RACK_P_DUCK_RELEASE, "duck_release", "fx.duck.release", 0.02f, 1.0f, 0.2f, PARAM_EXP, "s", 1, NULL,
          "how long it takes to come back up: about half a beat (230 ms at 128 bpm) for the classic pump"),
    PARAM(RACK_P_DUCK_CURVE, "duck_curve", "fx.duck.curve", -1.0f, 1.0f, 0.0f, PARAM_LIN, "", 1, NULL,
          "the shape of the way back: -1 up quickly then slowly (soft, natural), 0 straight in dB, 1 stays down "
          "then up late (the exaggerated, swelling pump)"),
    PARAM(RACK_P_DUCK_TRIGGER, "duck_trigger", "fx.duck.trigger", 0.0f, (float)TEMPO_DIV_COUNT - 1.0f, 0.0f, PARAM_INT,
          "", 0, tempo_div_labels, "what triggers it: off = the hits of the key (the kick's part; without a key, "
          "the sound itself), or every division of the tempo (it pumps even where the kick stops)"),
    PARAM(RACK_P_DUCK_SENS, "duck_sens", "fx.duck.sens", -60.0f, 0.0f, -30.0f, PARAM_LIN, "dB", 1, NULL,
          "the level of the key (dBFS) that counts as a hit; it re-arms once the key is 12 dB under that hit"),
};

static void apply_extra(rack_t *f, int id);

#define RACK_PLATE_SIZE 1.5f /* the plate of the rack (its size when the arena was sized for 1.5) */

void rack_init(rack_t *f, float sr, float *mem, size_t mem_floats, float max_delay_s, float reverb_size)
{
    f->sr = sr;
    for (int i = 0; i < RACK_P_COUNT; i++)
        f->p[i] = rack_params[i].def;
    phaser_init(&f->phaser, sr);
    flanger_init(&f->flanger, sr);
    busfx_filter_init(&f->outf, sr);
    busfx_crush_init(&f->crush, sr);
    busfx_lim_init(&f->lim, sr);
    /* the tape's line from the end of the arena */
    f->has_tape = 0;
    if (mem && mem_floats > TAPE_MEM_FLOATS) {
        mem_floats -= TAPE_MEM_FLOATS;
        tape_init(&f->tape, sr, mem + mem_floats);
        f->has_tape = 1;
    }
    chorus_init(&f->chorus, sr);
    eq_init(&f->eq, sr);
    for (int c = 0; c < 2; c++) {
        dist_init(&f->drive[c], sr);
        dist_set(&f->drive[c], DIST_SOFT, f->p[RACK_P_DRIVE_AMOUNT], f->p[RACK_P_DRIVE_TONE], 0.0f);
    }
    f->drive_mix = f->drive_x = 0.0f, f->drive_lev = 1.0f;
    autopan_init(&f->autopan, sr);
    rotary_init(&f->rotary, sr);
    comp_init(&f->comp, sr);
    duck_init(&f->duck, sr);
    f->keyL = f->keyR = NULL;
    f->width_prev = 1.0f;
    f->beat = 0.0f, f->bpm = 120.0f;
    f->glide_k = fm_onepole((float)SYNTH_BLOCK / (0.005f * sr));

    /* the shimmer's line from the end of the arena */
    f->sh_buf = 0;
    f->sh_len = RACK_SHIMMER_LEN; /* the same window in time at higher rates: the next power of two */
    while ((float)f->sh_len * DSP_REF_SR < (float)RACK_SHIMMER_LEN * sr && f->sh_len < RACK_SHIMMER_LEN * 4)
        f->sh_len *= 2;
    if (mem && mem_floats > (size_t)f->sh_len) {
        mem_floats -= (size_t)f->sh_len;
        f->sh_buf = mem + mem_floats;
    }
    /* reverb first (it defines the sound most), shrinking its size if the arena is small */
    f->has_reverb = f->has_delay = 0;
    float size = dsp_clampf(reverb_size, 0.5f, REVERB_MAX_SIZE);
    while (size >= 0.5f && mem && reverb_mem_floats(sr, size) > mem_floats)
        size -= 0.1f;
    if (mem && size >= 0.5f) {
        reverb_init_max(&f->reverb, sr, RACK_PLATE_SIZE, size, mem); /* the plate as always, room for a hall */
        f->has_reverb = 1;
        const size_t used = reverb_mem_floats(sr, size);
        mem += used;
        mem_floats -= used;
    }
    /* the delay takes what is left, up to max_delay_s */
    float tmax = max_delay_s;
    while (tmax > 0.05f && mem && delay_mem_floats(sr, tmax) > mem_floats)
        tmax *= 0.9f;
    if (mem && tmax > 0.05f) {
        delay_init(&f->delay, sr, tmax, mem);
        f->has_delay = 1;
        f->delay_max_s = tmax;
    }
    const float ctrl = sr / (float)SYNTH_BLOCK;
    smooth_init(&f->sm_dmix, 0.01f, ctrl, 0.0f);
    smooth_init(&f->sm_rmix, 0.01f, ctrl, 0.0f);
    smooth_init(&f->sm_gain, 0.005f, ctrl, 1.0f);
    f->dmix_prev = f->rmix_prev = 0.0f;
    f->gain_prev = 1.0f;
    f->tmix_prev = 1.0f;
    f->delay_idle_s = f->reverb_idle_s = IDLE_AFTER_S; /* idle until used */
    f->dirty = 1;
    f->pending = 0;
    for (int i = 0; f->sh_buf && i < f->sh_len; i++)
        f->sh_buf[i] = 0.0f;
    for (int i = 0; i < SYNTH_BLOCK; i++)
        f->sh_fb[i] = 0.0f;
    f->sh_w = f->sh_run = 0;
    f->sh_ph = 0.0f;
    for (int id = RACK_P_BUS_COUNT; id < RACK_P_COUNT; id++) /* the settings of the descriptors */
        apply_extra(f, id);
    
}

static void set_shimmer(rack_t *f, float amount, float semitones)
{
    f->sh_amount = dsp_clampf(amount, 0.0f, 1.0f);
    /* a tap whose delay shrinks by (ratio - 1) samples per sample reads the line `ratio` times faster */
    f->sh_rate = (fm_exp2(semitones * (1.0f / 12.0f)) - 1.0f) * (1.0f / (float)(f->sh_len - 8));
}

static void set_tape(rack_t *f)
{
    const float *p = f->p;
    if (f->has_tape)
        tape_set(&f->tape, (int)p[RACK_P_TAPE], p[RACK_P_TAPE_WOW], p[RACK_P_TAPE_FLUTTER], p[RACK_P_TAPE_DRIVE],
                 p[RACK_P_TAPE_HISS], p[RACK_P_TAPE_TONE], p[RACK_P_TAPE_RATE], p[RACK_P_TAPE_SAG]);
}

/* The order of the rack from what its places ask for: an effect named twice keeps its first place; an effect no
 * place names goes just before the one that follows it in the usual order (USUAL; the last one: at the end), and
 * the output filter and the crush, at the head of that order, go to the front. So naming only the first place
 * moves that effect to the front and leaves the others as they were, and every effect runs once whatever the
 * values are. */
static const uint8_t USUAL[RACK_UNITS] = {RACK_OUTFILTER, RACK_CRUSH, RACK_PHASER, RACK_FLANGER, RACK_CHORUS, RACK_ROTARY,
                                          RACK_DELAY, RACK_REVERB, RACK_TAPE, RACK_GAIN, RACK_DRIVE, RACK_EQ, RACK_AUTOPAN,
                                          RACK_WIDTH, RACK_DUCK, RACK_COMP, RACK_LIMITER};
#define USUAL_HEAD 2 /* the output filter and the crush */

static void rack_resolve(rack_t *f)
{
    uint8_t used[RACK_UNITS] = {0};
    int n = 0;
    for (int k = 0; k < RACK_UNITS; k++) {
        const int e = (int)f->p[rack_slot_param(k)];
        if (e >= 0 && e < RACK_UNITS && !used[e])
            used[e] = 1, f->order[n++] = (uint8_t)e;
    }
    for (int u = RACK_UNITS - 1; u >= 0; u--) { /* from the last: its follower is always placed already */
        const int e = USUAL[u];
        if (used[e])
            continue;
        const int next = u + 1 < RACK_UNITS ? USUAL[u + 1] : -1;
        int at = u < USUAL_HEAD && (u + 1 >= USUAL_HEAD) ? 0 : n; /* the head's last: at the front */
        for (int i = 0; i < n; i++)
            if (f->order[i] == next && (u >= USUAL_HEAD || u + 1 < USUAL_HEAD))
                at = i;
        for (int i = n; i > at; i--)
            f->order[i] = f->order[i - 1];
        f->order[at] = (uint8_t)e;
        used[e] = 1, n++;
    }
}

/* the distortion's settings, at the mix where it glides */
static void set_drive(rack_t *f)
{
    const float *p = f->p;
    for (int c = 0; c < 2; c++)
        dist_set(&f->drive[c], (dist_mode_t)(DIST_SOFT + (int)p[RACK_P_DRIVE_MODE]), p[RACK_P_DRIVE_AMOUNT],
                 p[RACK_P_DRIVE_TONE], f->drive_mix);
}

/* a parameter outside the chorus, delay and reverb block: given to its effect at once */
static void apply_extra(rack_t *f, int id)
{
    const float *p = f->p;
    if (id <= RACK_P_PHASER_STAGES)
        phaser_set(&f->phaser, p[RACK_P_PHASER_MIX], p[RACK_P_PHASER_RATE], p[RACK_P_PHASER_CENTER], p[RACK_P_PHASER_DEPTH],
                   p[RACK_P_PHASER_FEEDBACK], 2 * ((int)p[RACK_P_PHASER_STAGES] + 1));
    else if (id <= RACK_P_FLANGER_FEEDBACK)
        flanger_set(&f->flanger, p[RACK_P_FLANGER_MIX], p[RACK_P_FLANGER_RATE], p[RACK_P_FLANGER_DELAY],
                    p[RACK_P_FLANGER_DEPTH], p[RACK_P_FLANGER_FEEDBACK]);
    else if (id <= RACK_P_SLOT_6 || id == RACK_P_SLOT_7)
        rack_resolve(f);
    else if (id == RACK_P_GAIN)
        return; /* read each block, smoothed */
    else if (id == RACK_P_TAPE_MIX)
        return; /* read each block, ramped */
    else if (id == RACK_P_SLOT_8)
        rack_resolve(f);
    else if (id >= RACK_P_DUCK_DEPTH)
        duck_set(&f->duck, p[RACK_P_DUCK_DEPTH], p[RACK_P_DUCK_ATTACK], p[RACK_P_DUCK_HOLD], p[RACK_P_DUCK_RELEASE],
                 p[RACK_P_DUCK_CURVE], p[RACK_P_DUCK_SENS]);
    else if (id == RACK_P_SLOT_17)
        rack_resolve(f);
    else if (id >= RACK_P_COMP_MIX)
        comp_set(&f->comp, p[RACK_P_COMP_MIX], p[RACK_P_COMP_THRESHOLD], p[RACK_P_COMP_RATIO], p[RACK_P_COMP_KNEE],
                 p[RACK_P_COMP_ATTACK], p[RACK_P_COMP_RELEASE], (int)p[RACK_P_COMP_AUTO_RELEASE], p[RACK_P_COMP_MAKEUP],
                 (int)p[RACK_P_COMP_AUTO_MAKEUP], (int)p[RACK_P_COMP_DETECTOR], p[RACK_P_COMP_SIDECHAIN]);
    else if (id == RACK_P_SLOT_16)
        rack_resolve(f);
    else if (id >= RACK_P_ROTARY_MIX)
        rotary_set(&f->rotary, p[RACK_P_ROTARY_MIX], (int)p[RACK_P_ROTARY_SPEED], p[RACK_P_ROTARY_ACCEL],
                   p[RACK_P_ROTARY_DRIVE], p[RACK_P_ROTARY_BALANCE], p[RACK_P_ROTARY_SPREAD], p[RACK_P_ROTARY_SLOW],
                   p[RACK_P_ROTARY_FAST]);
    else if ((id >= RACK_P_SLOT_9 && id <= RACK_P_SLOT_12) || id >= RACK_P_SLOT_13)
        rack_resolve(f);
    else if (id >= RACK_P_AUTOPAN_DEPTH)
        return; /* the auto-pan and the width: read each block, ramped */
    else if (id == RACK_P_DRIVE_LEVEL)
        return; /* read each block, following the distortion's mix */
    else if (id >= RACK_P_EQ) {
        eq_set_on(&f->eq, (int)p[RACK_P_EQ]);
        eq_set_band(&f->eq, 0, p[RACK_P_EQ_LOW_FREQ], p[RACK_P_EQ_LOW_GAIN], 1.0f);
        eq_set_band(&f->eq, 1, p[RACK_P_EQ_MID1_FREQ], p[RACK_P_EQ_MID1_GAIN], p[RACK_P_EQ_MID1_Q]);
        eq_set_band(&f->eq, 2, p[RACK_P_EQ_MID2_FREQ], p[RACK_P_EQ_MID2_GAIN], p[RACK_P_EQ_MID2_Q]);
        eq_set_band(&f->eq, 3, p[RACK_P_EQ_HIGH_FREQ], p[RACK_P_EQ_HIGH_GAIN], 1.0f);
    }
    else if (id >= RACK_P_TAPE_RATE)
        set_tape(f);
    else if (id >= RACK_P_DRIVE_MODE) {
        set_drive(f); /* its mix glides at each block (stage RACK_DRIVE) */
    }
    else if (id >= RACK_P_REVERB_TYPE) {
        if (!f->has_reverb)
            return;
        if (id <= RACK_P_REVERB_SIZE)
            reverb_set_type(&f->reverb, (int)p[RACK_P_REVERB_TYPE], p[RACK_P_REVERB_SIZE]);
        else
            reverb_set_tone(&f->reverb, p[RACK_P_REVERB_LOWCUT], p[RACK_P_REVERB_WIDTH]);
    }
    else if (id <= RACK_P_TAPE_TONE)
        set_tape(f);
    else
        set_shimmer(f, p[RACK_P_REVERB_SHIMMER], shimmer_semitones[dsp_clampi((int)p[RACK_P_REVERB_SHIMMER_PITCH], 0, 3)]);
}

void rack_set_param(rack_t *f, int id, float norm)
{
    if (id < 0 || id >= RACK_P_COUNT)
        return;
    f->p[id] = param_from_norm(&rack_params[id], norm);
    if (id < RACK_P_BUS_COUNT)
        f->dirty = 1; /* chorus, delay, reverb: set together at the next block */
    else
        apply_extra(f, id);
}

void rack_recover(rack_t *f, float *mem, size_t mem_floats, float max_delay_s, float reverb_size)
{
    float p[RACK_P_COUNT];
    for (int i = 0; i < RACK_P_COUNT; i++)
        p[i] = f->p[i];
    /* the effects on the mix keep their settings (the synth's), their state emptied */
    const busfx_filter_t outf = f->outf;
    const busfx_crush_t crush = f->crush;
    const busfx_lim_t lim = f->lim;
    rack_init(f, f->sr, mem, mem_floats, max_delay_s, reverb_size);
    for (int i = 0; i < RACK_P_COUNT; i++)
        rack_set_param(f, i, param_to_norm(&rack_params[i], p[i]));
    f->outf = outf, f->crush = crush, f->lim = lim;
    busfx_filter_reset(&f->outf);
    busfx_crush_reset(&f->crush);
    busfx_lim_reset(&f->lim);
}

void rack_tempo(rack_t *f, const tempo_t *t, int delay_div)
{
    if (delay_div > 0) { /* echo time follows the tempo */
        const float sec = dsp_clampf(tempo_div_seconds(t, delay_div), 0.02f, 2.0f);
        if (dsp_absf(sec - f->p[RACK_P_DELAY_TIME]) > 1e-4f)
            rack_set_param(f, RACK_P_DELAY_TIME, param_to_norm(&rack_params[RACK_P_DELAY_TIME], sec));
    }
    f->beat = t->beat, f->bpm = t->bpm; /* the auto-pan on the tempo's grid */
}

static void apply(rack_t *f)
{
    const float *p = f->p;
    chorus_set(&f->chorus, (chorus_mode_t)(int)p[RACK_P_CHORUS_MODE], p[RACK_P_CHORUS_MIX]);
    if (f->has_delay)
        delay_set(&f->delay, dsp_minf(p[RACK_P_DELAY_TIME], f->delay_max_s), p[RACK_P_DELAY_RATIO],
                  p[RACK_P_DELAY_FEEDBACK], p[RACK_P_DELAY_TONE], p[RACK_P_DELAY_DRIVE], p[RACK_P_DELAY_WOW],
                  (int)p[RACK_P_DELAY_PINGPONG]);
    if (f->has_reverb) {
        reverb_set(&f->reverb, p[RACK_P_REVERB_DECAY], p[RACK_P_REVERB_DAMPING], p[RACK_P_REVERB_PREDELAY]);
        reverb_set_freeze(&f->reverb, (int)p[RACK_P_REVERB_FREEZE]);
    }
    f->dirty = 0;
}

static void stage_begin(rack_t *f)
{
    if (f->dirty)
        apply(f);
    f->pending = 0;
}

static DSP_FAST_CODE void flush(rack_t *f, float *L, float *R, int n)
{
    if (!f->pending)
        return;
    for (int i = 0; i < n; i++) {
        L[i] += f->pl[i];
        R[i] += f->pr[i];
    }
    f->pending = 0;
}

static DSP_FAST_CODE void stage_chorus(rack_t *f, float *L, float *R, int n)
{
    flush(f, L, R, n);
    chorus_process(&f->chorus, L, R, L, R, n);
}

/* delay: parallel send, its wet left pending (added by the reverb after it or by flush) */
static DSP_FAST_CODE void stage_delay(rack_t *f, float *L, float *R, int n)
{
    float wl[SYNTH_BLOCK], wr[SYNTH_BLOCK];
    flush(f, L, R, n);
    const float dt = (float)n / f->sr;
    const float d0 = f->dmix_prev, d1 = smooth_next(&f->sm_dmix, f->has_delay ? f->p[RACK_P_DELAY_MIX] : 0.0f);
    f->dmix_prev = d1;
    const int was_idle = f->delay_idle_s >= IDLE_AFTER_S;
    f->delay_idle_s = (d0 <= 1e-5f && d1 <= 1e-5f) ? f->delay_idle_s + dt : 0.0f;
    const int delay_on = f->has_delay && f->delay_idle_s < IDLE_AFTER_S;
    if (delay_on && was_idle)
        delay_snap(&f->delay); /* tape glide only while running, not when starting */
    if (delay_on) {
        const int muted = d1 <= 1e-5f;
        for (int i = 0; i < n; i++) {
            wl[i] = muted ? 0.0f : L[i];
            wr[i] = muted ? 0.0f : R[i];
        }
        delay_process(&f->delay, wl, wr, f->pl, f->pr, n);
        dsp_ramp_mul(f->pl, d0, d1, n);
        dsp_ramp_mul(f->pr, d0, d1, n);
        f->pending = 1;
    }
}

/* reverb: send = the signal and the echoes still pending, wet added */
static DSP_FAST_CODE void stage_reverb(rack_t *f, float *L, float *R, int n)
{
    float wl[SYNTH_BLOCK], wr[SYNTH_BLOCK], send[SYNTH_BLOCK] = {0.0f}; /* zeroed: n may be short */
    const float dt = (float)n / f->sr;
    const float r0 = f->rmix_prev, r1 = smooth_next(&f->sm_rmix, f->has_reverb ? f->p[RACK_P_REVERB_MIX] : 0.0f);
    f->rmix_prev = r1;
    f->reverb_idle_s = (r0 <= 1e-5f && r1 <= 1e-5f) ? f->reverb_idle_s + dt : 0.0f;
    /* a muted reverb goes idle; if it was frozen, the frozen tail is kept for when it comes back */
    const int reverb_on = f->has_reverb && f->reverb_idle_s < IDLE_AFTER_S;
    if (!reverb_on) {
        f->sh_run = 0; /* nothing of the old tail comes back when the reverb does */
        flush(f, L, R, n);
        return;
    }
    const int muted = r1 <= 1e-5f, echoes = f->pending;
    for (int i = 0; i < n; i++)
        send[i] = muted ? 0.0f : 0.5f * (L[i] + R[i] + (echoes ? f->pl[i] + f->pr[i] : 0.0f));
    /* shimmer: the last block's transposed tail joins the send; then this block's tail is transposed for the next.
     * Two taps half a window apart read the tail faster (or slower) than it is written, cross-faded where each
     * jumps back (the rotating-head transposer); a tanh bounds the loop */
    const int shimmer = f->sh_buf && f->sh_amount > 0.0f;
    if (shimmer && f->sh_run && !muted)
        for (int i = 0; i < n; i++)
            send[i] += f->sh_fb[i];
    reverb_process(&f->reverb, send, wl, wr, n);
    if (shimmer) {
        /* the gain of the loop follows the decay: a long tail returns less at each pass (its reverb gives more
         * back), so the amount means the same at every decay and the loop cannot run away */
        const float dc = f->p[RACK_P_REVERB_DECAY], win = (float)(f->sh_len - 8);
        const float g = f->sh_amount * dsp_minf(SHIMMER_K * (1.0f - dc), 0.7f);
        for (int i = 0; i < n; i++) {
            f->sh_buf[f->sh_w] = 0.5f * (wl[i] + wr[i]);
            f->sh_ph = fm_frac(f->sh_ph + f->sh_rate);
            float y = 0.0f;
            for (int k = 0; k < 2; k++) {
                const float ph = fm_frac(f->sh_ph + 0.5f * (float)k);
                const float d = 2.0f + win * (1.0f - ph);
                y += dsp_ring_lerp(f->sh_buf, f->sh_len - 1, f->sh_w, d) * (0.5f - 0.5f * fm_cos(ph));
            }
            f->sh_fb[i] = fm_tanh(g * y);
            f->sh_w = (f->sh_w + 1) & (f->sh_len - 1);
        }
        f->sh_run = 1;
    } else
        f->sh_run = 0;
    dsp_ramp_mul(wl, r0, r1, n);
    dsp_ramp_mul(wr, r0, r1, n);
    flush(f, L, R, n);
    for (int i = 0; i < n; i++) {
        L[i] += wl[i];
        R[i] += wr[i];
    }
}

DSP_FAST_CODE void rack_process(rack_t *f, float *L, float *R, int n)
{
    stage_begin(f);
    for (int k = 0; k < RACK_UNITS; k++)
        switch (f->order[k]) {
        case RACK_PHASER:
            flush(f, L, R, n);
            phaser_process(&f->phaser, L, R, n); /* untouched while its mix is 0 */
            break;
        case RACK_FLANGER:
            flush(f, L, R, n);
            flanger_process(&f->flanger, L, R, n);
            break;
        case RACK_CHORUS: stage_chorus(f, L, R, n); break;
        case RACK_DELAY: stage_delay(f, L, R, n); break;
        case RACK_TAPE:
            flush(f, L, R, n);
            if (f->has_tape) {
                const float m0 = f->tmix_prev, m1 = f->p[RACK_P_TAPE_MIX];
                f->tmix_prev = m1;
                if (m0 >= 1.0f && m1 >= 1.0f) { /* all wet: as it always was */
                    tape_process(&f->tape, L, R, n);
                    break;
                }
                float dl[SYNTH_BLOCK], dr[SYNTH_BLOCK];
                for (int i = 0; i < n; i++)
                    dl[i] = L[i], dr[i] = R[i];
                tape_process(&f->tape, L, R, n);
                const float step = (m1 - m0) / (float)n;
                for (int i = 0; i < n; i++) { /* the blend ramps over the block */
                    const float m = m0 + step * (float)(i + 1);
                    L[i] = dl[i] + m * (L[i] - dl[i]);
                    R[i] = dr[i] + m * (R[i] - dr[i]);
                }
            }
            break;
        case RACK_DRIVE: {
            /* its mix glides over about 5 ms, its level follows the mix; switched on or off, it fades in or out from
             * the signal itself (the shaper delays what goes through it: no jump in time) */
            const float want = f->p[RACK_P_DRIVE_MIX], xwant = want > 0.0f ? 1.0f : 0.0f;
            if (f->drive_mix != want) {
                f->drive_mix += (want - f->drive_mix) * f->glide_k;
                if (dsp_absf(want - f->drive_mix) < 1e-4f)
                    f->drive_mix = want;
                set_drive(f);
            }
            const float x0 = f->drive_x;
            float x1 = x0 + (xwant - x0) * f->glide_k;
            if (dsp_absf(xwant - x1) < 1e-4f)
                x1 = xwant;
            f->drive_x = x1;
            if (x0 <= 0.0f && x1 <= 0.0f)
                break; /* off (its default): untouched */
            if (x0 <= 0.0f) /* starting from idle: no stale history */
                dist_reset(&f->drive[0]), dist_reset(&f->drive[1]);
            flush(f, L, R, n);
            float yl[SYNTH_BLOCK], yr[SYNTH_BLOCK];
            dist_process(&f->drive[0], L, yl, n);
            dist_process(&f->drive[1], R, yr, n);
            const float l0 = f->drive_lev, l1 = 1.0f + f->drive_mix * (fm_db2lin(f->p[RACK_P_DRIVE_LEVEL]) - 1.0f);
            f->drive_lev = l1;
            const float inv = 1.0f / (float)n;
            for (int i = 0; i < n; i++) {
                const float t = (float)(i + 1) * inv, x = x0 + (x1 - x0) * t, g = l0 + (l1 - l0) * t;
                L[i] += (yl[i] * g - L[i]) * x;
                R[i] += (yr[i] * g - R[i]) * x;
            }
            break;
        }
        case RACK_GAIN: {
            flush(f, L, R, n);
            const float g0 = f->gain_prev, g1 = smooth_next_exact(&f->sm_gain, fm_db2lin(f->p[RACK_P_GAIN]));
            f->gain_prev = g1;
            if (g0 != 1.0f || g1 != 1.0f) { /* at 0 dB: untouched */
                dsp_ramp_mul(L, g0, g1, n);
                dsp_ramp_mul(R, g0, g1, n);
            }
            break;
        }
        case RACK_EQ:
            if (f->eq.on || f->eq.mix_prev > 0.0f) { /* off (its default): untouched */
                flush(f, L, R, n);
                eq_process(&f->eq, L, R, n);
            }
            break;
        case RACK_AUTOPAN: {
            const float d = f->p[RACK_P_AUTOPAN_DEPTH];
            if (d > 0.0f || f->autopan.gl != 1.0f || f->autopan.gr != 1.0f) { /* at 0 (its default): untouched */
                flush(f, L, R, n);
                const int div = (int)f->p[RACK_P_AUTOPAN_SYNC];
                const float grid = div > 0 ? fm_frac(f->beat / tempo_div_beats[div]) : -1.0f;
                autopan_process(&f->autopan, L, R, n, d, f->p[RACK_P_AUTOPAN_RATE], (int)f->p[RACK_P_AUTOPAN_SHAPE], grid);
            }
            break;
        }
        case RACK_WIDTH: {
            const float w0 = f->width_prev, w1 = f->p[RACK_P_WIDTH];
            f->width_prev = w1;
            if (w0 != 1.0f || w1 != 1.0f) { /* at 1 (its default): untouched */
                flush(f, L, R, n);
                width_process(L, R, n, w0, w1);
            }
            break;
        }
        case RACK_ROTARY:
            if (f->rotary.mix > 0.0f || f->rotary.mix_prev > 0.0f) { /* off (its default): untouched */
                flush(f, L, R, n);
                rotary_process(&f->rotary, L, R, n);
            }
            break;
        case RACK_COMP:
            if (f->comp.mix > 0.0f || f->comp.mix_prev > 0.0f) { /* off (its default): untouched */
                flush(f, L, R, n);
                comp_process(&f->comp, L, R, f->keyL, f->keyR, n);
            }
            break;
        case RACK_DUCK:
            if (f->duck.depth > 0.0f || f->duck.gain_prev < 1.0f) { /* off (its default): untouched */
                flush(f, L, R, n);
                const int div = (int)f->p[RACK_P_DUCK_TRIGGER];
                const float per = div > 0 ? 1.0f / tempo_div_beats[div] : 0.0f;
                duck_process(&f->duck, L, R, f->keyL, f->keyR, n, div > 0 ? f->beat * per : -1.0f,
                             f->bpm * (1.0f / 60.0f) / f->sr * per);
            }
            break;
        case RACK_OUTFILTER:
            flush(f, L, R, n);
            busfx_filter_process(&f->outf, L, R, n);
            break;
        case RACK_CRUSH:
            flush(f, L, R, n);
            busfx_crush_process(&f->crush, L, R, n);
            break;
        case RACK_LIMITER:
            flush(f, L, R, n);
            busfx_lim_process(&f->lim, L, R, n);
            break;
        default: stage_reverb(f, L, R, n); break;
        }
    flush(f, L, R, n);
}
