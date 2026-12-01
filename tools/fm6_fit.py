#!/usr/bin/env python3
"""fm6_fit.py — fits the fm6 engine (algorithm 5: three carrier/modulator pairs) to a recorded tine electric piano:
its harmonics 1-8 and the attack's high band (above 5 f0) at 0.02, 0.1, 0.3, 0.8 and 1.6 s, in dB against the
fundamental at 0.1 s, for 7 notes and 4 velocity layers. A coordinate descent on the integer settings (envelope rates
and levels, output levels, velocity and keyboard scaling, ratios, detune), its candidates rendered in parallel by
synth_render; the best point is kept in --out (best.json, resumable) and written as a patch (best_patch.json).
The recordings stay local (references/, never in the repository): jRhodes3d (a 1977 stage tine piano, Jeff Learman,
CC-BY 4.0, https://github.com/sfzinstruments/jlearman.jRhodes3d), converted to WAV, its files numbered hardest first.
It found fm6_tines' settings (8.6 dB rms from the recording; the physical tines model: 11.0).

  .venv/bin/python tools/fm6_fit.py [--out DIR] [--fresh]
"""
import argparse, json, os, subprocess, sys, tempfile
import numpy as np, scipy.io.wavfile as w, scipy.signal as sg
from multiprocessing import Pool
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
REC = ROOT + '/references/jrhodes'
NOTES = {45: 'A2', 50: 'D3', 55: 'G3', 59: 'B3', 62: 'D4', 71: 'B4', 76: 'E5'}
LAYERS = {5: 13, 4: 43, 3: 72, 2: 94}   # file suffix -> velocity (the files are numbered hardest first)
TIMES = (0.02, 0.1, 0.3, 0.8, 1.6)
FLOOR = -60.0

def features(x, sr, f0):
    e = np.abs(x); on = int(np.argmax(e > 0.05 * e.max())); x = x[on:]
    n = 4096; out = []
    win = np.hanning(n)
    for t in TIMES:
        i = int(t * sr) - n // 2
        seg = x[max(0, i):max(0, i) + n]
        if len(seg) < n: seg = np.pad(seg, (0, n - len(seg)))
        S = np.abs(np.fft.rfft(seg * win)) ** 2; f = np.fft.rfftfreq(n, 1 / sr)
        bw = lambda k: max(0.04 * k * f0, 2.0 * sr / n)
        h = [S[np.abs(f - k * f0) < bw(k)].max() + 1e-20 if k * f0 < 0.45 * sr else 1e-20 for k in range(1, 9)]
        hi = S[f > 5 * f0].sum() + 1e-20
        out.append(h + [hi])
    A = 10 * np.log10(np.array(out))
    ref = A[1, 0]
    return np.maximum(A - ref, FLOOR)

def recorded():
    F = {}
    for m, name in NOTES.items():
        for L, v in LAYERS.items():
            fn = [f for f in os.listdir(REC) if f.endswith('__%s_%d.wav' % (name, L))]
            if fn:
                sr, x = w.read(os.path.join(REC, fn[0]))
                F[m, v] = features(x.astype(float), sr, 440 * 2 ** ((m - 69) / 12))
    return F

# the settings: (op, key, lo, hi)
SPACE = [
    (1, 'rate2', 0, 99), (1, 'rate3', 0, 99), (1, 'level2', 50, 99), (1, 'level3', 0, 99), (1, 'rate_scaling', 0, 7),
    (2, 'output', 30, 99), (2, 'rate2', 0, 99), (2, 'rate3', 0, 99), (2, 'level2', 0, 99), (2, 'level3', 0, 99), (2, 'velocity', 0, 7), (2, 'rate_scaling', 0, 7),
    (3, 'output', 40, 99), (3, 'rate2', 0, 99), (3, 'level2', 0, 99), (3, 'rate_scaling', 0, 7),
    (4, 'output', 30, 99), (4, 'rate2', 0, 99), (4, 'level2', 0, 99), (4, 'velocity', 0, 7), (4, 'coarse', 1, 20), (4, 'rate_scaling', 0, 7),
    (5, 'output', 0, 99), (5, 'detune', 0, 14), (5, 'rate2', 0, 99), (5, 'level2', 50, 99),
    (6, 'output', 0, 99), (6, 'velocity', 0, 7),
    (0, 'feedback', 0, 7),
    (3, 'coarse', 1, 8), (3, 'fine', 0, 99), (4, 'fine', 0, 99), (5, 'coarse', 1, 4), (6, 'coarse', 1, 4),
    (1, 'left_depth', 0, 99), (1, 'right_depth', 0, 99), (2, 'left_depth', 0, 99), (2, 'right_depth', 0, 99),
    (4, 'left_depth', 0, 99), (4, 'right_depth', 0, 99), (3, 'right_depth', 0, 99),
]
START = {(1, 'rate2'): 40, (1, 'rate3'): 30, (1, 'level2'): 90, (1, 'level3'): 0, (1, 'rate_scaling'): 2,
         (2, 'output'): 75, (2, 'rate2'): 45, (2, 'rate3'): 30, (2, 'level2'): 70, (2, 'level3'): 0, (2, 'velocity'): 5, (2, 'rate_scaling'): 2,
         (3, 'output'): 85, (3, 'rate2'): 60, (3, 'level2'): 0, (3, 'rate_scaling'): 2,
         (4, 'output'): 70, (4, 'rate2'): 70, (4, 'level2'): 0, (4, 'velocity'): 6, (4, 'coarse'): 14, (4, 'rate_scaling'): 3,
         (5, 'output'): 80, (5, 'detune'): 9, (5, 'rate2'): 40, (5, 'level2'): 88,
         (6, 'output'): 60, (6, 'velocity'): 4, (0, 'feedback'): 0,
         (3, 'coarse'): 1, (3, 'fine'): 0, (4, 'fine'): 0, (5, 'coarse'): 1, (6, 'coarse'): 1,
         (1, 'left_depth'): 0, (1, 'right_depth'): 0, (2, 'left_depth'): 0, (2, 'right_depth'): 0,
         (4, 'left_depth'): 0, (4, 'right_depth'): 0, (3, 'right_depth'): 0}

def patch(x):
    fm = {'algorithm': 5}
    for op in range(1, 7):
        fm['op%d' % op] = {'rate1': 99, 'rate4': 40, 'level1': 99, 'level4': 0}
    fm['op1']['output'] = 99
    for (op, key, lo, hi), v in zip(SPACE, x):
        if op == 0: fm[key] = int(v)
        else: fm['op%d' % op][key] = int(v)
    fm['op3'].setdefault('level3', 0); fm['op4'].setdefault('level3', 0)
    fm['op5'].setdefault('level3', 0); fm['op6']['rate2'] = fm['op5']['rate2']; fm['op6']['level2'] = fm['op5']['level2']; fm['op6']['level3'] = 0
    return {'version': 2, 'engine': 'fm6', 'name': 'fit', 'fm': fm, 'output': {'volume': 0}, 'fx': {}}

KEYS = None
def render(x):
    p = patch(x)
    keys = KEYS
    clip = {'name': 'fit', 'bpm': 60, 'length': 3 * len(keys), 'loop': False, 'grid': 'off',
            'notes': [{'pitch': m, 'start': 3.0 * i, 'length': 2.4, 'velocity': v} for i, (m, v) in enumerate(keys)]}
    with tempfile.TemporaryDirectory() as tmp:
        pp, cp, out = (os.path.join(tmp, n) for n in ('p.json', 'c.json', 'o.wav'))
        json.dump(p, open(pp, 'w')); json.dump(clip, open(cp, 'w'))
        r = subprocess.run([ROOT + '/build-host/host/synth_render', '--patch', pp, '--clip', cp, '--out', out], capture_output=True)
        if r.returncode: raise RuntimeError(r.stderr.decode()[:300])
        sr, y = w.read(out)
    y = y.astype(float).mean(1)
    return {k: features(y[int(3 * i * sr):int((3 * i + 2.4) * sr)], sr, 440 * 2 ** ((k[0] - 69) / 12)) for i, k in enumerate(keys)}

REF = None
WEIGHT = np.array([1.5, 1, 1, 1, 0.7, 0.7, 0.5, 0.5, 1.2])  # h1..h8, high band
def loss(x):
    try: F = render(x)
    except Exception: return 1e9
    e = [np.mean(WEIGHT * (F[k] - REF[k]) ** 2) for k in REF]
    return float(np.sqrt(np.mean(e)))

def init():
    global REF, KEYS
    REF = recorded(); KEYS = sorted(REF)

if __name__ == '__main__':
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument('--out', default=os.path.join(ROOT, 'build-host', 'fm6_fit'))
    ap.add_argument('--fresh', action='store_true', help='start from the built-in point, not the last best')
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    init()
    x = np.array([START[(op, key)] for op, key, lo, hi in SPACE], float)
    prev = os.path.join(a.out, 'best.json')
    if os.path.exists(prev) and not a.fresh:
        old = json.load(open(prev))['x']; x[:len(old)] = old
    with Pool(8, initializer=init) as pool:
        best = loss(x); print('start %.2f dB' % best, flush=True)
        steps = [16, 8, 4, 2, 1]
        for step in steps:
            improved = True
            while improved:
                improved = False
                cands = []
                for i, (op, key, lo, hi) in enumerate(SPACE):
                    s = max(1, min(step, (hi - lo) // 4)) if hi - lo < 20 else step
                    for d in (-s, s):
                        y = x.copy(); y[i] = np.clip(y[i] + d, lo, hi)
                        if y[i] != x[i]: cands.append((i, y))
                res = pool.map(loss, [y for _, y in cands])
                j = int(np.argmin(res))
                if res[j] < best - 0.01:
                    best = res[j]; x = cands[j][1]; improved = True
                    op, key = SPACE[cands[j][0]][:2]
                    print('step %2d  %.2f dB  op%d.%s = %d' % (step, best, op, key, x[cands[j][0]]), flush=True)
                    json.dump({'x': x.tolist(), 'loss': best}, open(os.path.join(a.out, 'best.json'), 'w'))
        print('final %.2f dB' % best)
        json.dump(patch(x), open(os.path.join(a.out, 'best_patch.json'), 'w'), indent=1)
