#!/usr/bin/env python3
"""Tests of tools/voc_compare.py on synthetic signals. Run: python tools/test_voc_compare.py"""
import pathlib
import sys
import tempfile
import unittest
import wave

import numpy as np

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import voc_compare as V  # noqa: E402

RATE = 8000


def speechlike(seconds=3.0, seed=1, phases=None):
    """Harmonics of a gliding pitch with a syllable envelope, plus a little noise; pauses between syllables.
    phases: each harmonic's starting phase (default 0)."""
    rng = np.random.default_rng(seed)
    t = np.arange(int(seconds * RATE)) / RATE
    f0 = 120 + 40 * np.sin(2 * np.pi * 0.7 * t)
    ph = 2 * np.pi * np.cumsum(f0) / RATE
    x = sum((1.0 / k) * np.sin(k * ph + (phases[k] if phases is not None else 0.0))
            for k in range(1, 25) if k * 160 < 3800)
    env = np.clip(np.sin(2 * np.pi * 2.0 * t), 0, None) ** 2
    return 8000 * env * x + 30 * rng.standard_normal(len(t))


class Compare(unittest.TestCase):
    def test_identical(self):
        x = speechlike()
        m = V.compare(x, x.copy(), RATE)
        self.assertEqual(m["lag"], 0)
        self.assertAlmostEqual(m["level_db"], 0.0, places=6)
        self.assertAlmostEqual(m["segsnr_db"], V.SEG_HI, places=6)
        self.assertLess(m["lsd_db"], 1e-6)
        self.assertGreater(m["corr"], 0.999)

    def test_delay_and_gain(self):
        x = speechlike()
        for d in (37, -23, 400):
            y = 0.5 * (np.concatenate([np.zeros(d), x])[:len(x)] if d >= 0 else np.concatenate([x[-d:], np.zeros(-d)]))
            m = V.compare(x, y, RATE)
            self.assertEqual(m["lag"], d)
            self.assertAlmostEqual(m["level_db"], 20 * np.log10(0.5), delta=0.05)
            self.assertGreater(m["segsnr_db"], 30)  # the gain is taken out
            self.assertLess(m["lsd_db"], 0.1)

    def test_noise_gives_its_snr(self):
        x = speechlike(seed=2)
        rng = np.random.default_rng(3)
        n = rng.standard_normal(len(x))
        # white noise 10 dB below the signal's level in each active frame on average
        y = x + n * np.sqrt(np.mean(x * x) / 10)
        m = V.compare(x, y, RATE)
        self.assertEqual(m["lag"], 0)
        self.assertGreater(m["segsnr_db"], -5)
        self.assertLess(m["segsnr_db"], 15)
        clean = V.compare(x, x + 0.01 * n * np.sqrt(np.mean(x * x)), RATE)
        self.assertGreater(clean["segsnr_db"], m["segsnr_db"] + 15)

    def test_lsd_sees_a_lost_band(self):
        x = speechlike(seed=4)
        X = np.fft.rfft(x)
        f = np.fft.rfftfreq(len(x), 1 / RATE)
        X[f > 1500] *= 0.01  # -40 dB above 1500 Hz
        y = np.fft.irfft(X, len(x))
        m = V.compare(x, y, RATE)
        self.assertGreater(m["lsd_db"], 5)
        # the same loss above 3400 Hz is outside the band and barely counts
        X = np.fft.rfft(x)
        X[f > 3500] *= 0.01
        m2 = V.compare(x, np.fft.irfft(X, len(x)), RATE)
        self.assertLess(m2["lsd_db"], 1)

    def test_phase_change_keeps_lsd_low(self):
        # the same harmonics with other phases: the spectrum stays, the waveform does not (as with a vocoder,
        # which makes its own phases); LSD must stay low and the level right whatever the waveforms' correlation
        x = speechlike(seed=5)
        y = speechlike(seed=6, phases=np.full(25, np.pi / 2))
        m = V.compare(x, y, RATE)
        self.assertLess(m["corr"], 0.8)          # the waveforms differ ...
        self.assertLess(abs(m["level_db"]), 1)
        self.assertLess(m["lsd_db"], 5)          # ... the spectrum much less (a least-squares gain would add ~4 dB)

    def test_files_and_rate_refusal(self):
        x = speechlike(1.0).astype(np.int16)
        with tempfile.TemporaryDirectory() as d:
            d = pathlib.Path(d)
            for name, rate in (("a.wav", 8000), ("b.wav", 16000)):
                with wave.open(str(d / name), "wb") as w:
                    w.setnchannels(1)
                    w.setsampwidth(2)
                    w.setframerate(rate)
                    w.writeframes(x.tobytes())
            self.assertEqual(V.main([str(d / "a.wav"), str(d / "a.wav")]), 0)
            with self.assertRaisesRegex(SystemExit, "resample"):
                V.main([str(d / "a.wav"), str(d / "b.wav")])


if __name__ == "__main__":
    unittest.main(verbosity=1)
