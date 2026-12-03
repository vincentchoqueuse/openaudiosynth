#!/usr/bin/env python3
"""piano_board.py — the transfer a piano's soundboard must have, from recorded notes: each partial's level on the
recording against its level in the patch's bare bridge force (soundboard 0), over notes and velocity layers. A level
per note is taken out, and what is left is given against frequency in third octaves (the board's curve: PIANO_BOARD_*
in dsp/engines/piano.c) with its spread, then against the partial's number (what the strings and the hammer miss).
A second table gives the balance of groups of partials (3-5, 6-10, 11-20, 21-40 against 1-2) of the patch as it is,
board on, against the recordings. The recordings stay local (references/, never in the repository): Salamander Grand
Piano V3 (Alexander Holm, CC-BY 3.0) and Headroom Piano (Bengt Nilsson, CC-BY 4.0), as <note>v<layer>.wav.

  .venv/bin/python tools/piano_board.py patches/piano_grand.json [--set piano.board_tone=1 ...]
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
NOTES = {'A1': 33, 'A2': 45, 'C3': 48, 'A3': 57, 'C4': 60, 'F#4': 66, 'A4': 69, 'C5': 72, 'A5': 81, 'C6': 84, 'A6': 93}
SETS = {'salamander': {6: 48, 10: 76, 14: 108}, 'headroom': {2: 50, 3: 80, 4: 110}}  # layer -> velocity
GROUPS = ((1, 2), (3, 5), (6, 10), (11, 20), (21, 40))
FC = 55 * 2 ** (np.arange(24) / 3.0)


def load(path):
    sr, x = wavfile.read(path)
    x = x.astype(np.float64)
    return sr, (x.mean(1) if x.ndim > 1 else x)


def partials(m, sr, midi, kmax=40):
    """[(frequency, amplitude)] of the partials found in 0.03-0.53 s after the onset; the stiffness is followed"""
    f0 = 440.0 * 2 ** ((midi - 69) / 12)
    e = np.abs(m)
    on = int(np.argmax(e > 0.05 * e.max()))
    seg = m[on + int(0.03 * sr):on + int(0.53 * sr)]
    n = len(seg)
    nfft = 1 << int(np.ceil(np.log2(4 * n)))
    S = np.abs(np.fft.rfft(seg * np.hanning(n), nfft))
    f = np.fft.rfftfreq(nfft, 1 / sr)
    out, B = [], 0.0
    for k in range(1, kmax + 1):
        fk = k * f0 * np.sqrt(1 + B * k * k)
        if fk > min(0.42 * sr, 12000):
            break
        w = (f > max(fk * (1 - 0.4 / max(k, 3)), fk - 0.45 * f0)) & (f < min(fk * (1 + 0.4 / max(k, 3)), fk + 0.45 * f0))
        if not w.any():
            break
        i = np.argmax(S[w])
        out.append((f[w][i], S[w][i]))
        if k >= 4:
            Bn = ((f[w][i] / (k * f0)) ** 2 - 1) / (k * k)
            if 0 <= Bn < 0.02:
                B = 0.7 * B + 0.3 * Bn if B else Bn
    return np.array(out)


def render(patch, midi, vel, extra, tmp):
    p = json.load(open(patch))
    p['name'], p['fx'] = 'board', {}
    for k, v in extra.items():
        sec, key = k.split('.')
        p.setdefault(sec, {})[key] = v
    clip = {'name': 'board', 'bpm': 60, 'length': 2, 'loop': False, 'grid': '1/16',
            'notes': [{'pitch': midi, 'start': 0, 'length': 1.0, 'velocity': vel}]}
    pp, cp, out = (os.path.join(tmp, n) for n in ('p.json', 'c.json', 'o.wav'))
    json.dump(p, open(pp, 'w'))
    json.dump(clip, open(cp, 'w'))
    subprocess.run([os.path.join(ROOT, 'build-host/host/synth_render'), '--patch', pp, '--clip', cp, '--out', out],
                   check=True, capture_output=True)
    return load(out)


def groups(P):
    a = P[:, 1] ** 2
    g = np.array([10 * np.log10(a[lo - 1:hi].sum() + 1e-30) if len(a) >= lo else np.nan for lo, hi in GROUPS])
    return (g - g[0])[1:]


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument('patch')
    ap.add_argument('--set', action='append', default=[], help='a patch value to override, e.g. piano.board_tone=1')
    ap.add_argument('--references', default=os.path.join(ROOT, 'references'))
    a = ap.parse_args()
    warnings.filterwarnings('ignore')
    extra = {s.split('=')[0]: float(s.split('=')[1]) for s in a.set}
    bare = dict(extra, **{'resonator.soundboard': 0.0, 'piano.width': 0.0, 'piano.variation': 0.0, 'piano.board_grain': 0.0})
    with tempfile.TemporaryDirectory() as tmp:
        for name, layers in SETS.items():
            rows, G = [], []
            for note, midi in NOTES.items():
                for layer, vel in layers.items():
                    path = os.path.join(a.references, name, '%sv%d.wav' % (note, layer))
                    if not os.path.exists(path):
                        continue
                    sr, r = load(path)
                    R = partials(r, sr, midi)
                    sr2, s = render(a.patch, midi, vel, bare, tmp)
                    S0 = partials(s, sr2, midi)
                    sr3, t = render(a.patch, midi, vel, extra, tmp)
                    G.append(groups(partials(t, sr3, midi)) - groups(R))
                    K = min(len(R), len(S0))
                    lr, ls = 20 * np.log10(R[:K, 1] + 1e-30), 20 * np.log10(S0[:K, 1] + 1e-30)
                    for k in range(K):
                        if lr[k] > lr.max() - 75:  # above the recording's noise
                            rows.append((midi * 1000 + vel, k + 1, R[k, 0], lr[k] - ls[k]))
            if not rows:
                print('%s: no recording found in %s' % (name, os.path.join(a.references, name)))
                continue
            M = np.array(rows)
            key, d = M[:, 0], M[:, 3]
            b = np.clip(np.round(3 * np.log2(M[:, 2] / 55)).astype(int), 0, 23)
            off = {k: 0.0 for k in np.unique(key)}
            for _ in range(30):  # a level per note and a curve against frequency, in turn
                res = d - np.array([off[k] for k in key])
                H = np.array([np.median(res[b == i]) if (b == i).sum() > 2 else np.nan for i in range(24)])
                res = d - np.nan_to_num(H)[b]
                off = {k: np.mean(res[key == k]) for k in off}
            res = d - np.array([off[k] for k in key])
            sd = np.array([np.std(res[b == i]) if (b == i).sum() > 2 else np.nan for i in range(24)])
            ref = H[np.argmin(np.abs(FC - 440))]
            print('%s: the board\'s transfer the recording asks for (recorded partial / bare bridge force), dB re 440 Hz' % name)
            print('  Hz     ' + ' '.join('%5.0f' % c for c in FC))
            print('  dB     ' + ' '.join('%+5.1f' % (h - ref) for h in H))
            print('  spread ' + ' '.join('%5.1f' % s for s in sd))
            res -= np.nan_to_num(H)[b]
            print('  left over after the curve: %.1f dB rms; by partial 1..12: %s' % (
                np.sqrt(np.mean(res ** 2)), ' '.join('%+.1f' % np.mean(res[M[:, 1] == k]) for k in range(1, 13) if (M[:, 1] == k).any())))
            G = np.array(G)
            print('  the patch as it is, partials 3-5 / 6-10 / 11-20 / 21-40 against 1-2, patch - recording: mean %s dB, rms %s dB' % (
                np.nanmean(G, 0).round(1), np.sqrt(np.nanmean(G ** 2, 0)).round(1)))


if __name__ == '__main__':
    main()
