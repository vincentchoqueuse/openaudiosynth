#!/usr/bin/env python3
"""check_rates.py — the sound must not depend on the sample rate: renders every patch at several rates and
compares each with the 48 kHz render: level, octave-band balance, loudness contour, pitch. The analog drift of va
and mono is switched off for the comparison (a random walk: another draw at every rate).
A constant tuned by ear at 48 kHz and never scaled (a per-sample coefficient, a delay in samples) shows up here.

  python3 tools/check_rates.py --render build-host/host/synth_render                 # every patch, a report
  python3 tools/check_rates.py --render build-host/host/synth_render va_acid_bass    # some patches, with details
Exit status 1 when a patch is out of tolerance (see TOL) and is not listed in tests/rates_known.txt, the
differences accepted, each with its reason (random by nature, by design, not fixed yet).
"""
import argparse
import json
import os
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor

import numpy as np
from scipy.io import wavfile
from scipy.signal import resample_poly

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
REF = 48000
KNOWN = os.path.join(ROOT, "tests", "rates_known.txt")  # "patch rate" lines: out of tolerance, accepted for a reason
RATES = (44100, 96000)
COMMON = 32000  # the rate the renders are compared at
BANDS = [(31.5 * 2**k) for k in range(9)]  # octave centres, 31.5 Hz .. 8 kHz (the top octave is each rate's band limit)
# tolerances: overall level (dB), a band that matters (dB), median contour error (dB), strongest partial (cents)
TOL = {"level": 1.0, "band": 2.0, "contour": 1.5, "pitch": 5.0}
CENTS_STEP, CENTS_SPAN = 5.0, 1835  # the log-frequency grid of the pitch comparison: 40 Hz .. 8 kHz
ANALOG = ("va", "mono")  # engines with the analog imperfections of dsp/voice/analog.h: switched off for the comparison
RANDOM = ("drone_",)  # engines whose partials wander at random: no two renders alike, twice the tolerance
BAND_FLOOR = -30.0  # bands this far under the total are not compared (filter skirts, noise floors)


def still(patch, tmp):
    """The patch without its analog randomness (drift, tolerance, jitter: another draw at every rate, so two
    detuned oscillators beat another way), in a temporary file; its demo clip."""
    with open(patch) as fh:
        p = json.load(fh)
    name = p["name"]
    if p.get("engine") in ANALOG:
        p.setdefault("voice", {}).update({"drift": 0, "tolerance": 0, "jitter": 0})
    out = os.path.join(tmp, name + ".json")
    with open(out, "w") as fh:
        json.dump(p, fh)
    clip = os.path.join(ROOT, "clips", name + ".json")
    return out, (["--clip", clip] if os.path.exists(clip) else [])


def render(binary, patch, sr, tmp):
    wav = os.path.join(tmp, f"{os.path.basename(patch)[:-5]}_{sr}.wav")
    src, clip = still(patch, tmp)
    r = subprocess.run([binary, "--patch", src, "--out", wav, "--sr", str(sr)] + clip, capture_output=True, text=True, cwd=ROOT)
    if r.returncode:
        sys.exit(f"{patch} at {sr} Hz: render failed\n{r.stdout}{r.stderr}")
    sr_read, x = wavfile.read(wav)
    os.remove(wav)
    assert sr_read == sr, (sr_read, sr)
    x = x.astype(np.float64)
    if x.dtype.kind != "f" and np.abs(x).max() > 1.5:
        x /= 32768.0 if np.abs(x).max() <= 32768 else 2147483648.0
    x = x.mean(axis=1) if x.ndim > 1 else x
    # everything is compared in the band every rate has: brought to 32 kHz (16 kHz of bandwidth)
    return resample_poly(x, COMMON, sr) if sr != COMMON else x


def db(p):
    return 10.0 * np.log10(np.maximum(p, 1e-20))


def measure(x, sr):
    """Total power, octave-band powers, loudness contour (20 ms frames, dB) and the strongest partial (Hz)."""
    n = len(x)
    spec = np.abs(np.fft.rfft(x * np.hanning(n))) ** 2
    f = np.fft.rfftfreq(n, 1.0 / sr)
    bands = np.array([spec[(f >= c / 2**0.5) & (f < c * 2**0.5)].sum() for c in BANDS])
    hop = int(round(0.02 * sr))
    frames = x[: n // hop * hop].reshape(-1, hop)
    contour = db((frames**2).mean(axis=1))
    # the spectrum on a log-frequency grid, 5 cents a step from 40 Hz to 8 kHz: a mistuning shifts it sideways
    edges = 40.0 * 2.0 ** (np.arange(0, CENTS_SPAN + 1) * (CENTS_STEP / 1200.0))
    idx = np.searchsorted(f, edges)
    cs = np.concatenate(([0.0], np.cumsum(spec)))
    logspec = np.sqrt(np.maximum(cs[idx[1:]] - cs[idx[:-1]], 0.0))
    return {"total": (x**2).mean(), "bands": bands / max(bands.sum(), 1e-30), "contour": contour, "logspec": logspec,
            "inband": float((logspec**2).sum() / max(spec.sum(), 1e-30))}


def compare(ref, other):
    out = {"level": abs(db(other["total"]) - db(ref["total"])), "level_d": db(other["total"]) - db(ref["total"])}
    rb, ob = db(ref["bands"]), db(other["bands"])
    heard = (rb > BAND_FLOOR) | (ob > BAND_FLOOR)
    d = np.where(heard, ob - rb, 0.0)
    out["band"] = float(np.abs(d).max())
    out["band_at"] = BANDS[int(np.abs(d).argmax())]
    out["band_d"] = d
    m = min(len(ref["contour"]), len(other["contour"]))
    rc, oc = ref["contour"][:m], other["contour"][:m]
    loud = rc > rc.max() - 40.0
    out["contour"] = float(np.median(np.abs(oc[loud] - rc[loud]))) if loud.any() else 0.0
    # the sideways shift (within +-60 cents) that best lines the two log spectra up
    a, b = ref["logspec"], other["logspec"]
    lags = np.arange(-12, 13)
    corr = [float(np.dot(a[12:-12], np.roll(b, -int(l))[12:-12])) for l in lags]
    # noise has no pitch to compare (every shift fits as well); neither has a spectrum that already lines up
    tonal = max(corr) > 1.15 * min(corr) and corr[12] < 0.98 * max(corr)
    tonal = tonal and ref["inband"] > 0.05  # nor has a sound that lives outside 40 Hz .. 8 kHz
    out["pitch"] = abs(float(lags[int(np.argmax(corr))])) * CENTS_STEP if tonal else 0.0
    return out


def check(binary, patch):
    with tempfile.TemporaryDirectory() as tmp:
        ref = measure(render(binary, patch, REF, tmp), COMMON)
        return {sr: compare(ref, measure(render(binary, patch, sr, tmp), COMMON)) for sr in RATES}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--render", required=True, help="path to synth_render")
    ap.add_argument("names", nargs="*", help="patch names (default: all)")
    args = ap.parse_args()
    binary = os.path.abspath(args.render)
    names = args.names or sorted(n[:-5] for n in os.listdir(os.path.join(ROOT, "patches")) if n.endswith(".json"))
    paths = [os.path.join(ROOT, "patches", n + ".json") for n in names]
    with ThreadPoolExecutor(max_workers=os.cpu_count()) as pool:
        results = list(pool.map(lambda p: check(binary, p), paths))
    try:
        with open(KNOWN) as fh:
            known = {tuple(line.split()) for line in fh if line.strip() and not line.startswith("#")}
    except FileNotFoundError:
        known = set()
    bad = waived = 0
    for name, res in zip(names, results):
        for sr, r in res.items():
            loose = 2.0 if name.startswith(RANDOM) else 1.0
            over = [k for k in TOL if r[k] > TOL[k] * loose]
            is_known = (name, str(sr)) in known
            if is_known and not over:
                print(f"fixed {name} {sr}: remove its line from {os.path.relpath(KNOWN, ROOT)}")
            if over or args.names:
                bad += bool(over) and not is_known
                waived += bool(over) and is_known
                print(f"{('known' if is_known else 'FAIL ') if over else 'ok   '} {name:34s} {sr:6d} Hz  level {r['level']:4.1f} dB  band {r['band']:4.1f} dB"
                      f" at {r['band_at']:.0f} Hz  contour {r['contour']:4.1f} dB  pitch {r['pitch']:6.1f} cents"
                      f"{'   <- ' + ', '.join(over) if over else ''}")
                if args.names:
                    print(f"     level {r['level_d']:+.1f} dB; bands re 48 kHz (dB): " + " ".join(f"{v:+.1f}" for v in r["band_d"]))
    print(f"{len(names)} patches at {', '.join(str(r) for r in RATES)} Hz against {REF} Hz: {bad} out of tolerance, "
          f"{waived} known (tests/rates_known.txt says why)")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
