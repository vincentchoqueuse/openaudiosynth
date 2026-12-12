"""A listening report in numbers: what an engineer would check on a mix without hearing it. Levels and loudness
(ITU-R BS.1770 integrated loudness), dynamics, the balance of the spectrum by bands, the stereo image, silences, and
when the tracks are given alone (stems), which ones compete in the same band. Findings are plain sentences on what
departs from a usual mix; they are measures, not taste.
Reference: ITU-R BS.1770-4, "Algorithms to measure audio programme loudness and true-peak audio level"."""
import math

import numpy as np
from scipy import signal

BANDS = (("sub", 20, 60), ("bass", 60, 250), ("low_mid", 250, 500), ("mid", 500, 2000), ("high_mid", 2000, 6000),
         ("high", 6000, 12000), ("air", 12000, 20000))


def _db(x, floor=-120.0):
    return max(floor, 20.0 * math.log10(x)) if x > 0 else floor


def _k_weight(x, sr):
    """The K weighting of BS.1770: a high shelf (the head) then a high-pass, as biquads for any sample rate."""
    f0, g, q = 1681.974450955533, 3.999843853973347, 0.7071752369554196
    k = math.tan(math.pi * f0 / sr)
    vh, vb = 10.0 ** (g / 20.0), (10.0 ** (g / 20.0)) ** 0.4996667741545416
    a0 = 1.0 + k / q + k * k
    shelf = ([(vh + vb * k / q + k * k) / a0, 2.0 * (k * k - vh) / a0, (vh - vb * k / q + k * k) / a0],
             [1.0, 2.0 * (k * k - 1.0) / a0, (1.0 - k / q + k * k) / a0])
    f0, q = 38.13547087602444, 0.5003270373238773
    k = math.tan(math.pi * f0 / sr)
    hp = ([1.0, -2.0, 1.0], [1.0, 2.0 * (k * k - 1.0) / (1.0 + k / q + k * k), (1.0 - k / q + k * k) / (1.0 + k / q + k * k)])
    return signal.lfilter(*hp, signal.lfilter(*shelf, x, axis=0), axis=0)


def _block_power(y, sr, seconds, hop):
    """Mean square summed over the channels, for blocks of `seconds` every `hop` seconds."""
    n, h = int(seconds * sr), int(hop * sr)
    if len(y) < n:
        return np.array([float(np.sum(np.mean(y * y, axis=0)))]) if len(y) else np.array([0.0])
    c = np.concatenate([np.zeros((1, y.shape[1])), np.cumsum(y * y, axis=0)])
    starts = np.arange(0, len(y) - n + 1, h)
    return np.sum((c[starts + n] - c[starts]) / n, axis=1)


def loudness(x, sr):
    """Integrated loudness (LUFS) and loudness range (LU, from 3 s blocks), or (None, None) for silence."""
    y = _k_weight(x, sr)
    p = _block_power(y, sr, 0.4, 0.1)
    lk = -0.691 + 10.0 * np.log10(np.maximum(p, 1e-12))
    keep = p[lk > -70.0]
    if not len(keep):
        return None, None
    rel = -0.691 + 10.0 * math.log10(float(np.mean(keep))) - 10.0
    keep = p[(lk > -70.0) & (lk > rel)]
    integrated = -0.691 + 10.0 * math.log10(float(np.mean(keep))) if len(keep) else None
    p3 = _block_power(y, sr, 3.0, 1.0)
    l3 = -0.691 + 10.0 * np.log10(np.maximum(p3, 1e-12))
    l3 = l3[l3 > -70.0]
    if len(l3):
        l3 = l3[l3 > -0.691 + 10.0 * math.log10(float(np.mean(10.0 ** ((l3 + 0.691) / 10.0)))) - 20.0]
    lra = float(np.percentile(l3, 95) - np.percentile(l3, 10)) if len(l3) > 1 else 0.0
    return integrated, lra


def _spectrum(x):
    """Power of the mono sum per frequency bin, from one transform of the whole sound: the sum over a band is that
    band's mean square exactly (Parseval), whether the sound is a held note or a 2 ms click."""
    mono = np.mean(x, axis=1)
    n = len(mono)
    p = np.abs(np.fft.rfft(mono)) ** 2 * (2.0 / (float(n) * float(n)))
    p[0] *= 0.5
    return p


def band_levels(x, sr):
    """The level of each band (dBFS, RMS of the band over the whole sound), mono sum."""
    if len(x) < 64:
        return {name: -120.0 for name, _, _ in BANDS}
    p = _spectrum(x)
    f = np.fft.rfftfreq(len(x), 1.0 / sr)
    return {name: round(_db(math.sqrt(float(np.sum(p[(f >= lo) & (f < min(hi, sr / 2))])))), 1) for name, lo, hi in BANDS}


def _stats(x, sr):
    x = np.asarray(x, dtype=np.float64)
    if x.ndim == 1:
        x = np.stack([x, x], axis=1)
    peak = float(np.max(np.abs(x))) if len(x) else 0.0
    rms = math.sqrt(float(np.mean(x * x))) if len(x) else 0.0
    lufs, lra = loudness(x, sr) if len(x) else (None, None)
    out = {"seconds": round(len(x) / sr, 3), "peak_dbfs": round(_db(peak), 2), "rms_dbfs": round(_db(rms), 2),
           "loudness_lufs": None if lufs is None else round(lufs, 1), "loudness_range_lu": None if lra is None else round(lra, 1),
           "crest_db": round(_db(peak) - _db(rms), 1) if rms > 0 else None, "bands_dbfs": band_levels(x, sr)}
    return out, x, peak, rms


def analyze(samples, sr, stems=None, sections=None):
    """The report of a sound (frames x 2, or mono). stems: {name: samples} of its tracks alone, for the balance
    between them. sections: [{"name", "start_s", "seconds"}] for a level per section. Returns a dict."""
    out, x, peak, rms = _stats(samples, sr)
    left, right = x[:, 0], x[:, 1]
    mid, side = 0.5 * (left + right), 0.5 * (left - right)
    el, er = float(np.sum(left * left)), float(np.sum(right * right))
    out["stereo"] = {
        "correlation": round(float(np.sum(left * right) / math.sqrt(el * er)), 2) if el > 0 and er > 0 else None,
        "side_to_mid_db": round(_db(math.sqrt(float(np.mean(side * side)))) - _db(math.sqrt(float(np.mean(mid * mid)))), 1),
        "balance_db": round(_db(math.sqrt(er)) - _db(math.sqrt(el)), 1) if el > 0 and er > 0 else None}
    out["dc_offset"] = round(float(abs(np.mean(mid))), 5) if len(x) else 0.0
    out["clipped_samples"] = int(np.sum(np.abs(x) >= 0.999))
    if len(x) >= 64:
        p = _spectrum(x)
        f = np.fft.rfftfreq(len(x), 1.0 / sr)
        out["centroid_hz"] = round(float(np.sum(f * p) / np.sum(p)), 0) if np.sum(p) > 0 else None
    # silences: the envelope by 50 ms, under -60 dBFS
    w = max(1, int(0.05 * sr))
    env = np.sqrt(np.mean((np.abs(x).max(axis=1)[:len(x) // w * w].reshape(-1, w)) ** 2, axis=1)) if len(x) >= w else np.array([])
    loud = np.nonzero(env > 1e-3)[0]
    if len(loud):
        out["silence"] = {"start_s": round(loud[0] * 0.05, 2), "end_s": round((len(env) - 1 - loud[-1]) * 0.05, 2),
                          "longest_gap_s": round(float(np.max(np.diff(loud))) * 0.05 - 0.05, 2) if len(loud) > 1 else 0.0}
    else:
        out["silence"] = {"start_s": out["seconds"], "end_s": out["seconds"], "longest_gap_s": out["seconds"]}
    if sections:
        out["sections"] = []
        for s in sections:
            a, b = int(s["start_s"] * sr), int((s["start_s"] + s["seconds"]) * sr)
            part = x[a:min(b, len(x))]
            if len(part):
                st, _, _, _ = _stats(part, sr)
                out["sections"].append({"name": s["name"], "start_s": s["start_s"], "rms_dbfs": st["rms_dbfs"],
                                        "peak_dbfs": st["peak_dbfs"], "bands_dbfs": st["bands_dbfs"]})
    findings = _findings(out, peak, rms)
    if stems:
        out["stems"] = {}
        for name, s in stems.items():
            st, _, _, _ = _stats(s, sr)
            out["stems"][name] = {k: st[k] for k in ("peak_dbfs", "rms_dbfs", "loudness_lufs", "crest_db", "bands_dbfs")}
        findings += _masking(out["stems"])
    out["findings"] = findings
    return out


def _findings(r, peak, rms):
    f = []
    if rms <= 1e-6:
        return ["the sound is silent"]
    if r["clipped_samples"]:
        f.append(f"{r['clipped_samples']} samples at full scale: the sound clips, lower the level")
    elif r["peak_dbfs"] > -0.3:
        f.append(f"the peak is at {r['peak_dbfs']} dBFS: no headroom left for a conversion to MP3 or AAC (-1 dBFS is usual)")
    if r["loudness_lufs"] is not None:
        if r["loudness_lufs"] < -24:
            f.append(f"quiet: {r['loudness_lufs']} LUFS (music for video or streaming sits around -14 to -16 LUFS)")
        elif r["loudness_lufs"] > -8:
            f.append(f"very loud: {r['loudness_lufs']} LUFS (around -14 LUFS is usual; this is heavily limited)")
    if r["crest_db"] is not None and r["crest_db"] > 20:
        f.append(f"peaks far above the body of the sound (crest {r['crest_db']} dB): a compressor or a limiter on the master would let it play louder")
    if r["crest_db"] is not None and r["crest_db"] < 6:
        f.append(f"very dense (crest {r['crest_db']} dB): little dynamics left")
    b = r["bands_dbfs"]
    top = max(b.values())
    if b["sub"] >= top - 0.5 and b["sub"] > b["mid"] + 12:
        f.append(f"the sub (20-60 Hz) leads by {round(b['sub'] - b['mid'], 1)} dB over the mids: it will vanish on small speakers and eat the headroom")
    if b["bass"] > b["mid"] + 15 and b["bass"] > b["high_mid"] + 20:
        f.append("bass-heavy: the bass (60-250 Hz) is more than 15 dB above the mids")
    if max(b["high_mid"], b["high"]) < top - 30:
        f.append("dull: nothing within 30 dB of the loudest band above 2 kHz (a brighter sound, hats, or less low-pass)")
    if b["high"] > b["mid"] + 3 and b["high"] > b["bass"]:
        f.append("harsh or thin: the highs (6-12 kHz) are above the mids and the bass")
    if max(b["sub"], b["bass"]) < top - 25:
        f.append("no low end: nothing within 25 dB of the loudest band below 250 Hz")
    s = r["stereo"]
    if s["correlation"] is not None:
        if s["correlation"] > 0.98 and s["side_to_mid_db"] < -30:
            f.append("mono: both sides are the same (pan tracks, or use a stereo effect: chorus, reverb, width)")
        elif s["correlation"] < 0.0:
            f.append(f"the two sides are out of phase (correlation {s['correlation']}): the sound thins out in mono")
    if s["balance_db"] is not None and abs(s["balance_db"]) > 3:
        f.append(f"leans to the {'right' if s['balance_db'] > 0 else 'left'} by {abs(s['balance_db'])} dB")
    if r["dc_offset"] > 0.01:
        f.append(f"DC offset of {r['dc_offset']}")
    if r["silence"]["start_s"] > 1.0:
        f.append(f"{r['silence']['start_s']} s of silence before the sound starts")
    if r["silence"]["longest_gap_s"] > 2.0:
        f.append(f"a silence of {r['silence']['longest_gap_s']} s inside the sound")
    return f


def _masking(stems):
    """Pairs of tracks that are both among the loud ones of a band where each has much of its own energy."""
    f = []
    names = [n for n, s in stems.items() if s["rms_dbfs"] > -80]
    for band, lo, hi in BANDS[:5]:
        strong = []
        for n in names:
            b = stems[n]["bands_dbfs"]
            if b[band] >= max(b.values()) - 6 and b[band] > -50:
                strong.append((b[band], n))
        strong.sort(reverse=True)
        for i in range(len(strong)):
            for j in range(i + 1, len(strong)):
                if strong[i][0] - strong[j][0] < 6:
                    f.append(f"{strong[i][1]} and {strong[j][1]} are both strongest in the {band} band ({lo}-{hi} Hz), at "
                             f"{strong[i][0]} and {strong[j][0]} dBFS: they compete there (an equalizer cut on one, a "
                             "sidechain, or another octave)")
    quiet = [n for n in names if stems[n]["loudness_lufs"] is not None]
    if len(quiet) > 1:
        loudest = max(stems[n]["loudness_lufs"] for n in quiet)
        for n in quiet:
            if stems[n]["loudness_lufs"] < loudest - 24:
                f.append(f"{n} is {round(loudest - stems[n]['loudness_lufs'], 1)} LU under the loudest track: probably inaudible")
    return f
