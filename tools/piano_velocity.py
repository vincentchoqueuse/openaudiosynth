#!/usr/bin/env python3
"""piano_velocity.py — how a piano's level and timbre follow the velocity: for a few notes and velocities, the level of
the attack (RMS of the first 0.3 s, against the note at velocity 76) and its brightness (energy of partials 2-8
against the fundamental's, in dB, from the attack's spectrum: a level-free measure of the timbre). Measured on
recorded notes (Salamander Grand Piano V3, Alexander Holm, CC-BY 3.0, kept local in references/salamander as
<note>v<layer>.wav; its layers' velocities from its own SFZ map) and on a patch rendered dry.

  .venv/bin/python tools/piano_velocity.py patches/piano_mellow.json
"""
import argparse
import json
import os
import subprocess
import tempfile
import warnings

import numpy as np
import scipy.io.wavfile as wavfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
NOTES = {'A2': 45, 'C4': 60, 'A5': 81}
LAYERS = {2: 30, 4: 40, 6: 48, 8: 60, 10: 76, 12: 92, 14: 108, 16: 124}  # Salamander's layer -> mid velocity
REF = 76


def mono(x):
    x = x.astype(np.float64)
    return x.mean(1) if x.ndim > 1 else x


def measure(x, sr, f0):
    """(level dB, brightness dB) of a note's attack"""
    e = np.abs(x)
    on = int(np.argmax(e > 0.05 * e.max()))
    seg = x[on:on + int(0.3 * sr)]
    level = 10 * np.log10(np.mean(seg ** 2) + 1e-20)
    n = len(seg)
    S = np.abs(np.fft.rfft(seg * np.hanning(n), 4 * n)) ** 2
    f = np.fft.rfftfreq(4 * n, 1 / sr)

    def band(k):  # a partial: the peak near k f0 (the partials sharpen with k)
        m = (f > k * f0 * 0.97) & (f < k * f0 * 1.06)
        return S[m].max() if m.any() else 0.0
    h1 = band(1)
    hi = sum(band(k) for k in range(2, 9) if k * f0 < 0.45 * sr)
    return level, 10 * np.log10(hi / h1 + 1e-20)


def render(patch, tmp):
    p = json.load(open(patch))
    p['name'] = 'velocity'
    p['fx'] = {}
    notes = [(m, v) for m in NOTES.values() for v in LAYERS.values()]
    clip = {'name': 'velocity', 'bpm': 60, 'length': 3 * len(notes), 'loop': False, 'grid': '1/16',
            'notes': [{'pitch': m, 'start': 3.0 * i, 'length': 2.0, 'velocity': v} for i, (m, v) in enumerate(notes)]}
    pp, cp, out = (os.path.join(tmp, n) for n in ('p.json', 'c.json', 'o.wav'))
    json.dump(p, open(pp, 'w'))
    json.dump(clip, open(cp, 'w'))
    subprocess.run([os.path.join(ROOT, 'build-host/host/synth_render'), '--patch', pp, '--clip', cp, '--out', out],
                   check=True, capture_output=True)
    sr, y = wavfile.read(out)
    y = mono(y)
    res, i = {}, 0
    for name, m in NOTES.items():
        for v in LAYERS.values():
            res[name, v] = measure(y[int(3 * i * sr):int((3 * i + 2.5) * sr)], sr, 440.0 * 2 ** ((m - 69) / 12))
            i += 1
    return res


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument('patch', nargs='?')
    ap.add_argument('--samples', default=os.path.join(ROOT, 'references/salamander'))
    a = ap.parse_args()
    warnings.filterwarnings('ignore')
    rec = {}
    for name, m in NOTES.items():
        for layer, v in LAYERS.items():
            path = os.path.join(a.samples, '%sv%d.wav' % (name, layer))
            if os.path.exists(path):
                sr, x = wavfile.read(path)
                rec[name, v] = measure(mono(x), sr, 440.0 * 2 ** ((m - 69) / 12))
    ours = {}
    if a.patch:
        with tempfile.TemporaryDirectory() as tmp:
            ours = render(a.patch, tmp)
    print('velocity       ' + ' '.join('%6d' % v for v in LAYERS.values()))
    for name in NOTES:
        for what, src in (('recorded', rec), ('patch', ours)):
            if not src:
                continue
            ref = src.get((name, REF))
            lv = ' '.join('%6.1f' % (src[name, v][0] - ref[0]) if (name, v) in src else '     -' for v in LAYERS.values())
            br = ' '.join('%6.1f' % src[name, v][1] if (name, v) in src else '     -' for v in LAYERS.values())
            print('%-3s %-8s level  %s' % (name, what, lv))
            print('%-3s %-8s bright %s' % (name, what, br))


if __name__ == '__main__':
    main()
