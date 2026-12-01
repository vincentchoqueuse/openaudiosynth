#!/usr/bin/env python3
"""reed_measure.py — how a reed electric piano's timbre and decay follow the keys and the blow, measured on recorded
notes and on a patch rendered dry: per note and velocity layer, the 2nd to 5th harmonics against the fundamental
(30-330 ms after the attack) and the fundamental's decay (dB/s, 0.15-1.6 s), then the patch's mean error per register
(bass, middle, treble) and dynamic (soft, hard). The recordings stay local (references/, never in the repository):
by default the Wurlitzer EP200 of Greg Sullivan's E-Pianos (CC-BY 3.0, https://github.com/sfzinstruments/
GregSullivan.E-Pianos), its layers pp, mp, f, ff at velocities 20, 52, 78, 110 (the middles of its SFZ map),
converted to WAV (afconvert -f WAVE -d LEF32 x.flac x.wav). Their levels are normalized per sample: timbres only.

  .venv/bin/python tools/reed_measure.py patches/piano_reed.json ['{"piano.bark": 1.2}']
"""
import argparse
import json
import os
import re
import statistics as st
import subprocess
import tempfile
import warnings

import numpy as np
import scipy.io.wavfile as wavfile
import scipy.signal as sg

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
VEL = {'pp': 20, 'mp': 52, 'f': 78, 'ff': 110}
PITCH = {'c': 0, 'db': 1, 'd': 2, 'eb': 3, 'e': 4, 'f': 5, 'gb': 6, 'g': 7, 'ab': 8, 'a': 9, 'bb': 10, 'b': 11}


def key(name):
    m = re.match(r'([a-g]b?)(\d)(pp|mp|ff|f)$', name)
    return 12 * (int(m.group(2)) + 1) + PITCH[m.group(1)], VEL[m.group(3)]


def measure(x, sr, f0):
    """(harmonics 2..5 against the fundamental in dB, the fundamental's decay in dB/s)"""
    e = np.abs(x)
    x = x[int(np.argmax(e > 0.05 * e.max())):]
    seg = x[int(0.03 * sr):int(0.33 * sr)]
    n = len(seg)
    S = np.abs(np.fft.rfft(seg * sg.windows.blackmanharris(n), 8 * n)) ** 2
    f = np.fft.rfftfreq(8 * n, 1 / sr)

    def band(k):
        m = (f > k * f0 * 0.97) & (f < k * f0 * 1.03)
        return S[m].max() if m.any() and k * f0 < 0.45 * sr else 1e-30
    h = [band(k) for k in range(1, 6)]
    ff, t, Z = sg.stft(x, sr, nperseg=4096, noverlap=4096 - sr // 100)
    A = 20 * np.log10(np.abs(Z) + 1e-12)
    i = np.argmin(np.abs(ff - f0))
    track = A[max(0, i - 1):i + 2].max(0)
    w = (t > 0.15) & (t < min(1.6, len(x) / sr - 0.15))
    decay = -np.polyfit(t[w], track[w], 1)[0] if w.sum() > 5 else np.nan
    return [10 * np.log10(q / h[0]) for q in h[1:]], decay


def recorded(folder):
    out = {}
    for fn in sorted(os.listdir(folder)):
        if fn.endswith('.wav'):
            m, v = key(fn[:-4])
            sr, x = wavfile.read(os.path.join(folder, fn))
            out[m, v] = measure(x.astype(np.float64), sr, 440.0 * 2 ** ((m - 69) / 12))
    return out


def rendered(patch, keys, over):
    p = json.load(open(patch))
    p['name'] = 'reed'
    p['fx'] = {}
    for k in ('route1', 'mlfo1', 'macros'):
        p.pop(k, None)
    for k, v in over.items():
        sec, name = k.split('.')
        p.setdefault(sec, {})[name] = v
    clip = {'name': 'reed', 'bpm': 60, 'length': 3 * len(keys), 'loop': False, 'grid': '1/16',
            'notes': [{'pitch': m, 'start': 3.0 * i, 'length': 2.4, 'velocity': v} for i, (m, v) in enumerate(keys)]}
    with tempfile.TemporaryDirectory() as tmp:
        pp, cp, out = (os.path.join(tmp, n) for n in ('p.json', 'c.json', 'o.wav'))
        json.dump(p, open(pp, 'w'))
        json.dump(clip, open(cp, 'w'))
        subprocess.run([os.path.join(ROOT, 'build-host/host/synth_render'), '--patch', pp, '--clip', cp, '--out', out],
                       check=True, capture_output=True)
        sr, y = wavfile.read(out)
    y = y.astype(np.float64).mean(1)
    return {(m, v): measure(y[int(3 * i * sr):int((3 * i + 2.4) * sr)], sr, 440.0 * 2 ** ((m - 69) / 12))
            for i, (m, v) in enumerate(keys)}


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument('patch')
    ap.add_argument('override', nargs='?', default='{}', help='settings to try, {"section.name": value}')
    ap.add_argument('--samples', default=os.path.join(ROOT, 'references/esullivan/Wurlitzer EP200/Samples'))
    a = ap.parse_args()
    warnings.filterwarnings('ignore')
    rec = recorded(a.samples)
    pat = rendered(a.patch, sorted(rec), json.loads(a.override))
    print('register    blow  patch - recording (dB): h2     h3     h4     h5    decay rate patch / recording')
    for name, lo, hi in (('bass', 0, 48), ('middle', 48, 72), ('treble', 72, 128)):
        for dyn, vels in (('soft', (20, 52)), ('hard', (78, 110))):
            ks = [k for k in rec if lo <= k[0] < hi and k[1] in vels]
            err = [st.mean(pat[k][0][i] - rec[k][0][i] for k in ks) for i in range(4)]
            dr = [pat[k][1] / rec[k][1] for k in ks if rec[k][1] > 2 and pat[k][1] == pat[k][1]]
            print('%-10s  %-4s  %26s' % (name, dyn, '') + ' '.join('%+6.1f' % e for e in err) +
                  ('    %.2f' % st.median(dr) if dr else '    -'))


if __name__ == '__main__':
    main()
