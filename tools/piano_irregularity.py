#!/usr/bin/env python3
"""piano_irregularity.py — how irregular a piano's partials are, note by note: each partial's level at the attack and
its decay rate are measured (STFT peaks near k f0 sqrt(1 + B k^2)), a smooth trend over log k is taken away, and what
is left is the soundboard's fine structure (Ege, Boutillon & Rebillat 2013: the bridge admittance varies by +-10 dB
from one partial to the next). Measured on recorded notes (kept local, references/) and on a patch rendered dry.

  .venv/bin/python tools/piano_irregularity.py patches/piano_grand.json [--samples references/salamander --layer 10]
"""
import argparse
import json
import os
import subprocess
import tempfile
import warnings

import numpy as np
import scipy.io.wavfile as wavfile
import scipy.signal as sg

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
NOTES = {'A1': 33, 'A2': 45, 'C3': 48, 'A3': 57, 'C4': 60, 'F#4': 66, 'A4': 69, 'C5': 72, 'A5': 81}
KMAX = 24


def mono(x):
    x = x.astype(np.float64)
    return x.mean(1) if x.ndim > 1 else x


def partials(x, sr, f0, onset=None):
    """(levels dB at 50-150 ms, early decay rates dB/s over 0.1-1 s, beat depth dB) of partials 1..KMAX, NaN where
    the partial is too weak or above 8 kHz."""
    if onset is None:
        e = np.abs(x)
        onset = int(np.argmax(e > 0.1 * e.max()))
    seg = x[onset:onset + int(2.5 * sr)]
    f, t, Z = sg.stft(seg, sr, nperseg=8192, noverlap=8192 - 240)
    A = 20 * np.log10(np.abs(Z) + 1e-12)
    early = A[:, (t > 0.05) & (t < 0.15)].mean(1)
    lv, rt, bt = (np.full(KMAX, np.nan) for _ in range(3))
    # the stretch of the partials: found from the peaks themselves, harmonic by harmonic
    ratio = 1.0
    for k in range(1, KMAX + 1):
        fk = k * f0 * ratio
        if fk > 8000:
            break
        band = (f > fk * 0.985) & (f < fk * 1.02 + 2)
        if not band.any():
            continue
        i = np.flatnonzero(band)[np.argmax(early[band])]
        ratio = f[i] / (k * f0) if k > 1 else 1.0
        track = A[max(0, i - 1):i + 2].max(0)
        if early[i] < early.max() - 60:
            continue
        lv[k - 1] = early[i]
        w = (t > 0.1) & (t < 1.0)
        c = np.polyfit(t[w], track[w], 1)
        rt[k - 1] = -c[0]
        bt[k - 1] = np.std(track[w] - np.polyval(c, t[w]))
    return lv, rt, bt


def residual(v, deg=2):
    """v minus a smooth trend over log k (NaN kept out)."""
    k = np.log(np.arange(1, KMAX + 1))
    ok = ~np.isnan(v)
    if ok.sum() < deg + 3:
        return np.full_like(v, np.nan)
    c = np.polyfit(k[ok], v[ok], deg)
    return v - np.polyval(c, k)


def stats(notes):
    """median over notes of: the levels' residual std (dB), the decay rates' residual std relative to their mean, the
    mean beat depth (dB)"""
    L, D, B = [], [], []
    for lv, rt, bt in notes:
        r = residual(lv)
        if np.isfinite(r).sum() > 4:
            L.append(np.nanstd(r))
        ok = np.isfinite(rt) & (rt > 0.5)
        if ok.sum() > 4:
            lr = np.log(rt[ok])
            D.append(np.std(lr - np.polyval(np.polyfit(np.log(np.arange(1, KMAX + 1))[ok], lr, 1),
                                            np.log(np.arange(1, KMAX + 1))[ok])))
        B.append(np.nanmean(bt))
    return np.median(L), np.median(D), np.median(B)


def render(patch, velocity, tmp):
    p = json.load(open(patch))
    p['name'] = 'irregularity'
    p['fx'] = {'reverb': {'mix': 0}}
    clip = {'name': 'irregularity', 'bpm': 60, 'length': 4 * len(NOTES), 'loop': False, 'grid': '1/16',
            'notes': [{'pitch': m, 'start': 4.0 * i, 'length': 3.0, 'velocity': velocity}
                      for i, m in enumerate(NOTES.values())]}
    pp, cp, out = (os.path.join(tmp, n) for n in ('p.json', 'c.json', 'o.wav'))
    json.dump(p, open(pp, 'w'))
    json.dump(clip, open(cp, 'w'))
    subprocess.run([os.path.join(ROOT, 'build-host/host/synth_render'), '--patch', pp, '--clip', cp, '--out', out],
                   check=True, capture_output=True)
    sr, y = wavfile.read(out)
    return sr, mono(y)


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument('patch', nargs='?')
    ap.add_argument('--samples', default=os.path.join(ROOT, 'references/salamander'))
    ap.add_argument('--layer', default='10')
    ap.add_argument('--velocity', type=int, default=80)
    a = ap.parse_args()
    warnings.filterwarnings('ignore')
    rec = []
    for name, midi in NOTES.items():
        path = os.path.join(a.samples, '%sv%s.wav' % (name, a.layer))
        if os.path.exists(path):
            sr, x = wavfile.read(path)
            rec.append(partials(mono(x), sr, 440.0 * 2 ** ((midi - 69) / 12)))
    print('levels: residual std (dB) | decay rates: residual std (log) | beat depth (dB)')
    print('recorded  %5.2f  %5.2f  %5.2f' % stats(rec))
    if a.patch:
        with tempfile.TemporaryDirectory() as tmp:
            sr, y = render(a.patch, a.velocity, tmp)
        ours = [partials(y[int(4 * i * sr):int((4 * i + 3.5) * sr)], sr, 440.0 * 2 ** ((m - 69) / 12), onset=0)
                for i, m in enumerate(NOTES.values())]
        print('patch     %5.2f  %5.2f  %5.2f' % stats(ours))


if __name__ == '__main__':
    main()
