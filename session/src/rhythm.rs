//! Rhythms and the notes a progression gives on them: Euclidean rhythms (evenly spread, as in Toussaint, "The
//! Euclidean algorithm generates traditional musical rhythms", 2005), one strike every N restarting with a cycle,
//! and each chord change moved to the last strike before its beat (the early changes of progressive house).

use crate::model::{Change, FromHarmony, Progression, Rhythm};
use anyhow::{bail, Result};

/// Steps of a rhythm within its cycle, sorted.
pub fn steps(r: &Rhythm) -> Result<Vec<u32>> {
    let n = r.cycle;
    if n == 0 {
        bail!("a rhythm's cycle is at least one sixteenth");
    }
    let forms = r.every.is_some() as u8 + r.euclid.is_some() as u8 + r.steps.is_some() as u8;
    if forms != 1 {
        bail!("a rhythm has exactly one of \"every\", \"euclid\" or \"steps\"");
    }
    let base: Vec<u32> = if let Some(e) = r.every {
        if e == 0 {
            bail!("\"every\" is at least 1");
        }
        (0..n).step_by(e as usize).collect()
    } else if let Some(k) = r.euclid {
        if k == 0 || k > n {
            bail!("\"euclid\" is 1 .. cycle ({n})");
        }
        (0..n).filter(|i| (i * k) % n < k).collect()
    } else {
        let s = r.steps.clone().unwrap();
        if s.is_empty() || s.iter().any(|&x| x >= n) {
            bail!("\"steps\" are sixteenths inside the cycle, 0 .. {}", n - 1);
        }
        s
    };
    let mut out: Vec<u32> = base.iter().map(|s| (s + r.rotate) % n).collect();
    out.sort_unstable();
    out.dedup();
    Ok(out)
}

fn round4(x: f64) -> f64 {
    (x * 10000.0).round() / 10000.0
}

/// Beats of every strike of a rhythm over `length` beats.
pub fn strikes(r: &Rhythm, length: f64) -> Result<Vec<f64>> {
    let st = steps(r)?;
    let mut out = vec![];
    let cycles = (length * 4.0 / r.cycle as f64).ceil() as u32 + 1;
    for c in 0..cycles {
        for s in &st {
            let t = (c * r.cycle + s) as f64 / 4.0;
            if t < length - 1e-9 {
                out.push(round4(t));
            }
        }
    }
    out.sort_by(|a, b| a.partial_cmp(b).unwrap());
    out.dedup();
    Ok(out)
}

/// The changes of a progression, each moved to the last strike before its beat (no more than `early` beats
/// before; on its beat when there is none), over a clip of `length` beats that loops the progression.
pub fn place<'a>(p: &'a Progression, length: f64, ts: &[f64], early: f64) -> Vec<(f64, &'a Change)> {
    let mut out = vec![];
    let reps = (length / p.length).ceil().max(1.0) as usize;
    for k in 0..reps {
        for c in &p.changes {
            let n = c.at + k as f64 * p.length;
            if n >= length - 1e-9 {
                continue;
            }
            let before = ts
                .iter()
                .map(|t| t - length)
                .chain(ts.iter().copied())
                .filter(|&t| t >= n - early - 1e-9 && t < n - 1e-9)
                .fold(None, |_, t| Some(t));
            let at = before.unwrap_or(n);
            out.push((round4(at.rem_euclid(length)), c));
        }
    }
    out.sort_by(|a, b| a.0.partial_cmp(&b.0).unwrap());
    out
}

fn at<'a>(ch: &[(f64, &'a Change)], t: f64) -> &'a Change {
    let mut cur = ch.last().unwrap().1;
    for (s, c) in ch {
        if *s <= t + 1e-9 {
            cur = c;
        }
    }
    cur
}

/// A note name moved by octaves ("Ab3", 1 -> "Ab4"); MIDI numbers are moved by 12.
pub fn shift(note: &str, octaves: i32) -> Result<String> {
    if octaves == 0 {
        return Ok(note.to_string());
    }
    if let Ok(n) = note.parse::<i32>() {
        return Ok((n + 12 * octaves).to_string());
    }
    let split = note.find(|c: char| c.is_ascii_digit() || c == '-').ok_or_else(|| anyhow::anyhow!("{note:?} is not a note name"))?;
    let (name, oct) = note.split_at(split);
    let o: i32 = oct.parse().map_err(|_| anyhow::anyhow!("{note:?} is not a note name"))?;
    Ok(format!("{name}{}", o + octaves))
}

pub type Event = (String, f64, f64, u8);

/// The chords struck on the rhythm.
pub fn chords(h: &FromHarmony, p: &Progression, length: f64) -> Result<Vec<Event>> {
    let r = h.rhythm.as_ref().ok_or_else(|| anyhow::anyhow!("chords need a \"rhythm\""))?;
    let ts = strikes(r, length)?;
    let first = steps(r)?[0];
    let ch = place(p, length, &ts, h.early);
    let starts: Vec<f64> = ch.iter().map(|c| c.0).collect();
    let mut ev = vec![];
    for (i, &t) in ts.iter().enumerate() {
        let next = ts.get(i + 1).copied().unwrap_or(length);
        let v = if starts.iter().any(|s| (s - t).abs() < 1e-9) {
            h.velocity[0]
        } else if (t * 4.0).round() as u32 % r.cycle == first {
            h.velocity[1]
        } else {
            h.velocity[2]
        };
        for n in &at(&ch, t).chord {
            ev.push((shift(n, h.octave)?, t, round4(h.note_length.min(next - t - 0.05)), v));
        }
    }
    Ok(ev)
}

/// The bass: held from change to change, or struck on its own rhythm plus each change; it changes on the
/// chords' strike (`follow`).
pub fn bass(h: &FromHarmony, p: &Progression, length: f64) -> Result<Vec<Event>> {
    let follow = match &h.follow {
        Some(f) => strikes(f, length)?,
        None => vec![],
    };
    let ch = place(p, length, &follow, if h.follow.is_some() { h.early } else { 0.0 });
    let changes: Vec<f64> = ch.iter().map(|c| c.0).collect();
    let mut ev = vec![];
    match &h.rhythm {
        None => {
            let mut list: Vec<(f64, &Change)> = ch.clone();
            if list[0].0 > 0.0 {
                list.insert(0, (0.0, ch.last().unwrap().1));
            }
            for (i, (s, c)) in list.iter().enumerate() {
                let e = list.get(i + 1).map(|x| x.0).unwrap_or(length);
                ev.push((shift(&c.bass, h.octave)?, *s, round4(e - s - 0.05), h.velocity[1]));
            }
        }
        Some(r) => {
            let own = strikes(r, length)?;
            let mut ts: Vec<f64> = own.iter().chain(changes.iter()).copied().collect();
            ts.sort_by(|a, b| a.partial_cmp(b).unwrap());
            ts.dedup_by(|a, b| (*a - *b).abs() < 1e-9);
            let is_change = |t: f64| changes.iter().any(|c| (c - t).abs() < 1e-9);
            let ts: Vec<f64> = ts.into_iter().filter(|&t| is_change(t) || !changes.iter().any(|c| t - c > 0.0 && t - c < 0.25)).collect();
            for (i, &t) in ts.iter().enumerate() {
                let next = ts.get(i + 1).copied().unwrap_or(length);
                let v = if is_change(t) { h.velocity[0] } else { h.velocity[2] };
                ev.push((shift(&at(&ch, t).bass, h.octave)?, t, round4(h.note_length.min(next - t - 0.03)), v));
            }
        }
    }
    Ok(ev)
}

/// A line walking the chord's tones in `order` on the rhythm, the walk restarting with the cycle.
pub fn line(h: &FromHarmony, p: &Progression, length: f64) -> Result<Vec<Event>> {
    let r = h.rhythm.as_ref().ok_or_else(|| anyhow::anyhow!("a line needs a \"rhythm\""))?;
    let order = h.order.clone().unwrap_or_else(|| vec![2, 1, 2, 0]);
    if order.is_empty() {
        bail!("a line's \"order\" is not empty");
    }
    let st = steps(r)?;
    let ts = strikes(r, length)?;
    let ch = place(p, length, &ts, h.early);
    let mut ev = vec![];
    for &t in &ts {
        let k = st.iter().position(|&s| s == (t * 4.0).round() as u32 % r.cycle).unwrap_or(0);
        let v = &at(&ch, t).chord;
        let note = &v[order[k % order.len()] % v.len()];
        ev.push((shift(note, h.octave)?, t, h.note_length, if k == 0 { h.velocity[1] } else { h.velocity[2] }));
    }
    Ok(ev)
}

#[cfg(test)]
mod tests {
    use super::*;
    fn r(every: Option<u32>, euclid: Option<u32>, cycle: u32, rotate: u32) -> Rhythm {
        Rhythm { every, euclid, steps: None, cycle, rotate }
    }
    #[test]
    fn euclid_and_every() {
        assert_eq!(steps(&r(None, Some(5), 16, 0)).unwrap(), vec![0, 4, 7, 10, 13]);
        assert_eq!(steps(&r(None, Some(7), 16, 0)).unwrap(), vec![0, 3, 5, 7, 10, 12, 14]);
        assert_eq!(steps(&r(None, Some(5), 16, 2)).unwrap(), vec![2, 6, 9, 12, 15]);
        assert_eq!(steps(&r(Some(3), None, 16, 0)).unwrap(), vec![0, 3, 6, 9, 12, 15]);
        assert_eq!(steps(&r(Some(3), None, 32, 0)).unwrap().len(), 11);
        assert!(steps(&r(Some(3), Some(5), 16, 0)).is_err());
    }
    #[test]
    fn shift_names() {
        assert_eq!(shift("Ab3", 1).unwrap(), "Ab4");
        assert_eq!(shift("C#-1", 2).unwrap(), "C#1");
        assert_eq!(shift("60", -1).unwrap(), "48");
    }
}
