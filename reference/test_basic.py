"""Sanity tests for tamer_dsp: perfect reconstruction, resonance reduction, harmonic safety."""
import numpy as np
from scipy.signal import lfilter, iirpeak, welch
from tamer_dsp import Params, process_offline

fs = 44100
rng = np.random.default_rng(1)


def spec_db(x):
    f, P = welch(x, fs, nperseg=8192)
    return f, 10 * np.log10(P + 1e-30)


def at(f, S, f0):
    return S[np.argmin(np.abs(f - f0))]


# 1) null tests
x = rng.standard_normal((fs * 5, 2)) * 0.1
y = process_offline(x, fs, Params(depth_db=0.0))
print(f"[1] null test depth=0: max|y-x| = {np.max(np.abs(y - x)):.2e}")
y = process_offline(x, fs, Params(depth_db=10.0, mix=0.0))
print(f"[1b] mix=0: max|y-x| = {np.max(np.abs(y - x)):.2e}")
d = process_offline(x, fs, Params(depth_db=0.0, delta=True))
print(f"[1c] delta at depth=0: max|d| = {np.max(np.abs(d)):.2e}")
y = process_offline(x, fs, Params(depth_db=10.0))
print(f"[1d] white noise depth=10: rms change {20*np.log10(np.std(y)/np.std(x)):+.2f} dB (should be ~0)")

# 2) pink noise + resonance at 3150 Hz (Q 8), several strengths
n = rng.standard_normal(fs * 8)
pink = lfilter([0.049922035, -0.095993537, 0.050612699, -0.004408786],
               [1, -2.494956002, 2.017265875, -0.522189400], n)
b, a = iirpeak(3150, 8, fs)
for gain in [1.0, 2.0, 4.0]:
    res = pink + gain * lfilter(b, a, pink)
    res = res / np.max(np.abs(res)) * 0.3
    f, Si = spec_db(res)
    _, Sp = spec_db(pink / np.max(np.abs(res)) * 0.3)
    bump = at(f, Si, 3150) - at(f, Sp, 3150)
    for depth in [4.0, 8.0, 12.0]:
        yr = process_offline(res, fs, Params(depth_db=depth))
        _, So = spec_db(yr)
        print(f"[2] peak +{bump:4.1f} dB, depth {depth:4.1f}: cut @3150 {at(f, So, 3150) - at(f, Si, 3150):+6.2f} dB | "
              f"@2000 {at(f, So, 2000) - at(f, Si, 2000):+5.2f} | @5000 {at(f, So, 5000) - at(f, Si, 5000):+5.2f} | "
              f"@1000 {at(f, So, 1000) - at(f, Si, 1000):+5.2f}")

# 3) harmonic signals, smooth envelope, no resonance -> should be ~untouched
t = np.arange(fs * 4) / fs
for f0 in [180, 280, 400]:
    h = np.zeros_like(t)
    for k in range(1, 200):
        fk = f0 * k
        if fk > 18000:
            break
        h += (1.0 / k ** 0.8) * np.sin(2 * np.pi * fk * t + rng.uniform(0, 2 * np.pi))
    h = h / np.max(np.abs(h)) * 0.3
    h = h + rng.standard_normal(len(h)) * 10 ** (-70 / 20)   # tiny noise floor (like a real recording)
    yh, core, Rg = process_offline(h, fs, Params(depth_db=8.0), return_reduction=True)
    mid = Rg[:, Rg.shape[1] // 4: 3 * Rg.shape[1] // 4]
    s1 = (core.g > 200) & (core.g < 3000)
    s2 = (core.g >= 3000) & (core.g < 16000)
    print(f"[3] harmonic f0={f0}: reduction 200-3k mean {mid[s1].mean():.2f} max {mid[s1].max():.2f} dB | "
          f"3k-16k mean {mid[s2].mean():.2f} max {mid[s2].max():.2f} dB | rms change "
          f"{20*np.log10(np.std(yh)/np.std(h)):+.2f} dB")
print(f"[i] N={core.N} H={core.H} grid points={len(core.g)}  nnz Kn={core.Kn.nnz} Kw={core.Kw.nnz}")
