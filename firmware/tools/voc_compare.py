#!/usr/bin/env python3
"""voc_compare: how close one speech WAV is to another (a vocoder's output against its input, or ShackBox's
decoder against the AMBE chip's), for docs/BENCH_TINYSA.md step 8.

    voc_compare.py ref.wav test.wav [--max-lag-ms 500] [--label NAME]

Both files: mono, 16-bit PCM, the same sample rate. Printed (and returned by compare()):
  lag        where test best lines up with ref (positive = test is late), within +-max-lag: found on the
             log-energy contours (1 ms steps), then refined on the waveforms within +-4 ms; and the waveforms'
             normalised correlation there (low for a vocoder, which keeps the loudness, not the waveform's
             phase). Everything below uses the aligned overlap.
  level      test's RMS level minus ref's, dB.
  segSNR     segmental SNR, dB: 20 ms frames, 10 log10(ref energy / error energy), each frame held to
             [-10, 35] dB, averaged over the frames where ref is speech (within 40 dB of its loudest frame and 15 dB
             over its noise floor, the 10th percentile frame; the pauses' noise is left out).
             Test is first scaled by the least-squares gain, so a pure level change does not count. A vocoder
             does not keep the waveform, so expect low numbers (around 0 dB or below); it is for comparing two
             decoders of the same frames, where it should be high when they agree.
  LSD        log-spectral distance in 300-3400 Hz, dB: 32 ms Hann frames, half overlapped; per frame the RMS over
             the band's FFT bins of 10 log10(P_ref / P_test), test first brought to ref's RMS level; mean over ref's speech
             frames. 0 dB for the same spectrum. Per bin, so harmonic fine structure counts: a low-rate vocoder
             against its input reads around 10 dB; two decoders of the same frames should read far lower.
"""
import argparse
import sys
import wave

import numpy as np

SEG_MS = 20
SEG_LO, SEG_HI = -10.0, 35.0
ACTIVE_DB = 40.0
ABOVE_FLOOR_DB = 15.0
ENV_HOP = 8       # samples a step of the energy contour used for the coarse alignment
REFINE_MS = 4
LSD_MS = 32
BAND = (300.0, 3400.0)


def wav_read(path):
    with wave.open(str(path), "rb") as w:
        if w.getnchannels() != 1 or w.getsampwidth() != 2 or w.getcomptype() != "NONE":
            raise SystemExit("voc_compare: %s: only mono 16-bit PCM WAV files are taken" % path)
        rate = w.getframerate()
        x = np.frombuffer(w.readframes(w.getnframes()), dtype="<i2").astype(np.float64)
    return rate, x


def xcorr_lag(ref, test, max_lag, centre=0):
    """Lag in centre +- max_lag (samples, positive = test late) maximising the cross-correlation."""
    n = len(ref) + len(test)
    size = 1 << (n - 1).bit_length()
    c = np.fft.irfft(np.fft.rfft(test, size) * np.conj(np.fft.rfft(ref, size)), size)
    lags = np.arange(centre - max_lag, centre + max_lag + 1)
    return int(lags[int(np.argmax(c[lags % size]))])


def envelope(x):
    f = frames(x, 8 * ENV_HOP, ENV_HOP)
    e = np.log10(np.sum(f * f, axis=1) + 1e3)
    return e - np.mean(e)


def best_lag(ref, test, max_lag, rate=8000):
    """The lag: first on the log-energy contours (a vocoder keeps the loudness, not the waveform's phase), then
    refined on the waveforms within +-REFINE_MS of it. Returns it with the waveforms' normalised correlation."""
    coarse = ENV_HOP * xcorr_lag(envelope(ref), envelope(test), max(1, max_lag // ENV_HOP))
    lag = xcorr_lag(ref, test, int(rate * REFINE_MS / 1000), coarse)
    r, t = overlap(ref, test, lag)
    den = np.sqrt(np.sum(r * r) * np.sum(t * t))
    return lag, float(np.sum(r * t) / den) if den > 0 else 0.0


def overlap(ref, test, lag):
    if lag >= 0:
        t = test[lag:]
        r = ref
    else:
        r = ref[-lag:]
        t = test
    n = min(len(r), len(t))
    return r[:n], t[:n]


def rms_db(x):
    return 10 * np.log10(np.mean(x * x) + 1e-12)


def frames(x, n, hop):
    if len(x) < n:
        return np.zeros((0, n))
    k = 1 + (len(x) - n) // hop
    idx = np.arange(n)[None, :] + hop * np.arange(k)[:, None]
    return x[idx]


def active(energy):
    """Speech frames: within ACTIVE_DB of the loudest and ABOVE_FLOOR_DB over the noise floor (the 10th
    percentile frame), so the pauses' background noise, which a vocoder does not keep, is left out."""
    if len(energy) == 0:
        return energy > 0
    e = 10 * np.log10(energy + 1e-12)
    return e > max(np.max(e) - ACTIVE_DB, np.percentile(e, 10) + ABOVE_FLOOR_DB)


def compare(ref, test, rate, max_lag_ms=500.0):
    max_lag = int(rate * max_lag_ms / 1000)
    lag, corr = best_lag(ref, test, max_lag, rate)
    r, t = overlap(ref, test, lag)
    if len(r) < rate // 10:
        raise SystemExit("voc_compare: less than 100 ms in common after alignment")
    level = rms_db(t) - rms_db(r)
    g = np.dot(r, t) / (np.dot(t, t) + 1e-12)
    tg = g * t

    n = rate * SEG_MS // 1000
    fr, ft = frames(r, n, n), frames(tg, n, n)
    er = np.sum(fr * fr, axis=1)
    ee = np.sum((fr - ft) ** 2, axis=1)
    act = active(er)
    seg = np.clip(10 * np.log10((er + 1e-12) / (ee + 1e-12)), SEG_LO, SEG_HI)
    segsnr = float(np.mean(seg[act])) if np.any(act) else float("nan")

    n = rate * LSD_MS // 1000
    win = np.hanning(n)
    tl = t * 10 ** (-level / 20)  # LSD: test at ref's RMS level (the least-squares gain shrinks toward 0 when
    fr, ft = frames(r, n, n // 2) * win, frames(tl, n, n // 2) * win  # the waveforms barely correlate)
    pr = np.abs(np.fft.rfft(fr, axis=1)) ** 2
    pt = np.abs(np.fft.rfft(ft, axis=1)) ** 2
    f = np.fft.rfftfreq(n, 1.0 / rate)
    band = (f >= BAND[0]) & (f <= BAND[1])
    eps = 1e-3 * n  # well below a 16-bit signal's quietest bins, so silence-like bins do not blow up
    d = 10 * np.log10((pr[:, band] + eps) / (pt[:, band] + eps))
    lsd_f = np.sqrt(np.mean(d * d, axis=1))
    act = active(np.sum(fr * fr, axis=1))
    lsd = float(np.mean(lsd_f[act])) if np.any(act) else float("nan")

    return {"lag": lag, "lag_ms": 1000.0 * lag / rate, "corr": corr, "level_db": float(level),
            "segsnr_db": segsnr, "lsd_db": lsd, "seconds": len(r) / rate}


def table(rows):
    head = "%-28s %8s %7s %6s %8s %8s %7s" % ("comparison", "lag ms", "corr", "s", "level dB", "segSNR", "LSD dB")
    lines = [head, "-" * len(head)]
    for name, m in rows:
        lines.append("%-28s %8.1f %7.3f %6.1f %+8.2f %8.2f %7.2f" % (name, m["lag_ms"], m["corr"], m["seconds"],
                                                                    m["level_db"], m["segsnr_db"], m["lsd_db"]))
    return "\n".join(lines)


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("ref")
    ap.add_argument("test")
    ap.add_argument("--max-lag-ms", type=float, default=500.0)
    ap.add_argument("--label", default=None)
    args = ap.parse_args(argv)
    ra, a = wav_read(args.ref)
    rb, b = wav_read(args.test)
    if ra != rb:
        raise SystemExit("voc_compare: %s is %d Hz, %s is %d Hz: resample one first" % (args.ref, ra, args.test, rb))
    m = compare(a, b, ra, args.max_lag_ms)
    print(table([(args.label or "%s vs %s" % (args.test.replace("\\", "/").split("/")[-1],
                                              args.ref.replace("\\", "/").split("/")[-1]), m)]))
    print("lag %d samples" % m["lag"])
    return 0


if __name__ == "__main__":
    sys.exit(main())
