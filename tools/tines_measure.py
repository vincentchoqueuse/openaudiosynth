#!/usr/bin/env python3
"""tines_measure.py — modal analysis of a recorded tine electric piano, for the piano engine's model "measured"
(dsp/osc/tines_data.c): every sampled note and velocity layer as a sum of exponentially decaying sinusoids
(frequency, decay, amplitude, phase), estimated with ESPRIT band by band. Each band around a harmonic k f0
(k = 1..BANDS) is shifted to 0 Hz, low-passed and decimated, then ESPRIT finds its modes: the harmonics the pickup
makes, the tine's bell (its second mode, near 7 f0), and the close pairs of the tine and its tone bar (beating, the
double decay). The strongest modes are kept and the note resynthesized from them: the error against the recording
says how much of it the modal model explains (printed per note and layer). The recordings stay local (references/,
never in the repository): by default jRhodes3d (a 1977 stage tine piano recorded from its pickups, Jeff Learman,
CC-BY 4.0, https://github.com/sfzinstruments/jlearman.jRhodes3d), mono, converted to WAV (afconvert -f WAVE -d
LEF32 x.flac x.wav). The table derived from them carries the credit.

  .venv/bin/python tools/tines_measure.py [--samples references/jrhodes] [--out dsp/osc/tines_data.c] [--wav DIR]

References: R. Roy & T. Kailath, "ESPRIT - estimation of signal parameters via rotational invariance techniques"
(IEEE TASSP 1989); R. Badeau, B. David & G. Richard, "High-resolution spectral analysis of mixtures of complex
exponentials modulated by polynomials" (IEEE TSP 2006), for the band-wise use on audio.
"""
import argparse
import glob
import os
import re
import warnings

import numpy as np
import scipy.io.wavfile as wavfile
import scipy.signal as sg

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BANDS = 48        # bands around the harmonics 1..BANDS, up to TOP_HZ (the bell, near 7 f0, falls in one of them)
TOP_HZ = 7000.0   # a barking bass note's harmonics reach several kHz
ORDER = 4         # modes ESPRIT looks for in each of the first bands (tine, tone bar, bell: close pairs) ...
ORDER_HIGH = 2    # ... and in the higher ones (the pickup's harmonics)
MODES = 48        # modes kept per note and layer (the engine crossfades two layers: 96 resonators)
LAYERS = 5        # jRhodes3d: _1 the hardest .. _5 the softest
LAYER_VEL = [13 / 127, 43 / 127, 72 / 127, 94 / 127, 115 / 127]  # each layer's middle velocity, softest first
T0 = 0.008        # the analysis starts after the blow's first milliseconds (the hammer), modes extrapolated back
MAX_DECAY = 150.0 # 1/s: faster modes (under 46 ms to -60 dB) are the blow's burst, not the tine's: left out
SPAN = 3.0        # seconds analysed


def esprit(y, order):
    """poles z (complex, per sample) of the strongest `order` exponentials in the complex signal y"""
    n = len(y)
    m = n // 2
    H = np.lib.stride_tricks.sliding_window_view(y, m)[: n - m + 1]  # Hankel, rows of m samples
    U, s, _ = np.linalg.svd(H.T, full_matrices=False)
    r = int(min(order, np.sum(s > s[0] * 1e-3)))
    Us = U[:, :r]
    phi = np.linalg.lstsq(Us[:-1], Us[1:], rcond=None)[0]
    return np.linalg.eigvals(phi)


def band_modes(x, sr, f0, k):
    """the modes of band k: [(freq Hz, decay 1/s, complex amplitude at t = 0)]"""
    fc = k * f0
    if fc + 0.5 * f0 > 0.45 * sr or fc > max(TOP_HZ, 10 * f0):
        return []
    x = x[: int((T0 + SPAN + 0.3) * sr)]                               # what is analysed, and a margin
    t = np.arange(len(x)) / sr
    base = x * np.exp(-2j * np.pi * fc * t)                           # band k at 0 Hz
    q = max(1, int(sr / (1.2 * f0)))                                   # decimate to about 1.2 f0 (band +-0.5 f0)
    y = sg.resample_poly(base, 1, q, window=('kaiser', 8.0))           # polyphase: zero phase, quick
    fs = sr / q
    i0 = int(T0 * fs)
    i1 = int(min(len(y), (T0 + SPAN) * fs, i0 + 1200))  # at most 1200 points: the SVD stays quick (a high note: a
                                                         # shorter span, it dies fast anyway)
    seg = y[i0:i1]
    if len(seg) < 16:
        return []
    z = esprit(seg, ORDER if k <= 8 else ORDER_HIGH)
    # a nearly undamped mode (a bass tine rings for many seconds) may come out a hair outside the unit circle: kept,
    # brought just inside (it would grow otherwise); the vanishing ones dropped
    z = z[np.abs(z) > 1e-3]
    z = z / np.maximum(1.0, np.abs(z) / (1.0 - 1e-7))
    if len(z) == 0:
        return []
    V = np.power.outer(z, np.arange(len(seg))).T                       # Vandermonde
    amp = np.linalg.lstsq(V, seg, rcond=None)[0] * z ** (-i0)          # amplitudes back at t = 0
    out = []
    for zi, ai in zip(z, amp):
        f = fc + np.angle(zi) * fs / (2 * np.pi)
        d = -np.log(np.abs(zi)) * fs
        if f <= 0 or abs(f - fc) > 0.5 * f0:
            continue
        if d > MAX_DECAY:  # a burst of the blow, gone before the analysis starts: its amplitude, extrapolated back,
            continue       # would be meaningless (and a click)
        out.append((f, d, 2 * ai))  # a real sinusoid's amplitude: twice the analytic one
    return out


def analyse(x, sr, f0):
    modes = []
    for k in range(1, BANDS + 1):
        modes += band_modes(x, sr, f0, k)
    # the strongest, by energy over the note (|a|^2 / 2 d)
    modes.sort(key=lambda m: -abs(m[2]) ** 2 / max(m[1], 0.05))
    return modes[:MODES]


def resynth(modes, sr, n):
    t = np.arange(n) / sr
    y = np.zeros(n)
    for f, d, a in modes:
        y += np.abs(a) * np.exp(-d * t) * np.sin(2 * np.pi * f * t + np.angle(a) + np.pi / 2)
    return y


def snr(x, y, sr):
    """how much of the recording the modes explain, over 0.01 .. 2 s (dB)"""
    a, b = int(0.01 * sr), int(2.0 * sr)
    e = x[a:b] - y[a:b]
    return 10 * np.log10(np.sum(x[a:b] ** 2) / max(np.sum(e ** 2), 1e-30))


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument('--samples', default=os.path.join(ROOT, 'references/jrhodes'))
    ap.add_argument('--out', default=os.path.join(ROOT, 'dsp/osc/tines_data.c'))
    ap.add_argument('--wav', help='a folder to write each resynthesized note into, beside the recording')
    a = ap.parse_args()
    warnings.filterwarnings('ignore', category=wavfile.WavFileWarning)
    found = {}
    for p in glob.glob(os.path.join(a.samples, 'A_*.wav')):
        m = re.search(r'A_(\d+)__\w+?_(\d)\.wav$', p)
        if m:
            found.setdefault(int(m.group(1)), {})[LAYERS - int(m.group(2))] = p  # softest first
    notes = sorted(found)
    table, snrs = [], []
    for midi in notes:
        f0 = 440.0 * 2 ** ((midi - 69) / 12)
        per = {}
        for L, p in sorted(found[midi].items()):
            sr, x = wavfile.read(p)
            x = (x.mean(1) if x.ndim > 1 else x).astype(np.float64)
            modes = analyse(x, sr, f0)
            y = resynth(modes, sr, len(x))
            s = snr(x, y, sr)
            snrs.append(s)
            print('note %3d layer %d: %2d modes, %5.1f dB explained' % (midi, L, len(modes), s))
            if a.wav:
                os.makedirs(a.wav, exist_ok=True)
                g = 0.9 / max(np.abs(x).max(), 1e-9)
                wavfile.write(os.path.join(a.wav, '%d_%d.wav' % (midi, L)), sr,
                              np.concatenate([x * g, np.zeros(sr // 4), y * g]).astype(np.float32))
            norm = np.sqrt(sum(abs(m[2]) ** 2 for m in modes)) or 1.0
            # the note's harmonics (whatever their rank: a barking bass has more in its second than its first) must
            # carry most of it; else it is not this note (jRhodes3d's E5 layer 2 sounds near 2.9 f0): left out, the
            # neighbouring layers stand in
            r = lambda m: m[0] / f0
            harm = np.sqrt(sum(abs(m[2]) ** 2 for m in modes if round(r(m)) >= 1 and abs(r(m) - round(r(m))) < 0.03 * round(r(m)))) / norm
            if harm < 0.5:
                print('    left out: the harmonics of the note carry %.0f %% of it' % (100 * harm))
                continue
            per[L] = [(m[0] / f0, m[1], abs(m[2]) / norm, float(np.angle(m[2]))) for m in modes]
        table.append([per[min(per, key=lambda L: abs(L - want))] for want in range(LAYERS)])
    print('modes explain %.1f dB on average (min %.1f)' % (np.mean(snrs), np.min(snrs)))
    fmt = lambda v: ('%.7g' % v) + ('f' if any(c in '%.7g' % v for c in '.e') else '.0f')
    lines = ['/* tines_data.c — generated by tools/tines_measure.py: do not edit. The piano engine\'s model "measured": for',
             ' * every note sampled and each velocity layer (softest first), its modes {frequency / f0, decay (1/s), amplitude,',
             ' * phase (rad)}, estimated with ESPRIT, amplitudes normalized per note and layer. Measured from jRhodes3d by',
             ' * Jeff Learman (a 1977 stage tine piano recorded from its pickups, CC-BY 4.0,',
             ' * https://github.com/sfzinstruments/jlearman.jRhodes3d): this table is based on it. */',
             '#include "tines_data.h"', '',
             'const float tines_data_note[TINES_DATA_NOTES] = {%s};' % ', '.join(fmt(n) for n in notes),
             'const float tines_data_vel[TINES_DATA_LAYERS] = {%s};' % ', '.join(fmt(v) for v in LAYER_VEL),
             'const unsigned char tines_data_count[TINES_DATA_NOTES][TINES_DATA_LAYERS] = {%s};' % ', '.join(
                 '{%s}' % ', '.join(str(len(l)) for l in layers) for layers in table),
             'const tines_mode_t tines_data[TINES_DATA_NOTES][TINES_DATA_LAYERS][TINES_DATA_MODES] = {']
    for midi, layers in zip(notes, table):
        lines.append('    { /* %d */' % midi)
        for modes in layers:
            lines.append('        {' + ', '.join('{%s}' % ', '.join(fmt(v) for v in m) for m in modes) + '},')
        lines.append('    },')
    lines.append('};')
    open(a.out, 'w').write('\n'.join(lines) + '\n')
    open(os.path.join(os.path.dirname(a.out), 'tines_data.h'), 'w').write('''/* tines_data.h — the measured tine piano's modes (tines_data.c, generated by tools/tines_measure.py with ESPRIT from
 * jRhodes3d by Jeff Learman, CC-BY 4.0): per sampled note and velocity layer, its decaying sinusoids. */
#ifndef TINES_DATA_H
#define TINES_DATA_H

#define TINES_DATA_NOTES %d
#define TINES_DATA_LAYERS %d
#define TINES_DATA_MODES %d /* at most, per note and layer (tines_data_count: how many) */

typedef struct {
    float ratio; /* frequency / f0 */
    float decay; /* 1/s: the amplitude goes as e^(-decay t) */
    float amp;   /* at the blow, normalized per note and layer */
    float phase; /* rad, of a sine */
} tines_mode_t;

extern const float tines_data_note[TINES_DATA_NOTES];  /* MIDI notes sampled, rising */
extern const float tines_data_vel[TINES_DATA_LAYERS];  /* each layer's velocity (0..1), softest first */
extern const unsigned char tines_data_count[TINES_DATA_NOTES][TINES_DATA_LAYERS];
extern const tines_mode_t tines_data[TINES_DATA_NOTES][TINES_DATA_LAYERS][TINES_DATA_MODES];

#endif /* TINES_DATA_H */
''' % (len(notes), LAYERS, MODES))
    print('%d notes, %d layers -> %s' % (len(notes), LAYERS, os.path.relpath(a.out, ROOT)))


if __name__ == '__main__':
    main()
