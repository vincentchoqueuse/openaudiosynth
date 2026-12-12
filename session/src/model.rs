//! The session format (version 0): what a composer writes. Tracks, buses and master are oasynth's own (the sound);
//! clips, scenes, arrangement and harmony are the composition, compiled into an oasynth song by `compile`.
//! Every struct refuses unknown keys, so a typo is an error, not a silent default. The doc comments are the
//! format's documentation: `oasession schema` gives them to a composing program as a JSON Schema.

use indexmap::IndexMap;
use schemars::JsonSchema;
use serde::{Deserialize, Serialize};
use serde_json::Value;

pub const VERSION: u32 = 0;

fn is_false(b: &bool) -> bool {
    !*b
}
fn yes() -> bool {
    true
}
fn is_true(b: &bool) -> bool {
    *b
}

/// A session: instruments and mix (oasynth's tracks, buses, master), the harmony, clips that loop on their own
/// length, scenes that launch clips together, and the arrangement that plays scenes one after the other.
#[derive(Serialize, Deserialize, JsonSchema, Debug, Clone, PartialEq)]
#[serde(deny_unknown_fields)]
pub struct Session {
    /// The format's version: 0.
    pub oasession: u32,
    pub name: String,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub description: Option<String>,
    /// Tempo, 20 .. 300.
    pub bpm: f64,
    /// Beats in a bar (4).
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub beats_per_bar: Option<f64>,
    /// 0 .. 0.5: every second step late by that part of a step, for grids and phrases.
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub swing: Option<f64>,
    /// How automation holds across the arrangement. "entry" (default): every entry starts from the base values
    /// (the tracks', buses' and master's settings), so a curve never leaks into the next entry. "song": a value
    /// holds until something moves it again (oasynth's own behaviour; what `import` gives).
    #[serde(default, skip_serializing_if = "Scope::is_entry")]
    pub automation_scope: Scope,
    /// Named progressions that clips read: change a chord here and every clip that follows it changes.
    #[serde(default, skip_serializing_if = "IndexMap::is_empty")]
    pub harmony: IndexMap<String, Progression>,
    /// oasynth tracks by name, as in an oasynth song (patch, level, pan, out, sends, fx, key, set, macros,
    /// transpose, trim, humanize_ms, humanize_velocity): `oasynth info` describes them.
    #[schemars(with = "IndexMap<String, serde_json::Map<String, Value>>")]
    pub tracks: IndexMap<String, Value>,
    /// oasynth buses by name (level, mute, fx, key).
    #[serde(default, skip_serializing_if = "IndexMap::is_empty")]
    #[schemars(with = "IndexMap<String, serde_json::Map<String, Value>>")]
    pub buses: IndexMap<String, Value>,
    /// oasynth's master (level, fx, normalize, fade_in, fade_out, tail).
    #[serde(default, skip_serializing_if = "Option::is_none")]
    #[schemars(with = "Option<serde_json::Map<String, Value>>")]
    pub master: Option<Value>,
    /// Clips by name: each belongs to one track and loops on its own length.
    pub clips: IndexMap<String, Clip>,
    /// Scenes by name: which clip each track plays, and what moves while they play.
    pub scenes: IndexMap<String, Scene>,
    /// The scenes one after the other, each for a number of bars.
    pub arrangement: Vec<Entry>,
    /// Curves counted from the start of the song (rarely needed: prefer a scene's or an entry's).
    #[serde(default, skip_serializing_if = "Vec::is_empty")]
    pub automation: Vec<Auto>,
}

#[derive(Serialize, Deserialize, JsonSchema, Debug, Clone, Copy, PartialEq, Default)]
#[serde(rename_all = "lowercase")]
pub enum Scope {
    #[default]
    Entry,
    Song,
}
impl Scope {
    fn is_entry(&self) -> bool {
        *self == Scope::Entry
    }
}

/// A progression: chords over a length, each with its bass note. The beat of a change is the beat it belongs
/// to (a bar, a half-bar, a beat); a clip that strikes on another grid plays it from its last strike before
/// that beat (see `early`).
#[derive(Serialize, Deserialize, JsonSchema, Debug, Clone, PartialEq)]
#[serde(deny_unknown_fields)]
pub struct Progression {
    /// Beats; the progression loops on it.
    pub length: f64,
    pub changes: Vec<Change>,
}

#[derive(Serialize, Deserialize, JsonSchema, Debug, Clone, PartialEq)]
#[serde(deny_unknown_fields)]
pub struct Change {
    /// Beat of the change, from the progression's start.
    pub at: f64,
    /// The voicing, note names low to high: ["G3", "Ab3", "C4"].
    pub chord: Vec<String>,
    /// The bass note: the chord's root, as a rule.
    pub bass: String,
    /// Its name, for the reader: "Fm(add9)".
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub name: Option<String>,
}

/// A clip: the notes of one track over a loop. Exactly one source of notes: `events`, `grid`, `phrase` (written
/// notes), or `chords`, `bass`, `line` (generated from a progression on a rhythm).
#[derive(Serialize, Deserialize, JsonSchema, Debug, Clone, PartialEq)]
#[serde(deny_unknown_fields)]
pub struct Clip {
    /// The track that plays it.
    pub track: String,
    /// Loop length in beats (generated clips, envelopes and LFOs need it; written notes default to their own end).
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub length: Option<f64>,
    /// [[note, start, length, velocity], ...] in beats.
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub events: Option<Vec<Value>>,
    /// Rows of steps: {"kick": "x...x...", "chat": "..x."}; x hit, X accent, o soft, . rest.
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub grid: Option<IndexMap<String, String>>,
    /// A phrase, one token per step: "C2 - E2 _ A2+C3+E3".
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub phrase: Option<String>,
    /// The chords of a progression struck on a rhythm.
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub chords: Option<FromHarmony>,
    /// The bass notes of a progression: held, or struck on a rhythm, changing with the chords.
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub bass: Option<FromHarmony>,
    /// A line that walks the chord's tones on a rhythm (never one note).
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub line: Option<FromHarmony>,
    /// Beats per step of a grid or a phrase (0.25).
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub step: Option<f64>,
    /// Velocity of a grid's or a phrase's notes, 1 .. 127 (100).
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub velocity: Option<f64>,
    /// Part of a step a grid's or phrase's note sounds, 0.01 .. 1.
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub gate: Option<f64>,
    /// Swing of this clip, 0 .. 0.5.
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub swing: Option<f64>,
    /// Clip envelopes: curves on the clip's track, beats from the clip's start, repeated with the loop.
    #[serde(default, skip_serializing_if = "Vec::is_empty")]
    pub envelopes: Vec<Envelope>,
    /// LFOs on the clip's track, running from the clip's start.
    #[serde(default, skip_serializing_if = "Vec::is_empty")]
    pub lfos: Vec<Lfo>,
}

/// Notes generated from a progression.
#[derive(Serialize, Deserialize, JsonSchema, Debug, Clone, PartialEq)]
#[serde(deny_unknown_fields)]
pub struct FromHarmony {
    /// The progression's name in `harmony`.
    pub harmony: String,
    /// The rhythm the notes are struck on. A bass without one holds each note until the next change.
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub rhythm: Option<Rhythm>,
    /// For a bass: the chords' rhythm, so that it changes on the same strike as them (early with them).
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub follow: Option<Rhythm>,
    /// How early a change may come, in beats (0.75: up to three sixteenths). 0: always on its beat.
    #[serde(default = "early_default")]
    pub early: f64,
    /// Length of a struck note in beats (cut before the next strike).
    #[serde(default = "len_default")]
    pub note_length: f64,
    /// Octaves added to every note.
    #[serde(default, skip_serializing_if = "is_zero_i")]
    pub octave: i32,
    /// Velocities: of the strike that starts a chord, of the first strike of a cycle, of the others.
    #[serde(default = "vel_default")]
    pub velocity: [u8; 3],
    /// For a line: the indexes into the chord's voicing the strikes walk through, restarting with the cycle.
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub order: Option<Vec<usize>>,
}
fn early_default() -> f64 {
    0.75
}
fn len_default() -> f64 {
    0.5
}
fn vel_default() -> [u8; 3] {
    [114, 100, 90]
}
fn is_zero_i(v: &i32) -> bool {
    *v == 0
}

/// A rhythm in sixteenths, looping every `cycle` sixteenths. Exactly one of `every` (one strike every N,
/// restarting with the cycle: every 3 over 32 is 3-3-...-3-2), `euclid` (that many strikes spread as evenly as
/// possible over the cycle) or `steps` (the sixteenths themselves).
#[derive(Serialize, Deserialize, JsonSchema, Debug, Clone, PartialEq)]
#[serde(deny_unknown_fields)]
pub struct Rhythm {
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub every: Option<u32>,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub euclid: Option<u32>,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub steps: Option<Vec<u32>>,
    /// Sixteenths in the cycle (16: a bar of 4/4, 32: two).
    pub cycle: u32,
    /// Sixteenths the pattern is shifted later.
    #[serde(default, skip_serializing_if = "is_zero_u")]
    pub rotate: u32,
}
fn is_zero_u(v: &u32) -> bool {
    *v == 0
}

/// A clip envelope: a curve on a setting of the clip's track, from the clip's start.
#[derive(Serialize, Deserialize, JsonSchema, Debug, Clone, PartialEq)]
#[serde(deny_unknown_fields)]
pub struct Envelope {
    /// A macro's name, "level", "pan", "send:BUS", an effect's setting ("delay.mix") or a parameter's name.
    pub param: String,
    /// [[beat, value], [beat, value, curve]]: curve -1 .. 1 bends the segment that reaches the point.
    pub points: Vec<Vec<f64>>,
    /// Repeated with every loop of the clip (true), or once from its start.
    #[serde(default = "yes", skip_serializing_if = "is_true")]
    pub repeat: bool,
}

/// An LFO: a setting moved between `low` and `high` by a periodic shape.
#[derive(Serialize, Deserialize, JsonSchema, Debug, Clone, PartialEq)]
#[serde(deny_unknown_fields)]
pub struct Lfo {
    /// On a track (in a scene or an entry; in a clip it is the clip's track).
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub track: Option<String>,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub bus: Option<String>,
    #[serde(default, skip_serializing_if = "is_false")]
    pub master: bool,
    pub param: String,
    pub shape: Shape,
    /// One cycle, in beats (16: four bars).
    pub period: f64,
    pub low: f64,
    pub high: f64,
    /// Where in its cycle it starts, 0 .. 1 (0: at `low` for sine, triangle and saw).
    #[serde(default, skip_serializing_if = "is_zero_f")]
    pub phase: f64,
}
fn is_zero_f(v: &f64) -> bool {
    *v == 0.0
}

#[derive(Serialize, Deserialize, JsonSchema, Debug, Clone, Copy, PartialEq)]
#[serde(rename_all = "lowercase")]
pub enum Shape {
    Sine,
    Triangle,
    Saw,
    Ramp,
    Square,
}

/// A curve, as in oasynth: on a track, a bus or the master.
#[derive(Serialize, Deserialize, JsonSchema, Debug, Clone, PartialEq)]
#[serde(deny_unknown_fields)]
pub struct Auto {
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub track: Option<String>,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub bus: Option<String>,
    #[serde(default, skip_serializing_if = "is_false")]
    pub master: bool,
    pub param: String,
    /// [[beat, value], [beat, value, curve]], beats from the start of the scene's entry.
    pub points: Vec<Vec<f64>>,
}

/// A clip, or clips played one after the other and again (a chain: ["bass_a", "bass_a", "bass_b"]).
#[derive(Serialize, Deserialize, JsonSchema, Debug, Clone, PartialEq)]
#[serde(untagged)]
pub enum Chain {
    One(String),
    Many(Vec<String>),
}
impl Chain {
    pub fn names(&self) -> Vec<&str> {
        match self {
            Chain::One(c) => vec![c.as_str()],
            Chain::Many(v) => v.iter().map(String::as_str).collect(),
        }
    }
}

/// A scene: the clip each track plays, and what moves while they play (curves and LFOs, beats from the start of
/// each entry that plays the scene).
#[derive(Serialize, Deserialize, JsonSchema, Debug, Clone, PartialEq)]
#[serde(deny_unknown_fields)]
pub struct Scene {
    /// {"TRACK": "CLIP"} or {"TRACK": ["CLIP", "CLIP"]} (a chain); a track not named is silent.
    pub clips: IndexMap<String, Chain>,
    #[serde(default, skip_serializing_if = "Vec::is_empty")]
    pub automation: Vec<Auto>,
    #[serde(default, skip_serializing_if = "Vec::is_empty")]
    pub lfos: Vec<Lfo>,
}

/// An entry of the arrangement: a scene for a number of bars, with what is particular to this time.
#[derive(Serialize, Deserialize, JsonSchema, Debug, Clone, PartialEq)]
#[serde(deny_unknown_fields)]
pub struct Entry {
    pub scene: String,
    /// The section's name in the song (the scene's by default).
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub name: Option<String>,
    pub bars: f64,
    /// {"TRACK": bars}: the track's clip starts that many bars late (launched later).
    #[serde(default, skip_serializing_if = "IndexMap::is_empty")]
    pub enter: IndexMap<String, u32>,
    /// {"TRACK": "CLIP"} or a chain: another clip than the scene's for this entry.
    #[serde(default, skip_serializing_if = "IndexMap::is_empty")]
    pub clips: IndexMap<String, Chain>,
    /// Tracks of the scene left silent in this entry.
    #[serde(default, skip_serializing_if = "Vec::is_empty")]
    pub without: Vec<String>,
    #[serde(default, skip_serializing_if = "Vec::is_empty")]
    pub automation: Vec<Auto>,
    #[serde(default, skip_serializing_if = "Vec::is_empty")]
    pub lfos: Vec<Lfo>,
}
