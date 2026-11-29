#!/usr/bin/env python3
# autotag.py — tags every sound of the library from what it sounds like, the same way each time: each patch, its
# effects taken off (the note itself, not its echoes), plays one probe note (C3, held 2 s at 120 bpm, then 3 s of
# tail) through synth_render, descriptors of the Timbre Toolbox are measured on it, and fixed rules turn them into
# tags; the register is where its demo clip sounds: the clip's notes, moved by how far the probe sounds from C3.
# References: G. Peeters et al., "The Timbre Toolbox: extracting audio descriptors from musical signals", JASA 130(5),
# 2011 (attack time, temporal envelope, spectral centroid, flatness, flux); J. Engel et al., "Neural Audio Synthesis
# of Musical Notes with WaveNet Autoencoders" (NSynth), ICML 2017 (its note qualities: bright, dark, percussive,
# fast decay, long release, multiphonic... the kind of tag kept here: what the note does, not what it is for).
#
#   python3 tools/autotag.py              what would change, sound by sound (nothing written)
#   python3 tools/autotag.py --write      the tags written into patches/*.json
#   python3 tools/autotag.py --plot       + build-host/plots/autotag.png: the descriptors and the thresholds
#
# Only the tags it measures are its own (MEASURED); the others a person gave (acid, tape, bell...) are kept.
import argparse
import concurrent.futures as cf
import json
import os
import re
import subprocess
import sys
import tempfile

import numpy as np
import scipy.io.wavfile as wavfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
RENDER = os.path.join(ROOT, 'build-host/host/synth_render')
PROBE = {'name': 'probe', 'bpm': 120, 'length': 4, 'loop': False, 'grid': '1/16',
         'notes': [{'pitch': 48, 'start': 0, 'length': 4, 'velocity': 100}]}
HOLD_S, TAIL_S, F0 = 2.0, 3.0, 130.81  # the probe: C3 held 2 s
# the tags this script owns: written or taken away by it alone
MEASURED = ['percussive', 'pluck', 'slow-attack', 'sustained', 'long-release', 'evolving', 'noisy', 'bright', 'dark', 'bass', 'high']
# the keyword tags first given by hand for the same things (patch names and descriptions): replaced by the measure
SUPERSEDED = ['bass', 'pad', 'pluck', 'bright', 'dark', 'evolving', 'texture']


def render(patch_path, out_dir):
    name = os.path.basename(patch_path)[:-5]
    clip = os.path.join(out_dir, 'probe.json')
    wav = os.path.join(out_dir, name + '.wav')
    dry = json.load(open(patch_path))
    dry.pop('fx', None)  # the effects off: their echoes and tails are not the note's
    src = os.path.join(out_dir, name + '.json')
    json.dump(dry, open(src, 'w'))
    r = subprocess.run([RENDER, '--patch', src, '--clip', clip, '--out', wav, '--tail', str(TAIL_S)],
                       capture_output=True, text=True)
    if r.returncode:
        raise RuntimeError(r.stderr.strip() or r.stdout.strip())
    sr, x = wavfile.read(wav)
    x = x.astype(np.float64)
    if x.dtype.kind == 'i' or np.abs(x).max() > 2:
        x /= 32768.0
    return sr, (x.mean(axis=1) if x.ndim > 1 else x)


def descriptors(sr, x):
    """Timbre Toolbox descriptors of the probe note (energy envelope at 10 ms; spectra of 2048 with a Hann window)."""
    hop = int(0.01 * sr)
    n = len(x) // hop
    env = np.sqrt(np.array([np.mean(x[i * hop:(i + 1) * hop] ** 2) for i in range(n)]) + 1e-20)
    t = np.arange(n) * hop / sr
    peak = env.max()
    if peak < 1e-5:
        return None
    k_peak = int(env.argmax())
    # attack time: 10 % to 90 % of the first rise (the loudest point of the first 0.6 s: a level that keeps
    # creeping up later, a filter opening, is not an attack) (Peeters: the "effort" thresholds, simplified)
    first = env[:int(0.6 / (hop / sr))]
    k10 = int(np.argmax(first >= 0.1 * first.max()))
    k90 = int(np.argmax(first >= 0.9 * first.max()))
    attack = max(0.0, (k90 - k10) * hop / sr)
    held = (t >= 1.0) & (t < HOLD_S - 0.05)
    sustain = float(np.mean(env[held]) / peak)  # what is left late in the held note, against the peak
    # release: from the note-off, the time to fall 40 dB under the level at the note-off (or under the peak)
    k_off = int(HOLD_S / (hop / sr))
    ref = env[k_off - 1]
    after = np.nonzero(env[k_off:] < ref * 0.01)[0]
    release = 0.0 if ref < 0.03 * peak else (after[0] * hop / sr) if len(after) else TAIL_S  # already gone: none
    # spectra where the note sounds (above 5 % of its peak) while held, from 0.15 s (past the attack) when it lasts
    nfft = 2048
    on = np.nonzero(env[:k_off] > 0.05 * peak)[0]
    t0 = 0.15 if on[-1] * hop / sr > 0.4 else 0.0
    seg = x[int(t0 * sr):max(int(t0 * sr) + nfft, (on[-1] + 1) * hop)]
    seg = np.pad(seg, (0, max(0, nfft + nfft // 2 - len(seg))))
    frames = [seg[i:i + nfft] * np.hanning(nfft) for i in range(0, len(seg) - nfft + 1, nfft // 2)]
    mags = np.array([np.abs(np.fft.rfft(f)) for f in frames]) + 1e-12
    freqs = np.fft.rfftfreq(nfft, 1 / sr)
    band = (freqs >= 20) & (freqs <= 16000)
    mags = mags[:, band]
    fb = freqs[band]
    power = mags ** 2
    centroids = (mags * fb).sum(axis=1) / mags.sum(axis=1)  # on the amplitude spectrum, as the Timbre Toolbox
    loud = power.sum(axis=1) > 1e-3 * power.sum(axis=1).max()  # the frames where something sounds
    centroid = float(np.median(centroids[loud])) if loud.any() else 0.0
    flatness = float(np.median((np.exp(np.mean(np.log(power), axis=1)) / np.mean(power, axis=1))[loud])) if loud.any() else 0.0
    # spectral flux: the change of the normalised spectrum from frame to frame, then how much the centroid moves
    norm = mags / np.linalg.norm(mags, axis=1, keepdims=True)
    flux = float(np.median(np.linalg.norm(np.diff(norm, axis=0), axis=1))) if len(norm) > 2 else 0.0
    cl = centroids[loud]
    centroid_cv = float(np.std(cl) / np.mean(cl)) if len(cl) > 3 else 0.0
    # the pitch it sounds (autocorrelation over 0.3 .. 1.2 s, 30 Hz .. 2 kHz), for its register; None: no clear pitch
    a = x[int(0.3 * sr):int(1.2 * sr)]
    a = a - a.mean()
    ac = np.fft.irfft(np.abs(np.fft.rfft(a, 2 * len(a))) ** 2)[:len(a)]
    lo, hi = int(sr / 2000), int(sr / 30)
    f0 = None
    if ac[0] > 0:  # the highest peak after the autocorrelation first goes below zero: the period
        neg = np.nonzero(ac[lo:hi] < 0)[0]
        if len(neg):
            start = lo + int(neg[0])
            k = start + int(np.argmax(ac[start:hi]))
            if ac[k] / ac[0] > 0.5:
                f0 = sr / k
    return {'f0': f0, 'attack_s': attack, 'peak_s': k_peak * hop / sr, 'sustain': sustain, 'release_s': float(release),
            'centroid_hz': centroid, 'centroid_f0': centroid / (f0 or F0), 'flatness': flatness, 'flux': flux,  # centroid_f0: in harmonics of the note
            'centroid_cv': centroid_cv, 'peak_db': float(20 * np.log10(peak))}


def register(name, f0):
    """bass / high: the median note of the sound's demo clip, moved by the octaves the probe sounds away from C3."""
    path = os.path.join(ROOT, 'clips', name + '.json')
    try:
        notes = [n['pitch'] for n in json.load(open(path)).get('notes', [])]
    except (OSError, ValueError):
        return None
    if not notes:
        return None
    m = float(np.median(notes)) + (12 * round(np.log2(f0 / F0)) if f0 else 0)
    return 'bass' if m < 48 else 'high' if m > 76 else None


# the rules, fixed and in the descriptors' own units; bright and dark against the library (its quartiles)
RULES = {
    'percussive': lambda d: d['attack_s'] < 0.015 and d['sustain'] < 0.05 and d['flatness'] > 0.05,
    'pluck': lambda d: d['attack_s'] < 0.015 and d['sustain'] < 0.25 and d['flatness'] <= 0.05,
    'slow-attack': lambda d: d['attack_s'] >= 0.15 and d['sustain'] >= 0.5,
    'sustained': lambda d: d['attack_s'] < 0.15 and d['sustain'] >= 0.6,
    'long-release': lambda d: d['release_s'] >= 1.0,
    'evolving': lambda d: d['centroid_cv'] >= 0.25,
    'noisy': lambda d: d['flatness'] >= 0.12,
}


def tags_for(d, reg, q):
    out = [t for t, f in RULES.items() if f(d)]
    if d['centroid_f0'] >= q[1]:
        out.append('bright')
    elif d['centroid_f0'] <= q[0]:
        out.append('dark')
    if reg:
        out.append(reg)
    return out


def main():
    ap = argparse.ArgumentParser(description='tag the library from what each sound sounds like')
    ap.add_argument('--write', action='store_true', help='write the tags into patches/*.json')
    ap.add_argument('--plot', action='store_true', help='plot the descriptors (build-host/plots/autotag.png)')
    a = ap.parse_args()
    if not os.path.exists(RENDER):
        sys.exit('build-host/host/synth_render missing: just build')
    paths = sorted(p for p in (os.path.join(ROOT, 'patches', f) for f in os.listdir(os.path.join(ROOT, 'patches')))
                   if p.endswith('.json') and not p.endswith('index.json'))
    with tempfile.TemporaryDirectory() as tmp:
        json.dump(PROBE, open(os.path.join(tmp, 'probe.json'), 'w'))
        with cf.ThreadPoolExecutor(max_workers=os.cpu_count() or 4) as ex:
            jobs = {ex.submit(render, p, tmp): p for p in paths}
            got = {}
            for fut in cf.as_completed(jobs):
                p = jobs[fut]
                try:
                    got[p] = descriptors(*fut.result())
                except Exception as e:  # one sound that does not render is reported, not fatal
                    print(f'{os.path.basename(p)}: {e}', file=sys.stderr)
    desc = {p: d for p, d in got.items() if d}
    q = np.percentile([d['centroid_f0'] for d in desc.values()], [25, 75])
    print(f'{len(desc)} sounds measured; brightness quartiles (centroid / f0): {q[0]:.1f} and {q[1]:.1f}')
    changed = 0
    for p in paths:
        d = desc.get(p)
        if d is None:
            continue
        raw = open(p).read()
        patch = json.loads(raw)
        old = patch.get('tags', [])
        kept = [t for t in old if t not in MEASURED and t not in SUPERSEDED]
        new = kept + [t for t in tags_for(d, register(patch.get('name', ''), d['f0']), q) if t not in kept]
        if new == old:
            continue
        changed += 1
        print(f'{os.path.basename(p)[:-5]:28s} {", ".join(old) or "-":40s} -> {", ".join(new)}')
        if a.write:
            line = f'"tags": {json.dumps(new)}'
            if re.search(r'^\s*"tags": .*$', raw, re.M):
                raw = re.sub(r'^(\s*)"tags": .*?(,?)$', lambda m: m.group(1) + line + m.group(2), raw, count=1, flags=re.M)
            else:
                m = re.search(r'^(\s*)"description": .*,\n', raw, re.M) or re.search(r'^(\s*)"name": .*,\n', raw, re.M)
                raw = raw[:m.end()] + f'{m.group(1)}{line},\n' + raw[m.end():]
            json.loads(raw)
            open(p, 'w').write(raw)
    print(f'{changed} sounds {"retagged" if a.write else "would change (--write to write them)"}')
    if a.plot:
        import matplotlib
        matplotlib.use('Agg')
        import matplotlib.pyplot as plt
        os.makedirs(os.path.join(ROOT, 'build-host/plots'), exist_ok=True)
        D = list(desc.values())
        fig, ax = plt.subplots(1, 3, figsize=(15, 4.5))
        ax[0].scatter([d['attack_s'] * 1000 for d in D], [d['sustain'] for d in D], s=12)
        ax[0].set(xscale='symlog', xlabel='attack (ms)', ylabel='sustain / peak', title='envelope')
        ax[0].axvline(15, ls='--', c='gray'), ax[0].axvline(150, ls='--', c='gray'), ax[0].axhline(0.25, ls=':', c='gray')
        ax[1].scatter([d['centroid_f0'] for d in D], [d['flatness'] for d in D], s=12)
        ax[1].set(xlabel='centroid / f0', ylabel='flatness', title='spectrum')
        ax[1].axvline(q[0], ls='--', c='gray'), ax[1].axvline(q[1], ls='--', c='gray'), ax[1].axhline(0.12, ls=':', c='gray')
        ax[2].hist([d['centroid_cv'] for d in D], bins=30)
        ax[2].axvline(0.25, ls='--', c='gray')
        ax[2].set(xlabel='centroid variation (std / mean)', title='movement')
        fig.tight_layout()
        out = os.path.join(ROOT, 'build-host/plots/autotag.png')
        fig.savefig(out, dpi=110)
        print(f'plot: {out}')


if __name__ == '__main__':
    main()
