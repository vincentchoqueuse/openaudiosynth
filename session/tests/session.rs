//! The session format against its promises: the round trip of an oasynth song (same notes, same curves), the
//! entry scope (no curve leaks into the next entry), LFOs, early chord changes, and precise errors.

use oasession::{compile::compile, import::import, model::Session};
use serde_json::{json, Value};

fn close(a: &Value, b: &Value) -> bool {
    match (a, b) {
        (Value::Number(x), Value::Number(y)) => (x.as_f64().unwrap() - y.as_f64().unwrap()).abs() < 1e-9,
        (Value::Array(x), Value::Array(y)) => x.len() == y.len() && x.iter().zip(y).all(|(p, q)| close(p, q)),
        (Value::Object(x), Value::Object(y)) => x.len() == y.len() && x.iter().all(|(k, v)| y.get(k).is_some_and(|w| close(v, w))),
        _ => a == b,
    }
}

fn session(v: Value) -> Session {
    serde_json::from_value(v).expect("a valid session")
}

fn base() -> Value {
    json!({
        "oasession": 0, "name": "t", "bpm": 120,
        "tracks": {"keys": {"patch": "va_warm_pad", "macros": {"Brightness": 0.5}, "fx": [{"delay": {"mix": 0.2}}]},
                   "bass": {"patch": "mono_warm_sub_bass"}},
        "harmony": {"two": {"length": 8, "changes": [
            {"at": 0, "chord": ["A3", "C4", "E4"], "bass": "A1"},
            {"at": 4, "chord": ["G3", "B3", "D4"], "bass": "G1"}]}},
        "clips": {
            "stabs": {"track": "keys", "length": 8, "chords": {"harmony": "two", "rhythm": {"every": 3, "cycle": 16}}},
            "low": {"track": "bass", "length": 8, "bass": {"harmony": "two", "follow": {"every": 3, "cycle": 16}}},
            "swell": {"track": "keys", "length": 8, "chords": {"harmony": "two", "rhythm": {"every": 3, "cycle": 16}},
                      "envelopes": [{"param": "Brightness", "points": [[0, 0.2], [8, 0.8]]}]}},
        "scenes": {"a": {"clips": {"keys": "stabs", "bass": "low"}},
                   "b": {"clips": {"keys": "swell", "bass": "low"},
                         "lfos": [{"track": "keys", "param": "delay.mix", "shape": "triangle", "period": 4, "low": 0.1, "high": 0.5}]}},
        "arrangement": [{"scene": "a", "bars": 2}, {"scene": "b", "bars": 2}, {"scene": "a", "bars": 2}]
    })
}

#[test]
fn round_trip_of_the_example_song() {
    let path = concat!(env!("CARGO_MANIFEST_DIR"), "/../oasynth/examples/first_light.json");
    let song: Value = serde_json::from_str(&std::fs::read_to_string(path).unwrap()).unwrap();
    let mut warn = vec![];
    let back = compile(&import(&song).unwrap(), &mut warn).unwrap();
    for k in ["tracks", "buses", "master", "bpm"] {
        assert!(close(&song[k], &back[k]), "{k} differs");
    }
    for (a, b) in song["sections"].as_array().unwrap().iter().zip(back["sections"].as_array().unwrap()) {
        assert!(close(&a["play"], &b["play"]), "play differs in {}", a["name"]);
        assert_eq!(a["bars"].as_f64(), b["bars"].as_f64());
    }
    for (name, p) in back["patterns"].as_object().unwrap() {
        let orig = &song["patterns"][name];
        let mut o = orig.clone();
        if let Some(n) = o.as_object_mut().unwrap().remove("notes") {
            o["notes"] = n;
        }
        assert!(close(&o, p), "pattern {name} differs");
    }
}

#[test]
fn early_changes_and_chords_on_threes() {
    let mut warn = vec![];
    let song = compile(&session(base()), &mut warn).unwrap();
    let ev = song["patterns"]["stabs"]["events"].as_array().unwrap();
    // every 3 over 16: 0 .75 1.5 2.25 3 3.75 | 4 4.75 ...; the G chord (beat 4) is due at 4, struck at 3.75
    let g: Vec<f64> = ev.iter().filter(|e| e[0] == "G3").map(|e| e[1].as_f64().unwrap()).collect();
    assert_eq!(g[0], 3.75);
    let a_last = ev.iter().filter(|e| e[0] == "A3").map(|e| e[1].as_f64().unwrap()).fold(0.0, f64::max);
    assert_eq!(a_last, 7.75, "the loop's A chord comes early too, before the wrap");
    let bass = song["patterns"]["low"]["events"].as_array().unwrap();
    assert_eq!(bass.iter().find(|e| e[0] == "G1").unwrap()[1].as_f64(), Some(3.75), "the bass changes with the chords");
}

#[test]
fn entry_scope_resets_what_another_entry_moved() {
    let mut warn = vec![];
    let song = compile(&session(base()), &mut warn).unwrap();
    let secs = song["sections"].as_array().unwrap();
    let curve = |i: usize, p: &str| secs[i]["automation"].as_array().unwrap().iter().find(|a| a["param"] == p).cloned();
    // the first and last entries play no envelope, yet start from the track's own values
    for i in [0, 2] {
        assert!(close(&curve(i, "Brightness").unwrap()["points"], &json!([[0, 0.5]])));
        assert!(close(&curve(i, "delay.mix").unwrap()["points"], &json!([[0, 0.2]])));
    }
    let lfo = curve(1, "delay.mix").unwrap();
    let pts = lfo["points"].as_array().unwrap();
    assert!(close(&pts[0], &json!([0, 0.1])) && close(&pts[8], &json!([2, 0.5])), "triangle: low at 0, high at half");
    assert!(close(&curve(1, "Brightness").unwrap()["points"], &json!([[0, 0.2], [8, 0.8]])));
}

#[test]
fn precise_errors() {
    let mut s = base();
    s["clips"]["stabs"]["lenght"] = json!(8);
    let e = serde_json::from_value::<Session>(s).unwrap_err().to_string();
    assert!(e.contains("lenght"), "{e}");

    let mut s = base();
    s["scenes"]["a"]["clips"]["bass"] = json!("stabs");
    let e = compile(&session(s), &mut vec![]).unwrap_err().to_string();
    assert!(e.contains("belongs to track \"keys\""), "{e}");

    let mut s = base();
    s["arrangement"][1]["automation"] = json!([{"track": "keys", "param": "delay.mix", "points": [[0, 0.3]]}]);
    let e = compile(&session(s), &mut vec![]).unwrap_err().to_string();
    assert!(e.contains("moved by both"), "{e}");

    let mut s = base();
    s["scenes"]["b"]["lfos"][0]["param"] = json!("lfo_rate");
    let e = compile(&session(s), &mut vec![]).unwrap_err().to_string();
    assert!(e.contains("no base value"), "{e}");
}
