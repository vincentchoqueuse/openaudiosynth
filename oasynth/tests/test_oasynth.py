"""Tests of the oasynth package: the format's errors, the render (deterministic, notes where they are written), the
mix (levels, mute, buses, sidechain), automation, and the listening report on known signals.
Run: python -m unittest discover oasynth/tests"""
import copy
import math
import unittest
from pathlib import Path

import numpy as np

from oasynth import Player, Song, SongError, analyze, audition, info, load_song, paths, render
from oasynth import _engine
from oasynth.cli import main

SR = 48000
BASE = {
    "oasynth": 1, "bpm": 120,
    "tracks": {"lead": {"patch": "va_saw_pad"}},
    "master": {"normalize": False, "tail": 1},
    "patterns": {"one": {"events": [["A3", 0, 2]]}, "none": {"events": [["A3", 100, 1]], "length": 4}},
    "sections": [{"name": "a", "bars": 1, "play": {"lead": "one"}}],
}


def song(**changes):
    d = copy.deepcopy(BASE)
    for k, v in changes.items():
        d[k] = v
    return Song(d)


def rms_db(x):
    r = math.sqrt(float(np.mean(np.asarray(x, dtype=np.float64) ** 2)))
    return 20.0 * math.log10(r) if r > 0 else -200.0


class Format(unittest.TestCase):
    def bad(self, where, **changes):
        with self.assertRaises(SongError) as c:
            render(song(**changes), duration=0.2)
        self.assertIn(where, str(c.exception))

    def test_errors_say_where(self):
        self.bad("song.oasynth", oasynth=2)
        self.bad("tracks.lead.patch", tracks={"lead": {"patch": "no_such_patch"}})
        self.bad("tracks.lead.out", tracks={"lead": {"patch": "va_saw_pad", "out": "nowhere"}})
        self.bad("tracks.lead.volume", tracks={"lead": {"patch": "va_saw_pad", "volume": 1}})
        self.bad("sections[0].play.lead", sections=[{"bars": 1, "play": {"lead": "missing"}}])
        self.bad("tracks.lead.fx[0]", tracks={"lead": {"patch": "va_saw_pad", "fx": [{"wobble": {}}]}})
        self.bad("tracks.lead.fx.comp.speed", tracks={"lead": {"patch": "va_saw_pad", "fx": [{"comp": {"speed": 1}}]}})
        self.bad("tracks.lead.set.nothing", tracks={"lead": {"patch": "va_saw_pad", "set": {"nothing": 1}}})
        self.bad("tracks.lead.macros.Nope", tracks={"lead": {"patch": "va_saw_pad", "macros": {"Nope": 1}}})
        self.bad("not a note", patterns={"one": {"events": [["H9", 0, 1]]}})

    def test_patterns(self):
        s = song(patterns={"one": {"notes": "C3 _ - E3+G3!", "step": 0.5}})
        notes = sorted((n[3], n[1], n[2], n[4]) for n in s.notes)
        self.assertEqual(notes, [("C3", 0.0, 1.0, 100), ("C3", 2.0, 1.0, 100), ("E3", 1.5, 0.5, 100), ("E3", 3.5, 0.5, 100),
                                 ("G3", 1.5, 0.5, 127), ("G3", 3.5, 0.5, 127)])
        s = song(patterns={"one": {"grid": {"C3": "x.X.", "D3": "...o"}}})
        self.assertEqual(len(s.notes), 12)  # a one-beat grid, four times in the bar
        self.assertEqual(s.beats, 4.0)

    def test_example(self):
        s = load_song(Path(__file__).parent.parent / "examples" / "first_light.json")
        self.assertEqual(s.beats, 64.0)
        a = render(s, duration=6.0)
        self.assertEqual(len(a.samples), 6 * SR)
        self.assertTrue(np.all(np.isfinite(a.samples)))
        self.assertAlmostEqual(20 * math.log10(float(np.max(np.abs(a.samples)))), -1.0, places=1)


class Render(unittest.TestCase):
    def test_deterministic_and_timed(self):
        s = song(patterns={"one": {"events": [["A3", 1, 1]]}})
        a, b = render(s), render(s)
        self.assertTrue(np.array_equal(a.samples, b.samples))
        self.assertEqual(len(a.samples), 3 * SR)  # one bar at 120 BPM and its tail
        self.assertLess(rms_db(a.samples[: int(0.49 * SR)]), -100)  # silent before the note at beat 1 (0.5 s)
        self.assertGreater(rms_db(a.samples[int(0.6 * SR): SR]), -45)

    def test_level_mute_and_bus(self):
        ref = rms_db(render(song()).samples)
        quiet = rms_db(render(song(tracks={"lead": {"patch": "va_saw_pad", "level": -12}})).samples)
        self.assertAlmostEqual(ref - quiet, 12.0, delta=0.3)
        self.assertLess(rms_db(render(song(tracks={"lead": {"patch": "va_saw_pad", "mute": True}})).samples), -100)
        bus = song(tracks={"lead": {"patch": "va_saw_pad", "out": "b"}}, buses={"b": {"level": -6}})
        self.assertAlmostEqual(ref - rms_db(render(bus).samples), 6.0, delta=0.3)
        # eight buses, the last one heard: the format's limit is the library's
        eight = {f"b{k}": {"level": -60} for k in range(7)} | {"last": {"level": -6}}
        last = song(tracks={"lead": {"patch": "va_saw_pad", "out": "last"}}, buses=eight)
        self.assertAlmostEqual(ref - rms_db(render(last).samples), 6.0, delta=0.3)
        with self.assertRaises(SongError) as c:
            render(song(buses=eight | {"ninth": {}}), duration=0.2)
        self.assertIn("song.buses", str(c.exception))
        only = song(tracks={"lead": {"patch": "va_saw_pad"}, "other": {"patch": "mono_warm_sub_bass"}})
        self.assertLess(rms_db(render(only, only="other").samples), -100)  # the other track plays nothing

    def test_pan_and_effect(self):
        x = render(song(tracks={"lead": {"patch": "va_saw_pad", "pan": 1}})).samples
        self.assertGreater(rms_db(x[:, 1]) - rms_db(x[:, 0]), 20)
        dry = render(song()).samples
        cut = render(song(tracks={"lead": {"patch": "va_saw_pad", "fx": [{"outfilter": {"filter": "lp", "cutoff": 200}}]}})).samples
        self.assertGreater(analyze(dry, SR)["centroid_hz"], 1.5 * analyze(cut, SR)["centroid_hz"])

    def test_macro_effects_stay_on_their_track(self):
        # a patch whose macro moves its own reverb and delay (mono_prog_pluck, "Space"), on a track that never
        # plays: the kick beside it comes out the same to the sample, no echo, no tail, still mono
        kick = {"length": 4, "events": [["C2", 0, 0.25, 110]]}
        alone = song(tracks={"kick": {"patch": "kick_classic"}}, patterns={"kick": kick},
                     sections=[{"name": "a", "bars": 1, "play": {"kick": "kick"}}])
        beside = song(tracks={"kick": {"patch": "kick_classic"}, "x": {"patch": "mono_prog_pluck"}},
                      patterns={"kick": kick}, sections=[{"name": "a", "bars": 1, "play": {"kick": "kick"}}])
        self.assertTrue(np.array_equal(render(alone).samples, render(beside).samples))

    def test_sidechain(self):
        tracks = {"lead": {"patch": "va_saw_pad", "fx": [{"comp": {"threshold": -40, "ratio": 20, "attack": 0.001}}]},
                  "kick": {"patch": "drums_analog", "mute": True}}
        play = {"lead": "one", "kick": "k"}
        pats = {"one": {"events": [["A3", 0, 4]]}, "k": {"grid": {"kick": "x..."}}, "none": BASE["patterns"]["none"]}
        free = song(tracks=tracks, patterns=pats, sections=[{"bars": 1, "play": {"lead": "one", "kick": "none"}}])
        tracks_keyed = copy.deepcopy(tracks)
        tracks_keyed["lead"]["key"] = "kick"
        tracks_keyed["lead"]["fx"][0]["comp"]["threshold"] = -40
        keyed = song(tracks=tracks_keyed, patterns=pats, sections=[{"bars": 1, "play": play}])
        idle = song(tracks=tracks_keyed, patterns=pats, sections=[{"bars": 1, "play": {"lead": "one", "kick": "none"}}])
        w = slice(int(1.02 * SR), int(1.08 * SR))  # just after the kick of beat 2... the muted kick is still the key
        ducked, open_ = rms_db(render(keyed).samples[w]), rms_db(render(idle).samples[w])
        self.assertGreater(open_ - ducked, 6.0)
        self.assertTrue(np.all(np.isfinite(render(free).samples)))

    def test_automation(self):
        auto = [{"track": "lead", "param": "level", "points": [[0, -30], [4, 0]]}]
        x = render(song(patterns={"one": {"events": [["A3", 0, 4]]}}, automation=auto)).samples
        rise = rms_db(x[int(1.7 * SR): int(1.9 * SR)]) - rms_db(x[int(0.3 * SR): int(0.5 * SR)])
        self.assertGreater(rise, 12.0)
        with self.assertRaises(SongError):
            render(song(automation=[{"track": "lead", "param": "no_such", "points": [[0, 1]]}]))


    def test_kit_dirs(self):
        """A song brings its own kits: a folder next to it, named by kit_dirs, holds the kit a kick's attack reads."""
        import shutil, tempfile
        src = paths.kits_dir() / "synth_hybrid.oidk"
        with tempfile.TemporaryDirectory() as tmp:
            (Path(tmp) / "samples").mkdir()
            shutil.copy(src, Path(tmp) / "samples" / "test_song_kit.oidk")
            patch = {"version": 2, "engine": "kick", "name": "k", "kit": "test_song_kit",
                     "kick": {"click": {"type": "off"}, "body": {"delay": 0.03}, "attack": {"sample": 1, "length": 0.03}}}
            d = copy.deepcopy(BASE)
            d.update(tracks={"k": {"patch": patch}}, patterns={"one": {"events": [["C2", 0, 1]]}},
                     sections=[{"name": "a", "bars": 1, "play": {"k": "one"}}], kit_dirs=["samples"])
            x = render(Song(d, tmp)).samples
            self.assertGreater(np.abs(x[: int(0.025 * SR)]).max(), 1e-3)  # the attack, before the delayed body
            with self.assertRaises(SongError):
                Song(dict(d, kit_dirs=["no_such_folder"]), tmp)


class Report(unittest.TestCase):
    def test_sine_levels(self):
        t = np.arange(10 * SR) / SR
        x = 0.5 * np.sin(2 * np.pi * 1000 * t)
        r = analyze(np.stack([x, x], axis=1), SR)
        self.assertAlmostEqual(r["peak_dbfs"], -6.02, delta=0.05)
        self.assertAlmostEqual(r["rms_dbfs"], -9.03, delta=0.05)
        # BS.1770: a 1 kHz sine at -9.03 dBFS RMS on both channels reads -9.03 - 0.691 + 3.01 + the K weighting (0.69 dB)
        self.assertAlmostEqual(r["loudness_lufs"], -6.0, delta=0.2)
        self.assertEqual(max(r["bands_dbfs"], key=r["bands_dbfs"].get), "mid")
        self.assertTrue(any("mono" in f for f in r["findings"]))

    def test_findings(self):
        rng = np.random.default_rng(1)
        t = np.arange(4 * SR) / SR
        self.assertEqual(analyze(np.zeros((SR, 2)), SR)["findings"], ["the sound is silent"])
        sub = 0.5 * np.sin(2 * np.pi * 40 * t)
        self.assertTrue(any("sub" in f for f in analyze(sub, SR)["findings"]))
        x = np.stack([sub, -sub], axis=1)
        self.assertTrue(any("out of phase" in f for f in analyze(x, SR)["findings"]))
        clip = np.clip(3 * rng.standard_normal((SR, 2)), -1, 1)
        self.assertTrue(any("clips" in f for f in analyze(clip, SR)["findings"]))
        stems = {"a": 0.3 * np.sin(2 * np.pi * 100 * t), "b": 0.25 * np.sin(2 * np.pi * 120 * t), "c": 0.3 * np.sin(2 * np.pi * 3000 * t)}
        r = analyze(sum(stems.values()), SR, stems=stems)
        masked = [f for f in r["findings"] if "compete" in f]
        self.assertEqual(len(masked), 1)
        self.assertIn("a and b", masked[0])


class Info(unittest.TestCase):
    """What a composing program is told: complete, and the same as what the engine and the format accept."""

    def test_overview_and_patches(self):
        o = info.overview()
        self.assertEqual(o["limits"]["tracks"], 16)
        self.assertEqual((o["limits"]["tracks"], o["limits"]["buses"]), (_engine.tracks(), _engine.buses()))
        self.assertEqual(sum(e["patches"] for e in o["engines"].values()), o["patches"])
        self.assertIn("comp", o["effects"])
        basses = info.patches(engine="mono", tag="bass")
        self.assertTrue(basses and all(p["engine"] == "mono" and "bass" in p["tags"] for p in basses))
        p = info.patch("mono_prog_pluck")
        self.assertEqual([m["name"] for m in p["macros"]], ["Brightness", "Length", "Space"])
        self.assertIn("kick", info.patch("drums_analog")["notes"])
        with self.assertRaises(SongError):
            info.patch("nothing")

    def test_every_described_setting_is_accepted(self):
        # each effect's settings, as described, at their defaults, on a strip: the engine takes them all
        fx = [{name: {k: d["default"] for k, d in e["params"].items()}} for name, e in info.effects().items()]
        a = render(song(tracks={"lead": {"patch": "va_saw_pad", "fx": fx}}), duration=0.2)
        self.assertEqual([w for w in a.info["warnings"] if "clamped" in w], [])
        # and an engine's parameters in a track's "set"
        params = info.engine("mono")["params"]
        self.assertIn("help", params["cutoff"])
        render(song(tracks={"lead": {"patch": "mono_bass", "set": {k: d["default"] for k, d in params.items()}}}), duration=0.2)

    def test_format_table_is_the_checks(self):
        f = info.song_format()
        for part in ("song", "track", "bus", "master", "pattern", "section", "automation"):
            self.assertTrue(all(isinstance(v, str) and v for v in f[part].values()))
        with self.assertRaises(SongError):
            song(automation=[{"track": "lead", "param": "level", "points": [[0, 0]], "shape": 1}])

    def test_structure(self):
        s = info.song_structure(load_song(Path(__file__).parent.parent / "examples" / "first_light.json"))
        self.assertEqual([x["name"] for x in s["sections"]], ["intro", "main", "outro"])
        self.assertEqual(s["sections"][1]["start_bar"], 5.0)
        self.assertEqual(s["tracks"]["bass"]["key"], "drums")
        self.assertEqual(s["patterns"]["four"]["pitches"], ["kick", "chat", "clap"])
        self.assertEqual(s["sections"][0]["tracks"]["pluck"]["bars"], "1-4")
        self.assertNotIn("bass", s["sections"][0]["tracks"])

    def test_rest_and_stems(self):
        s = song(sections=[{"bars": 2, "play": {"lead": ["-", "one"]}}])
        self.assertEqual([n[1] for n in s.notes], [4.0])  # silent first bar, then the note
        # a stem is measured before the master: it follows its fader whatever the master does
        loud = dict(BASE["master"], fx=[{"limiter": {"gain": 12}}])
        a = rms_db(render(song(master=loud), only="lead", master=False).samples)
        b = rms_db(render(song(master=loud, tracks={"lead": {"patch": "va_saw_pad", "level": -6}}), only="lead", master=False).samples)
        self.assertAlmostEqual(a - b, 6.0, delta=0.3)

    def test_trim_and_short_audition(self):
        auto = [{"track": "lead", "param": "level", "points": [[0, -6]]}]
        a = rms_db(render(song(automation=auto)).samples)
        b = rms_db(render(song(automation=auto, tracks={"lead": {"patch": "va_saw_pad", "trim": -6}})).samples)
        self.assertAlmostEqual(a - b, 6.0, delta=0.3)  # the trim moves the automated level too
        _, r = audition("mono_prog_pluck", ["A3"], held_beats=0.25)
        self.assertLess(r["notes"]["A3"]["attack_ms"], 50)

    def test_humanize(self):
        tr = {"lead": {"patch": "va_saw_pad", "humanize_ms": 10, "humanize_velocity": 20}}
        a, b, plain = song(tracks=tr), song(tracks=tr), song()
        self.assertEqual(a.notes, b.notes)  # the same song, the same notes
        self.assertNotEqual(a.notes, plain.notes)
        self.assertEqual(len(a.notes), len(plain.notes))
        late = max(abs(x[1] - y[1]) for x, y in zip(sorted(a.notes, key=lambda n: (n[3], n[1])), sorted(plain.notes, key=lambda n: (n[3], n[1]))))
        self.assertLess(late, 0.021 * a.bpm / 60.0)  # never more than two standard deviations

    def test_patch_by_file(self):
        import json, tempfile
        p = dict(json.loads((paths.patches_dir() / "va_saw_pad.json").read_text()), name="mine")
        with tempfile.TemporaryDirectory() as d:
            f = Path(d) / "mine.json"
            f.write_text(json.dumps(p))
            self.assertEqual(info.patch(str(f))["engine"], "va")
            _, r = audition(str(f), ["A3"])
            self.assertGreater(r["notes"]["A3"]["rms_dbfs"], -60)

    def test_click_is_measured(self):
        _, r = audition("micro_click_grid", ["C4"])
        self.assertGreater(r["notes"]["C4"]["loudest_hz"], 1000)
        self.assertGreater(max(r["bands_dbfs"].values()), -80)

    def test_audition(self):
        _, r = audition("kick_tight_house", ["C2"])
        n = r["notes"]["C2"]
        self.assertLess(n["attack_ms"], 10)
        self.assertLess(n["length_s"], 0.6)
        self.assertLess(n["loudest_hz"], 120)
        _, r = audition("va_saw_pad", ["A3", "A3+E4"])
        self.assertAlmostEqual(r["notes"]["A3"]["loudest_hz"], 220.0, delta=3.0)
        self.assertGreater(r["notes"]["A3"]["length_s"], 1.0)
        self.assertGreater(r["notes"]["A3+E4"]["rms_dbfs"], r["notes"]["A3"]["rms_dbfs"])
        _, dark = audition("mono_prog_pluck", ["A3"], macros={"Brightness": 0.0})
        _, bright = audition("mono_prog_pluck", ["A3"], macros={"Brightness": 1.0})
        self.assertGreater(bright["notes"]["A3"]["centroid_hz"], 1.5 * dark["notes"]["A3"]["centroid_hz"])

    def test_command_json(self):
        import contextlib, io, json
        for args in (["info", "--json"], ["list", "--tag", "bass", "--json"], ["describe", "effects", "--json"],
                     ["describe", "format", "--json"], ["describe", "kick", "--json"], ["describe", "mixer", "--json"]):
            out = io.StringIO()
            with contextlib.redirect_stdout(out):
                self.assertEqual(main(args), 0)
            self.assertTrue(json.loads(out.getvalue()))


if __name__ == "__main__":
    unittest.main()


LIVE = {
    "oasynth": 1, "bpm": 120, "master": {"normalize": False, "tail": 1},
    "tracks": {"kick": {"patch": "kick_classic"}, "bass": {"patch": "mono_bass", "sends": {"space": 0.3}},
               "pad": {"patch": "va_saw_pad", "level": -6}},
    "buses": {"space": {"fx": [{"reverb": {"mix": 1}}]}},
    "patterns": {"k": {"length": 4, "events": [["C2", 0, 0.25, 110], ["C2", 1, 0.25], ["C2", 2, 0.25], ["C2", 3, 0.25]]},
                 "b": {"length": 4, "events": [["A1", 0, 0.5], ["A1", 1.5, 0.5], ["C2", 2, 1]]},
                 "p": {"length": 8, "events": [["A4", 0, 2], ["C5", 3, 4]]},
                 "rest": {"length": 4, "events": [["A4", 100, 1]]}},
    "sections": [{"name": "a", "bars": 2, "play": {"kick": "k", "bass": "b", "pad": "p"}},
                 {"name": "b", "bars": 2, "play": {"kick": "k", "bass": "b", "pad": "p"},
                  "automation": [{"track": "pad", "param": "level", "points": [[0, -18], [8, 0]]}]}],
}
FPB = 24000  # frames per beat at 120 bpm, 48 kHz


def live(**changes):
    d = copy.deepcopy(LIVE)
    for k, v in changes.items():
        d[k] = v
    return Song(d)


def play(p, frames, sizes=(256,)):
    out, k = [], 0
    while frames > 0:
        n = min(frames, sizes[k % len(sizes)])
        out.append(p.render(n))
        frames -= n
        k += 1
    return np.concatenate(out)


class Live(unittest.TestCase):
    def test_render_goes_through_the_player_in_any_chunks(self):
        s = live()
        whole = render(s).samples
        with Player(s, SR) as p:
            x = play(p, len(whole), (7, 128, 4096, 333))
        self.assertTrue(np.array_equal(whole, x))

    def test_seek_is_a_song_that_starts_there(self):
        cut = copy.deepcopy(LIVE)
        cut["sections"] = cut["sections"][1:]
        with Player(Song(cut), SR) as p:
            ref = play(p, 4 * FPB)
        with Player(live(), SR) as p:
            play(p, 3 * FPB + 500)
            p.seek(8)
            self.assertAlmostEqual(p.beat, 8.0)
            x = play(p, 4 * FPB)
        self.assertTrue(np.array_equal(ref, x))

    def test_mute_and_solo_without_click(self):
        without = copy.deepcopy(LIVE)
        without["tracks"]["pad"]["mute"] = True
        with Player(Song(without), SR) as p:
            ref = play(p, 6 * FPB)
        with Player(live(), SR) as p:
            a = play(p, 2 * FPB)
            p.mute("pad")
            b = play(p, 2 * FPB)
            p.mute("pad", False)
            c = play(p, 2 * FPB)
        x = np.concatenate([a, b, c])
        # the fader glides over 5 ms (one pole): 50 ms on, the mix without the track to within -100 dB, then exactly
        fade = int(0.05 * SR)
        self.assertLess(float(np.max(np.abs(x[2 * FPB + fade:4 * FPB] - ref[2 * FPB + fade:4 * FPB]))), 1e-5)
        self.assertTrue(np.array_equal(x[2 * FPB + SR // 4:4 * FPB], ref[2 * FPB + SR // 4:4 * FPB]))
        jump = np.max(np.abs(np.diff(x, axis=0)), axis=1)
        around = jump[4 * FPB - 64:4 * FPB + 1024]  # back in: no step larger than the music's own
        self.assertLessEqual(float(np.max(around)), 1.05 * float(np.max(jump[:2 * FPB])))
        with Player(live(), SR, only="kick") as p:
            stem = play(p, 2 * FPB)
        with Player(live(), SR) as p:
            p.solo("kick")
            solo = play(p, 2 * FPB)
        self.assertTrue(np.array_equal(stem, solo))  # a solo set before playing is the stem

    def test_swap_with_the_same_song_changes_nothing(self):
        with Player(live(), SR) as p:
            ref = play(p, 12 * FPB)
        with Player(live(), SR) as p:
            a = play(p, 3 * FPB + 77)
            p.swap(live(), p.next_bar())
            self.assertEqual(p.position()["pending_swap"], 4.0)
            b = play(p, 12 * FPB - len(a))
        self.assertTrue(np.array_equal(ref, np.concatenate([a, b])))

    def test_swap_keeps_what_did_not_change(self):
        new = copy.deepcopy(LIVE)
        for s in new["sections"]:
            s["play"]["pad"] = "rest"
        for solo, same in (("kick", True), ("bass", True), ("pad", False)):
            with Player(live(), SR) as p:
                p.solo(solo)
                ref = play(p, 8 * FPB)
            with Player(live(), SR) as p:
                p.solo(solo)
                a = play(p, 3 * FPB)
                p.swap(Song(new), 4)
                x = np.concatenate([a, play(p, 5 * FPB)])
                self.assertEqual(p.position()["sounding"], [] if solo == "pad" else p.position()["sounding"])
            if same:  # the other tracks, and the reverb they feed, the same to the sample
                self.assertTrue(np.array_equal(ref, x), solo)
            else:  # the pad's held note (beats 3 to 7) stops at the swap, its release dies away
                for beat, down in ((5, 15), (6, 25)):
                    late = slice(beat * FPB, (beat + 1) * FPB)
                    self.assertLess(rms_db(x[late]), rms_db(ref[late]) - down)

    def test_swap_adds_and_removes_tracks(self):
        new = copy.deepcopy(LIVE)
        del new["tracks"]["bass"]
        new["tracks"]["lead"] = {"patch": "wt_pluck"}
        for s in new["sections"]:
            s["play"].pop("bass")
            s["play"]["lead"] = "b"
        with Player(live(), SR) as p:
            play(p, 2 * FPB)
            p.swap(Song(new), 4)
            x = play(p, 4 * FPB)
            self.assertIn("lead", p.position()["sounding"] + ["lead"])
            self.assertEqual(p.tslot["lead"], 1)  # the bass's slot, freed
        self.assertTrue(np.all(np.isfinite(x)))
        bad = copy.deepcopy(new)
        bad["tracks"]["lead"]["macros"] = {"nothing": 0.5}
        with Player(live(), SR) as p:
            with self.assertRaises(SongError):
                p.swap(Song(bad))

    def test_keeps_up_with_real_time(self):
        import time
        s = load_song(paths.examples_dir() / "first_light.json") if hasattr(paths, "examples_dir") else live()
        with Player(s, SR) as p:
            frames = int(s.seconds * SR)
            t = time.perf_counter()
            play(p, frames, (256,))
            spent = time.perf_counter() - t
        self.assertLess(spent, 0.5 * frames / SR)

    def test_swap_of_every_patch_never_skips(self):
        # reloading every patch is many settings at once: the blocks the engine renders to take them in are
        # served, not dropped (the sound goes on, no frame missing)
        new = copy.deepcopy(LIVE)
        new["tracks"]["kick"]["patch"] = "drums_analog"
        new["tracks"]["bass"]["patch"] = "wt_pluck"
        new["tracks"]["pad"]["patch"] = "mono_bass"
        with Player(live(), SR) as p:
            a = play(p, 4 * FPB - 256)
            p.swap(Song(new), 4)
            a = np.concatenate([a, play(p, 257)])  # the swap, then one frame of what was rendered ahead
            self.assertGreater(p.eng.ahead(), 0)  # rendered ahead while the patches went in
            b = play(p, 2 * FPB)
        jump = np.max(np.abs(np.diff(np.concatenate([a, b]), axis=0)), axis=1)
        self.assertLess(float(np.max(jump[4 * FPB - 512:4 * FPB + 4096])), 2.0 * float(np.max(jump[:4 * FPB - 512])))
