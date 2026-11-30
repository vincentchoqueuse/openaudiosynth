#!/usr/bin/env python3
"""piano_partials.py — calibrates a piano patch against recorded notes: for each note, how fast its partials 1, 2, 4
and 8 die early (0.1-0.6 s: the prompt sound) and late (1.5-4 s: the aftersound), in dB/s, measured on the recording
and on the patch rendered dry (reverb off) at the same notes. The recordings stay local (references/, never in the
repository): by default a few notes of the Salamander Grand Piano V3 (Alexander Holm, CC-BY 3.0), converted to WAV
as <note>v<layer>.wav, e.g. C4v10.wav (afconvert -f WAVE -d LEF32 C4v10.flac C4v10.wav).

  .venv/bin/python tools/piano_partials.py patches/piano_grand.json [--samples references/salamander] [--layer 10]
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
NOTES = {'A1': 33, 'A2': 45, 'C3': 48, 'A3': 57, 'C4': 60, 'F#4': 66, 'A4': 69, 'C5': 72, 'A5': 81, 'C6': 84, 'A6': 93}
HARMONICS = (1, 2, 4, 8)


def partial_rates(x, sr, f0, onset=None):
    """{k: (early dB/s, late dB/s)} for the partials k of a note starting at `onset` (found if None)."""
    m = x.mean(1) if x.ndim > 1 else x
    if onset is None:
        e = np.abs(m)
        onset = int(np.argmax(e > 0.1 * e.max()))
    seg = m[onset:onset + int(5 * sr)]
    f, t, Z = sg.stft(seg, sr, nperseg=8192, noverlap=8192 - 480)
    A = np.abs(Z)
    attack = A[:, (t > 0.05) & (t < 0.25)].mean(1)
    out = {}
    for k in HARMONICS:
        band = (f > k * f0 * 0.985) & (f < k * f0 * 1.06)  # the partials sharpen with k (inharmonicity)
        if k * f0 > 9000 or not band.any():
            continue
        peak = f[band][np.argmax(attack[band])]
        track = 20 * np.log10(A[np.abs(f - peak) < f0 * 0.02 + 6].max(0) + 1e-12)

        def rate(t0, t1):
            a = (t >= t0) & (t < t1)
            return -np.polyfit(t[a], track[a], 1)[0]
        out[k] = (rate(0.1, 0.6), rate(1.5, 4.0))
    return out


def render_notes(patch, velocity, tmp):
    p = json.load(open(patch))
    p['name'] = 'calibrate'
    p['fx'] = {'reverb': {'mix': 0}}
    clip = {'name': 'calibrate', 'bpm': 60, 'length': 6 * len(NOTES), 'loop': False, 'grid': '1/16',
            'notes': [{'pitch': m, 'start': 6.0 * i, 'length': 5.0, 'velocity': velocity} for i, m in enumerate(NOTES.values())]}
    pp, cp, out = (os.path.join(tmp, n) for n in ('p.json', 'c.json', 'o.wav'))
    json.dump(p, open(pp, 'w'))
    json.dump(clip, open(cp, 'w'))
    subprocess.run([os.path.join(ROOT, 'build-host/host/synth_render'), '--patch', pp, '--clip', cp, '--out', out],
                   check=True, capture_output=True)
    return wavfile.read(out)


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument('patch')
    ap.add_argument('--samples', default=os.path.join(ROOT, 'references/salamander'))
    ap.add_argument('--layer', default='10', help="the recording's velocity layer (Salamander: 1..16)")
    ap.add_argument('--velocity', type=int, default=80, help='the velocity the patch plays at')
    a = ap.parse_args()
    warnings.filterwarnings('ignore', category=wavfile.WavFileWarning)
    with tempfile.TemporaryDirectory() as tmp:
        sr, y = render_notes(a.patch, a.velocity, tmp)
        fmt = lambda r: ' '.join('%4.0f/%3.0f' % r[k] if k in r else '    -   ' for k in HARMONICS)
        print('note  recorded: h1 h2 h4 h8, early/late dB/s   patch')
        for i, (name, midi) in enumerate(NOTES.items()):
            f0 = 440.0 * 2 ** ((midi - 69) / 12)
            path = os.path.join(a.samples, '%sv%s.wav' % (name, a.layer))
            rec = partial_rates(*reversed(wavfile.read(path)), f0) if os.path.exists(path) else {}
            ours = partial_rates(y[int(i * 6 * sr):int((i * 6 + 5.5) * sr)], sr, f0, onset=0)
            print('%-5s %-38s %s' % (name, fmt(rec), fmt(ours)))


if __name__ == '__main__':
    main()
