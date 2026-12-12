//! A session compiled into an oasynth song (format 1): clips become patterns, entries of the arrangement become
//! sections that play the scenes' clips, and clip envelopes, LFOs and curves become the sections' automation.
//! With the "entry" scope every automated setting starts each entry from its base value, so nothing leaks.

use crate::model::*;
use crate::rhythm;
use anyhow::{anyhow, bail, Context, Result};
use indexmap::IndexMap;
use serde_json::{json, Map, Value};
use std::collections::BTreeMap;

pub fn bpb(s: &Session) -> f64 {
    s.beats_per_bar.unwrap_or(4.0)
}

/// What a curve is on, and which setting.
#[derive(Clone, Debug, PartialEq, Eq, PartialOrd, Ord)]
pub struct Target {
    pub scope: &'static str, // "track", "bus", "master"
    pub name: String,
    pub param: String,
}

impl Target {
    fn of_auto(a: &Auto) -> Result<Target> {
        Self::make(&a.track, &a.bus, a.master, &a.param)
    }
    fn of_lfo(l: &Lfo) -> Result<Target> {
        Self::make(&l.track, &l.bus, l.master, &l.param)
    }
    fn make(track: &Option<String>, bus: &Option<String>, master: bool, param: &str) -> Result<Target> {
        let n = track.is_some() as u8 + bus.is_some() as u8 + master as u8;
        if n != 1 {
            bail!("one of \"track\", \"bus\" or \"master\": true says what the curve is on");
        }
        Ok(match (track, bus) {
            (Some(t), _) => Target { scope: "track", name: t.clone(), param: param.into() },
            (_, Some(b)) => Target { scope: "bus", name: b.clone(), param: param.into() },
            _ => Target { scope: "master", name: String::new(), param: param.into() },
        })
    }
    fn to_json(&self, points: &[Vec<f64>]) -> Value {
        let mut m = Map::new();
        match self.scope {
            "track" => {
                m.insert("track".into(), json!(self.name));
            }
            "bus" => {
                m.insert("bus".into(), json!(self.name));
            }
            _ => {
                m.insert("master".into(), json!(true));
            }
        }
        m.insert("param".into(), json!(self.param));
        m.insert("points".into(), json!(points));
        Value::Object(m)
    }
    pub fn label(&self) -> String {
        match self.scope {
            "master" => format!("master.{}", self.param),
            s => format!("{s} {}.{}", self.name, self.param),
        }
    }
}

/// An LFO as points: 16 per cycle (two per edge for the square), from `from` to `to` beats.
pub fn lfo_points(l: &Lfo, from: f64, to: f64) -> Result<Vec<Vec<f64>>> {
    if !(l.period > 0.0) {
        bail!("an LFO's period is above 0 beats");
    }
    let wave = |x: f64| -> f64 {
        let x = x.rem_euclid(1.0);
        match l.shape {
            Shape::Sine => 0.5 - 0.5 * (2.0 * std::f64::consts::PI * x).cos(),
            Shape::Triangle => if x < 0.5 { 2.0 * x } else { 2.0 - 2.0 * x },
            Shape::Saw => x,
            Shape::Ramp => 1.0 - x,
            Shape::Square => if x < 0.5 { 1.0 } else { 0.0 },
        }
    };
    let val = |b: f64| -> f64 {
        let v = l.low + (l.high - l.low) * wave((b - from) / l.period + l.phase);
        (v * 10000.0).round() / 10000.0
    };
    let mut pts = vec![];
    let step = l.period / 16.0;
    let mut b = from;
    while b < to - 1e-9 {
        pts.push(vec![round4(b - 0.0), val(b)]);
        b += step;
    }
    pts.push(vec![round4(to), val(to)]);
    if l.shape == Shape::Square { // hold each level to its edge: a point just before each change
        let mut sq = vec![];
        for w in pts.windows(2) {
            sq.push(w[0].clone());
            if w[0][1] != w[1][1] {
                sq.push(vec![w[1][0], w[0][1]]);
            }
        }
        sq.push(pts.last().unwrap().clone());
        pts = sq;
    }
    Ok(pts)
}

fn round4(x: f64) -> f64 {
    (x * 10000.0).round() / 10000.0
}

/// The value a setting has when nothing moves it: what the track, the bus or the master sets.
pub fn base(s: &Session, t: &Target) -> Option<f64> {
    let obj = match t.scope {
        "track" => s.tracks.get(&t.name)?,
        "bus" => s.buses.get(&t.name)?,
        _ => s.master.as_ref().unwrap_or(&Value::Null),
    };
    let num = |v: Option<&Value>, d: f64| v.and_then(|x| x.as_f64()).or(Some(d));
    let p = t.param.as_str();
    match p {
        "level" => return num(obj.get("level"), 0.0),
        "pan" => return num(obj.get("pan"), 0.0),
        "mute" => return Some(if obj.get("mute").and_then(|m| m.as_bool()).unwrap_or(false) { 1.0 } else { 0.0 }),
        _ => {}
    }
    if let Some(bus) = p.strip_prefix("send:") {
        return num(obj.get("sends").and_then(|x| x.get(bus)), 0.0);
    }
    if let Some((fx, key)) = p.split_once('.') {
        let chain = obj.get("fx")?;
        let items: Vec<(String, Value)> = match chain {
            Value::Array(a) => a.iter().filter_map(|i| match i {
                Value::String(n) => Some((n.clone(), json!({}))),
                Value::Object(o) if o.len() == 1 => o.iter().next().map(|(k, v)| (k.clone(), v.clone())),
                _ => None,
            }).collect(),
            Value::Object(o) => o.iter().map(|(k, v)| (k.clone(), v.clone())).collect(),
            _ => vec![],
        };
        return items.iter().find(|(n, _)| n == fx).and_then(|(_, v)| v.get(key)).and_then(|x| x.as_f64());
    }
    for group in ["macros", "set"] {
        if let Some(v) = obj.get(group).and_then(|g| g.get(p)).and_then(|x| x.as_f64()) {
            return Some(v);
        }
    }
    None
}

/// The pattern of a clip, in oasynth's format.
pub fn pattern(s: &Session, name: &str, c: &Clip) -> Result<Value> {
    let mut m = Map::new();
    let forms = [c.events.is_some(), c.grid.is_some(), c.phrase.is_some(), c.chords.is_some(), c.bass.is_some(), c.line.is_some()];
    if forms.iter().filter(|x| **x).count() != 1 {
        bail!("clips.{name}: exactly one of events, grid, phrase, chords, bass or line");
    }
    let gen = c.chords.as_ref().map(|h| ("chords", h)).or(c.bass.as_ref().map(|h| ("bass", h))).or(c.line.as_ref().map(|h| ("line", h)));
    if let Some((kind, h)) = gen {
        let length = c.length.ok_or_else(|| anyhow!("clips.{name}: a generated clip needs its \"length\" (beats)"))?;
        let p = s.harmony.get(&h.harmony).ok_or_else(|| anyhow!("clips.{name}.{kind}.harmony: no progression named {:?}", h.harmony))?;
        let ev = match kind {
            "chords" => rhythm::chords(h, p, length),
            "bass" => rhythm::bass(h, p, length),
            _ => rhythm::line(h, p, length),
        }
        .with_context(|| format!("clips.{name}.{kind}"))?;
        m.insert("length".into(), json!(length));
        m.insert("events".into(), json!(ev.iter().map(|(n, t, l, v)| json!([n, t, l, v])).collect::<Vec<_>>()));
        return Ok(Value::Object(m));
    }
    if let Some(ph) = &c.phrase {
        m.insert("notes".into(), json!(ph));
    }
    if let Some(g) = &c.grid {
        m.insert("grid".into(), json!(g));
    }
    if let Some(e) = &c.events {
        m.insert("events".into(), json!(e));
    }
    for (k, v) in [("step", c.step), ("length", c.length), ("velocity", c.velocity), ("gate", c.gate), ("swing", c.swing)] {
        if let Some(x) = v {
            m.insert(k.into(), json!(x));
        }
    }
    Ok(Value::Object(m))
}

/// What one entry plays: track -> (clips one after the other, bars late).
pub fn plays<'a>(s: &'a Session, i: usize) -> Result<IndexMap<String, (Vec<&'a str>, u32)>> {
    let e = &s.arrangement[i];
    let where_ = format!("arrangement[{i}]");
    let sc = s.scenes.get(&e.scene).ok_or_else(|| anyhow!("{where_}.scene: no scene named {:?}", e.scene))?;
    let mut out = IndexMap::new();
    for (t, c) in sc.clips.iter().chain(e.clips.iter()) {
        if c.names().is_empty() {
            bail!("{where_}: an empty chain on {t:?}");
        }
        out.insert(t.clone(), (c.names(), 0));
    }
    for t in &e.without {
        if out.shift_remove(t).is_none() {
            bail!("{where_}.without: the scene plays nothing on {t:?}");
        }
    }
    for (t, k) in &e.enter {
        match out.get_mut(t) {
            Some(p) => p.1 = *k,
            None => bail!("{where_}.enter.{t}: the entry plays nothing on that track"),
        }
        if (*k as f64) >= e.bars {
            bail!("{where_}.enter.{t}: {k} bars late in an entry of {} bars", e.bars);
        }
    }
    for (t, (cs, _)) in &out {
        for c in cs {
            let clip = s.clips.get(*c).ok_or_else(|| anyhow!("{where_}: no clip named {c:?} (track {t})"))?;
            if &clip.track != t {
                bail!("{where_}: clip {c:?} belongs to track {:?}, not {t:?}", clip.track);
            }
            if cs.len() > 1 && (!clip.envelopes.is_empty() || !clip.lfos.is_empty()) {
                bail!("{where_}: clip {c:?} has envelopes or LFOs, and is in a chain: they are for a clip played alone");
            }
        }
    }
    Ok(out)
}

/// The song. Warnings (things allowed but probably not meant) are pushed to `warn`.
pub fn compile(s: &Session, warn: &mut Vec<String>) -> Result<Value> {
    if s.oasession != VERSION {
        bail!("oasession: the format's version is {VERSION}");
    }
    for (n, c) in &s.clips {
        if !s.tracks.contains_key(&c.track) {
            bail!("clips.{n}.track: no track named {:?}", c.track);
        }
        if (!c.envelopes.is_empty() || !c.lfos.is_empty()) && c.length.is_none() {
            bail!("clips.{n}: envelopes and LFOs loop with the clip: give its \"length\" (beats)");
        }
        for l in &c.lfos {
            if l.track.is_some() || l.bus.is_some() || l.master {
                bail!("clips.{n}.lfos: a clip's LFO is on the clip's track; leave track, bus and master out");
            }
        }
    }
    for (n, p) in &s.harmony {
        let mut last = -1.0;
        for (i, c) in p.changes.iter().enumerate() {
            if c.at < last || c.at < 0.0 || c.at >= p.length {
                bail!("harmony.{n}.changes[{i}]: the changes go forward, inside 0 .. length ({})", p.length);
            }
            if c.chord.is_empty() {
                bail!("harmony.{n}.changes[{i}]: a chord has at least one note");
            }
            last = c.at;
        }
        if p.changes.is_empty() {
            bail!("harmony.{n}: at least one change");
        }
    }
    let bpb = bpb(s);
    let mut patterns = Map::new();
    for (n, c) in &s.clips {
        patterns.insert(n.clone(), pattern(s, n, c)?);
    }
    // every setting automated anywhere: the "entry" scope resets the others at each entry
    let mut sections = vec![];
    let mut per_entry: Vec<BTreeMap<Target, (String, Vec<Vec<f64>>)>> = vec![];
    for (i, e) in s.arrangement.iter().enumerate() {
        let where_ = format!("arrangement[{i}]");
        let len = e.bars * bpb;
        let pl = plays(s, i)?;
        let sc = &s.scenes[&e.scene];
        let mut curves: BTreeMap<Target, (String, Vec<Vec<f64>>)> = BTreeMap::new();
        let mut put = |t: Target, from: String, pts: Vec<Vec<f64>>, warn: &mut Vec<String>| -> Result<()> {
            if let Some((other, old)) = curves.get_mut(&t) {
                if *other == from {
                    warn.push(format!("{where_}: {} has two curves in {from}; the second is joined to the first", t.label()));
                    old.extend(pts);
                    old.sort_by(|a, b| a[0].partial_cmp(&b[0]).unwrap());
                    return Ok(());
                }
                bail!("{where_}: {} is moved by both {other} and {from}: one source per setting", t.label());
            }
            curves.insert(t, (from, pts));
            Ok(())
        };
        for (track, (chain, late)) in &pl {
            if chain.len() > 1 {
                continue;
            }
            let clip = &chain[0];
            let c = &s.clips[*clip];
            let start = *late as f64 * bpb;
            if let Some(cl) = c.length {
                if ((len - start) / cl).fract().abs() > 1e-6 && ((len - start) / cl).fract() < 1.0 - 1e-6 {
                    warn.push(format!("{where_}: clip {clip:?} ({cl} beats) is cut by the entry's end"));
                }
            }
            for (k, env) in c.envelopes.iter().enumerate() {
                let cl = c.length.unwrap();
                let mut pts = vec![];
                let mut off = start;
                while off < len - 1e-9 {
                    for p in &env.points {
                        if p.len() < 2 || p.len() > 3 {
                            bail!("clips.{clip}.envelopes[{k}]: points are [beat, value] or [beat, value, curve]");
                        }
                        if off + p[0] < len + 1e-9 {
                            let mut q = p.clone();
                            q[0] = round4(off + p[0]);
                            pts.push(q);
                        }
                    }
                    if !env.repeat {
                        break;
                    }
                    off += cl;
                }
                let t = Target { scope: "track", name: track.clone(), param: env.param.clone() };
                put(t, format!("clip {clip}"), pts, warn)?;
            }
            for l in &c.lfos {
                let t = Target { scope: "track", name: track.clone(), param: l.param.clone() };
                put(t, format!("clip {clip}"), lfo_points(l, start, len)?, warn)?;
            }
        }
        for a in &sc.automation {
            put(Target::of_auto(a).with_context(|| format!("scenes.{}", e.scene))?, format!("scene {}", e.scene), a.points.clone(), warn)?;
        }
        for l in &sc.lfos {
            put(Target::of_lfo(l).with_context(|| format!("scenes.{}", e.scene))?, format!("scene {}", e.scene), lfo_points(l, 0.0, len)?, warn)?;
        }
        for a in &e.automation {
            put(Target::of_auto(a).with_context(|| where_.clone())?, "the entry".into(), a.points.clone(), warn)?;
        }
        for l in &e.lfos {
            put(Target::of_lfo(l).with_context(|| where_.clone())?, "the entry".into(), lfo_points(l, 0.0, len)?, warn)?;
        }
        per_entry.push(curves);
        let mut play = Map::new();
        for (track, (chain, late)) in &pl {
            if *late > 0 && chain.len() > 1 {
                bail!("{where_}.enter.{track}: a chain cannot enter late yet");
            }
            if *late == 0 && chain.len() == 1 {
                play.insert(track.clone(), json!(chain[0]));
            } else {
                let mut l: Vec<Value> = (0..*late).map(|_| json!("-")).collect();
                l.extend(chain.iter().map(|c| json!(c)));
                play.insert(track.clone(), Value::Array(l));
            }
        }
        let mut sec = Map::new();
        sec.insert("name".into(), json!(e.name.clone().unwrap_or_else(|| e.scene.clone())));
        sec.insert("bars".into(), json!(e.bars));
        sec.insert("play".into(), Value::Object(play));
        sections.push(sec);
    }
    let all: Vec<Target> = {
        let mut v: Vec<Target> = per_entry.iter().flat_map(|c| c.keys().cloned()).collect();
        v.sort();
        v.dedup();
        v
    };
    for (i, curves) in per_entry.iter_mut().enumerate() {
        if s.automation_scope == Scope::Entry {
            for t in &all {
                let starts_at_zero = curves.get(t).map(|(_, p)| p.first().map(|q| q[0] <= 1e-9).unwrap_or(false)).unwrap_or(false);
                if starts_at_zero {
                    continue;
                }
                let b = base(s, t).ok_or_else(|| {
                    anyhow!("arrangement[{i}]: {} is automated elsewhere but has no base value to start this entry from: \
                             give it one (the track's macros or set, its fx settings, its sends), or a point at beat 0 here", t.label())
                })?;
                match curves.get_mut(t) {
                    Some((_, p)) => p.insert(0, vec![0.0, b]),
                    None => {
                        curves.insert(t.clone(), ("reset".into(), vec![vec![0.0, b]]));
                    }
                }
            }
        }
        let auto: Vec<Value> = curves.iter().map(|(t, (_, p))| t.to_json(p)).collect();
        sections[i].insert("automation".into(), Value::Array(auto));
    }
    let mut song = Map::new();
    song.insert("oasynth".into(), json!(1));
    song.insert("name".into(), json!(s.name));
    if let Some(d) = &s.description {
        song.insert("description".into(), json!(d));
    }
    song.insert("bpm".into(), json!(s.bpm));
    if let Some(b) = s.beats_per_bar {
        song.insert("beats_per_bar".into(), json!(b));
    }
    if let Some(w) = s.swing {
        song.insert("swing".into(), json!(w));
    }
    song.insert("tracks".into(), json!(s.tracks));
    if !s.buses.is_empty() {
        song.insert("buses".into(), json!(s.buses));
    }
    if let Some(m) = &s.master {
        song.insert("master".into(), m.clone());
    }
    song.insert("patterns".into(), Value::Object(patterns));
    song.insert("sections".into(), Value::Array(sections.into_iter().map(Value::Object).collect()));
    if !s.automation.is_empty() {
        let mut v = vec![];
        for a in &s.automation {
            v.push(Target::of_auto(a).context("automation")?.to_json(&a.points));
        }
        song.insert("automation".into(), Value::Array(v));
    }
    Ok(Value::Object(song))
}
