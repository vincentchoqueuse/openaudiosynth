//! An oasynth song turned into a session: each pattern a track plays becomes a clip of that track, each section a
//! scene and an entry of the arrangement (rests before a pattern become `enter`). The scope is "song", so the
//! compiled song plays the same notes and curves as the original: the round trip is the compiler's test.

use crate::model::*;
use anyhow::{anyhow, bail, Context, Result};
use indexmap::IndexMap;
use serde_json::Value;

fn auto(a: &Value, where_: &str) -> Result<Auto> {
    serde_json::from_value(a.clone()).with_context(|| where_.to_string())
}

pub fn import(song: &Value) -> Result<Session> {
    let get = |k: &str| song.get(k);
    if get("oasynth").and_then(|v| v.as_u64()) != Some(1) {
        bail!("not an oasynth song (format 1)");
    }
    let patterns = get("patterns").and_then(|p| p.as_object()).cloned().unwrap_or_default();
    let mut clips: IndexMap<String, Clip> = IndexMap::new();
    let mut scenes = IndexMap::new();
    let mut arrangement = vec![];
    // which tracks play each pattern: a pattern shared by tracks gives one clip per track
    let mut users: IndexMap<String, Vec<String>> = IndexMap::new();
    let sections = get("sections").and_then(|s| s.as_array()).ok_or_else(|| anyhow!("no sections"))?;
    for s in sections {
        for (t, p) in s.get("play").and_then(|p| p.as_object()).into_iter().flatten() {
            let list: Vec<&str> = match p {
                Value::String(x) => vec![x.as_str()],
                Value::Array(a) => a.iter().filter_map(|x| x.as_str()).collect(),
                _ => vec![],
            };
            for q in list.into_iter().filter(|q| *q != "-") {
                let u = users.entry(q.to_string()).or_default();
                if !u.contains(t) {
                    u.push(t.clone());
                }
            }
        }
    }
    let clip_name = |p: &str, t: &str| if users[p].len() > 1 { format!("{p}@{t}") } else { p.to_string() };
    for (p, ts) in &users {
        let spec = patterns.get(p).ok_or_else(|| anyhow!("no pattern named {p:?}"))?;
        for t in ts {
            let mut m = spec.as_object().cloned().unwrap_or_default();
            if let Some(n) = m.remove("notes") {
                m.insert("phrase".into(), n);
            }
            m.insert("track".into(), Value::String(t.clone()));
            let c: Clip = serde_json::from_value(Value::Object(m)).with_context(|| format!("patterns.{p}"))?;
            clips.insert(clip_name(p, t), c);
        }
    }
    let bpb = get("beats_per_bar").and_then(|v| v.as_f64()).unwrap_or(4.0);
    for (i, s) in sections.iter().enumerate() {
        let name = s.get("name").and_then(|n| n.as_str()).map(String::from).unwrap_or(format!("section {}", i + 1));
        let mut scene = Scene { clips: IndexMap::new(), automation: vec![], lfos: vec![] };
        let mut enter = IndexMap::new();
        for (t, p) in s.get("play").and_then(|p| p.as_object()).into_iter().flatten() {
            let list: Vec<&str> = match p {
                Value::String(x) => vec![x.as_str()],
                Value::Array(a) => a.iter().filter_map(|x| x.as_str()).collect(),
                _ => vec![],
            };
            let rests = list.iter().take_while(|q| **q == "-").count();
            let rest: Vec<String> = list[rests..].iter().map(|q| clip_name(q, t)).collect();
            if rest.is_empty() || rest.iter().any(|q| q == "-") || (rests > 0 && rest.len() > 1) {
                bail!("sections[{i}].play.{t}: {list:?} has no clip form yet: rests (a late entry), then one clip; or a chain without rests");
            }
            scene.clips.insert(t.clone(), if rest.len() == 1 { Chain::One(rest[0].clone()) } else { Chain::Many(rest) });
            if rests > 0 {
                if (bpb - 4.0).abs() > 1e-9 {
                    bail!("sections[{i}].play.{t}: rests are bars; only 4 beats a bar is imported");
                }
                enter.insert(t.clone(), rests as u32);
            }
        }
        let mut sname = name.clone();
        let mut k = 2;
        while scenes.contains_key(&sname) {
            sname = format!("{name} {k}");
            k += 1;
        }
        let autos = s.get("automation").and_then(|a| a.as_array()).cloned().unwrap_or_default();
        let automation = autos.iter().enumerate().map(|(k, a)| auto(a, &format!("sections[{i}].automation[{k}]"))).collect::<Result<_>>()?;
        scenes.insert(sname.clone(), scene);
        arrangement.push(Entry {
            scene: sname.clone(), name: if sname != name { Some(name) } else { None },
            bars: s.get("bars").and_then(|b| b.as_f64()).ok_or_else(|| anyhow!("sections[{i}].bars"))?,
            enter, clips: IndexMap::new(), without: vec![], automation, lfos: vec![],
        });
    }
    let obj = |k: &str| get(k).and_then(|v| v.as_object()).map(|m| m.iter().map(|(a, b)| (a.clone(), b.clone())).collect()).unwrap_or_default();
    let autos = get("automation").and_then(|a| a.as_array()).cloned().unwrap_or_default();
    Ok(Session {
        oasession: VERSION,
        name: get("name").and_then(|v| v.as_str()).unwrap_or("session").into(),
        description: get("description").and_then(|v| v.as_str()).map(String::from),
        bpm: get("bpm").and_then(|v| v.as_f64()).unwrap_or(120.0),
        beats_per_bar: get("beats_per_bar").and_then(|v| v.as_f64()),
        swing: get("swing").and_then(|v| v.as_f64()),
        automation_scope: Scope::Song,
        harmony: IndexMap::new(),
        tracks: obj("tracks"),
        buses: obj("buses"),
        master: get("master").cloned(),
        clips,
        scenes,
        arrangement,
        automation: autos.iter().enumerate().map(|(k, a)| auto(a, &format!("automation[{k}]"))).collect::<Result<_>>()?,
    })
}
