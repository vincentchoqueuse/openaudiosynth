//! oasession: compose by clips and scenes. Reads a session (format 0, see src/model.rs), checks it, compiles it
//! into an oasynth song, and hands the song to `oasynth` to render, validate and measure.
//! Usage: oasession check|compile|render|import|schema (see USAGE).

use oasession::{compile, import, model};

use anyhow::{bail, Context, Result};
use std::path::{Path, PathBuf};
use std::process::Command;

const USAGE: &str = "oasession: compose by clips and scenes, compiled into an oasynth song.

  oasession check SESSION.json            check it; print the warnings
  oasession compile SESSION.json [-o OUT] write the oasynth song (OUT, or SESSION.song.json)
  oasession render SESSION.json [ARGS]    compile, then `oasynth render` the song with ARGS
  oasession import SONG.json [-o OUT]    an oasynth song as a session (scenes from its sections)
  oasession schema                        the session format as a JSON Schema (its documentation)
";

fn load(path: &Path) -> Result<model::Session> {
    let text = std::fs::read_to_string(path).with_context(|| format!("{}: cannot read", path.display()))?;
    serde_json::from_str(&text).with_context(|| format!("{}: not a session", path.display()))
}

fn song_path(session: &Path, out: Option<PathBuf>) -> PathBuf {
    out.unwrap_or_else(|| {
        let stem = session.file_stem().and_then(|s| s.to_str()).unwrap_or("session");
        session.with_file_name(format!("{stem}.song.json"))
    })
}

fn oasynth() -> PathBuf {
    if let Ok(p) = std::env::var("OASYNTH") {
        return p.into();
    }
    let here = PathBuf::from(env!("CARGO_MANIFEST_DIR")).join("../.venv/bin/oasynth");
    if here.is_file() { here } else { "oasynth".into() }
}

fn run() -> Result<()> {
    let args: Vec<String> = std::env::args().skip(1).collect();
    let Some(cmd) = args.first() else {
        print!("{USAGE}");
        return Ok(());
    };
    match cmd.as_str() {
        "schema" => {
            let schema = schemars::schema_for!(model::Session);
            println!("{}", serde_json::to_string_pretty(&schema)?);
        }
        "check" | "compile" | "render" => {
            let file = PathBuf::from(args.get(1).context("a session file is expected")?);
            let s = load(&file)?;
            let mut warn = vec![];
            let song = compile::compile(&s, &mut warn)?;
            for w in &warn {
                eprintln!("warning: {w}");
            }
            if cmd == "check" {
                let bars: f64 = s.arrangement.iter().map(|e| e.bars).sum();
                println!("{}: {} clips, {} scenes, {} entries, {bars} bars, {} warnings: ok",
                         s.name, s.clips.len(), s.scenes.len(), s.arrangement.len(), warn.len());
                return Ok(());
            }
            let mut out = None;
            let mut rest = vec![];
            let mut it = args[2..].iter();
            while let Some(a) = it.next() {
                if a == "-o" && cmd == "compile" {
                    out = Some(PathBuf::from(it.next().context("-o needs a file")?));
                } else {
                    rest.push(a.clone());
                }
            }
            let path = song_path(&file, out);
            std::fs::write(&path, serde_json::to_string_pretty(&song)? + "\n")?;
            if cmd == "compile" {
                println!("{}", path.display());
                return Ok(());
            }
            let status = Command::new(oasynth()).arg("render").arg(&path).args(&rest).status()
                .context("cannot run oasynth (set OASYNTH to its path)")?;
            if !status.success() {
                bail!("oasynth render failed");
            }
        }
        "import" => {
            let file = PathBuf::from(args.get(1).context("an oasynth song is expected")?);
            let text = std::fs::read_to_string(&file).with_context(|| format!("{}: cannot read", file.display()))?;
            let s = import::import(&serde_json::from_str(&text)?)?;
            let text = serde_json::to_string_pretty(&s)? + "\n";
            match (args.get(2).map(String::as_str), args.get(3)) {
                (Some("-o"), Some(out)) => std::fs::write(out, text)?,
                _ => print!("{text}"),
            }
        }
        "-h" | "--help" | "help" => print!("{USAGE}"),
        other => bail!("unknown command {other:?}\n{USAGE}"),
    }
    Ok(())
}

fn main() {
    if let Err(e) = run() {
        eprintln!("error: {e:#}");
        std::process::exit(1);
    }
}
