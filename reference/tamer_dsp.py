"""Tamer - dynamic resonance suppressor, prototype DSP (Python reference).

Independent design (public DSP concepts only):
  1. STFT (periodic Hann analysis + synthesis, hop = N/4).
  2. Per-frame power spectrum (channels averaged when linked), light temporal smoothing.
  3. Power mapped onto a hybrid frequency grid (bin-spaced at low freq, 1/48 oct above).
  4. Narrow Gaussian smoothing of the grid power (Sharpness) -> local level Sn (dB);
     wide (~1 octave) Gaussian smoothing of Sn in dB -> spectral envelope Sw.
     excess E = Sn - Sw (dB): how far the spectrum sticks out locally.
  5. Reduction R = Depth * smoothstep((E - T) / 6 dB), never more than E
     (T from Selectivity), weighted by the frequency range and a level floor.
  6. Attack / release ballistics on R (dB), per grid point.
  7. R interpolated back to FFT bins, zero-phase gain applied, overlap-add.

This file is the reference that the C++ plugin must reproduce.
"""
from __future__ import annotations

import numpy as np
from dataclasses import dataclass
from scipy import sparse

EPS = 1e-20


@dataclass
class Params:
    depth_db: float = 6.0        # 0..20   max reduction (dB)
    sharpness: float = 50.0      # 0..100  higher = narrower resonances are targeted
    selectivity: float = 50.0    # 0..100  higher = only peaks that stick out a lot
    attack_ms: float = 5.0       # 0.5..50
    release_ms: float = 80.0     # 10..500
    lo_hz: float = 1200.0        # low edge = half-weight point (1-oct fade: 0 at 850 Hz, full at 1.7 kHz).
    hi_hz: float = 16000.0       #   Below: the voice's fundamental hump and F1 (~750-1100 Hz) read as peaks
    floor_db: float = -90.0      # grid level below which nothing is processed
    mix: float = 100.0           # 0..100 %
    delta: bool = False          # output only what is removed
    link: bool = True            # same gain on all channels (keeps binaural image)


def fft_size_for(fs: float) -> int:
    if fs <= 50000:
        return 2048
    if fs <= 100000:
        return 4096
    return 8192


def hann_periodic(n: int) -> np.ndarray:
    return 0.5 - 0.5 * np.cos(2.0 * np.pi * np.arange(n) / n)


# ---------------------------------------------------------------- parameter maps
def threshold_db(selectivity: float) -> float:
    """Selectivity 0..100 -> excess (dB above envelope) where cutting starts."""
    return 0.5 + 5.5 * (np.clip(selectivity, 0, 100) / 100.0)


RAMP_DB = 6.0   # excess range over which the cut goes from 0 to full Depth


def narrow_sigma_hz(f: np.ndarray, sharpness: float) -> np.ndarray:
    s = np.clip(sharpness, 0, 100) / 100.0
    b = (1.0 / 3.0) * (1.0 / 8.0) ** s               # FWHM in octaves: 1/3 .. 1/24
    fwhm = f * (2.0 ** (b / 2) - 2.0 ** (-b / 2))
    smin = 250.0 * (0.16 ** s)                        # Hz floor: 250 .. 40 (hides voice harmonics)
    return np.maximum(fwhm / 2.3548, smin)


def narrow_sigma_floor_hz(sharpness: float) -> float:
    s = np.clip(sharpness, 0, 100) / 100.0
    return float(250.0 * (0.16 ** s))


def narrow_sigma_with_floor(f: np.ndarray, sharpness: float, floor_hz: float) -> np.ndarray:
    s = np.clip(sharpness, 0, 100) / 100.0
    b = (1.0 / 3.0) * (1.0 / 8.0) ** s
    fwhm = f * (2.0 ** (b / 2) - 2.0 ** (-b / 2))
    return np.maximum(fwhm / 2.3548, floor_hz)


def wide_sigma_hz(f: np.ndarray, sig_n: np.ndarray) -> np.ndarray:
    fwhm = f * (2.0 ** 0.5 - 2.0 ** -0.5)             # 1 octave FWHM
    return np.maximum(fwhm / 2.3548, 2.5 * sig_n)


# ---------------------------------------------------------------- harmonic guard
HG_FMAX = 4000.0      # band used for harmonic-spacing (pitch) estimation
HG_F0_MIN = 60.0
HG_F0_MAX = 1000.0
HG_NCEP = 2048        # zero-padded cepstrum length
HG_K = 0.42           # narrow sigma >= HG_K * harmonic spacing when voiced
HG_SIGMA_MAX = 450.0
BANK_RATIO = 1.2


def harmonic_spacing(P: np.ndarray, fs: float, n_fft: int):
    """Cepstral harmonic-spacing estimate per frame.
    P: (nb, M) power. Returns (f0 Hz (M,), peak strength (M,))."""
    df = fs / n_fft
    # never past the spectrum or the cepstrum length (below 8 kHz sample rate HG_FMAX is above Nyquist)
    K = max(1, min(int(HG_FMAX / df), P.shape[0] - 1, HG_NCEP))
    LP = np.log(P[1:K + 1] + 1e-12)                       # skip DC
    LP = LP - LP.mean(axis=0, keepdims=True)
    taper = np.cos(0.5 * np.pi * np.arange(K) / K)[:, None] ** 2   # fade toward 4 kHz
    C = np.fft.irfft(LP * taper, n=HG_NCEP, axis=0)        # (HG_NCEP, M)
    # quefrency index q <-> spacing  HG_NCEP * df / q
    qmin = int(np.floor(HG_NCEP * df / HG_F0_MAX))
    qmax = int(np.ceil(HG_NCEP * df / HG_F0_MIN))
    qmax = min(qmax, HG_NCEP // 2 - 1)
    seg = C[qmin:qmax + 1]
    qi = np.argmax(seg, axis=0)
    peak = seg[qi, np.arange(seg.shape[1])]
    q = (qmin + qi).astype(float)
    f0 = HG_NCEP * df / np.maximum(q, 1.0)
    return f0, peak


def sigma_bank(sharpness: float) -> np.ndarray:
    base = narrow_sigma_floor_hz(sharpness)
    out = [base]
    while out[-1] * BANK_RATIO < HG_SIGMA_MAX * BANK_RATIO and out[-1] < HG_SIGMA_MAX:
        out.append(out[-1] * BANK_RATIO)
    return np.asarray(out)


# ---------------------------------------------------------------- grid + matrices
def make_grid(fs: float, n_fft: int, oct_res: int = 48) -> np.ndarray:
    df = fs / n_fft
    nyq = fs / 2.0
    step_ratio = 2.0 ** (1.0 / oct_res) - 1.0
    f = [0.0]
    while True:
        nxt = f[-1] + max(df, f[-1] * step_ratio)
        if nxt >= nyq - 0.5 * df:
            break
        f.append(nxt)
    f.append(nyq)
    return np.asarray(f)


def cell_edges(g: np.ndarray) -> np.ndarray:
    mids = 0.5 * (g[1:] + g[:-1])
    return np.concatenate([[g[0]], mids, [g[-1]]])


def lin_to_grid_matrix(bin_f: np.ndarray, g: np.ndarray) -> sparse.csr_matrix:
    """Average of bins falling in each grid cell (nearest bin if the cell is empty)."""
    e = cell_edges(g)
    rows, cols, vals = [], [], []
    for i in range(len(g)):
        lo, hi = e[i], e[i + 1]
        if i == len(g) - 1:
            sel = np.where((bin_f >= lo) & (bin_f <= hi))[0]
        else:
            sel = np.where((bin_f >= lo) & (bin_f < hi))[0]
        if len(sel) == 0:
            sel = np.array([int(np.argmin(np.abs(bin_f - g[i])))])
        rows += [i] * len(sel)
        cols += list(sel)
        vals += [1.0 / len(sel)] * len(sel)
    return sparse.csr_matrix((vals, (rows, cols)), shape=(len(g), len(bin_f)))


def grid_to_lin_matrix(bin_f: np.ndarray, g: np.ndarray) -> sparse.csr_matrix:
    """Linear interpolation from grid values to each bin frequency."""
    rows, cols, vals = [], [], []
    for k, f in enumerate(bin_f):
        j = int(np.searchsorted(g, f, side="right") - 1)
        j = min(max(j, 0), len(g) - 2)
        t = (f - g[j]) / (g[j + 1] - g[j])
        t = min(max(t, 0.0), 1.0)
        rows += [k, k]
        cols += [j, j + 1]
        vals += [1.0 - t, t]
    return sparse.csr_matrix((vals, (rows, cols)), shape=(len(bin_f), len(g)))


def gauss_smooth_matrix(g: np.ndarray, sig: np.ndarray, trunc: float = 3.0) -> sparse.csr_matrix:
    """Row i: Gaussian (sigma_i Hz) weights over grid points, weighted by cell width, normalised."""
    e = cell_edges(g)
    width = np.diff(e)
    width[width <= 0] = 1e-9
    rows, cols, vals = [], [], []
    for i in range(len(g)):
        lo = g[i] - trunc * sig[i]
        hi = g[i] + trunc * sig[i]
        j0 = int(np.searchsorted(g, lo, side="left"))
        j1 = int(np.searchsorted(g, hi, side="right"))
        j = np.arange(j0, j1)
        w = np.exp(-0.5 * ((g[j] - g[i]) / sig[i]) ** 2) * width[j]
        w /= w.sum()
        rows += [i] * len(j)
        cols += list(j)
        vals += list(w)
    return sparse.csr_matrix((vals, (rows, cols)), shape=(len(g), len(g)))


WARP_HZ = 50.0   # z = log2(f + WARP_HZ): ~log-frequency above a few hundred Hz


def gauss_smooth_matrix_warped(g: np.ndarray, sig: np.ndarray, trunc: float = 3.0) -> sparse.csr_matrix:
    """Like gauss_smooth_matrix, but the Gaussian is symmetric on a log-frequency (warped) axis,
    with the same local width (sig Hz at the centre). Unbiased on power-law (sloped) spectra."""
    z = np.log2(g + WARP_HZ)
    e = cell_edges(z)
    width = np.diff(e)
    width[width <= 0] = 1e-12
    sz = sig / ((g + WARP_HZ) * np.log(2.0))
    rows, cols, vals = [], [], []
    for i in range(len(g)):
        j0 = int(np.searchsorted(z, z[i] - trunc * sz[i], side="left"))
        j1 = int(np.searchsorted(z, z[i] + trunc * sz[i], side="right"))
        j = np.arange(j0, j1)
        w = np.exp(-0.5 * ((z[j] - z[i]) / sz[i]) ** 2) * width[j]
        w /= w.sum()
        rows += [i] * len(j)
        cols += list(j)
        vals += list(w)
    return sparse.csr_matrix((vals, (rows, cols)), shape=(len(g), len(g)))


LO_FADE_OCT = 1.0          # low edge: raised cosine over 1 octave, half weight AT lo
HI_FADE_OCT = 1.0 / 3.0    # high edge: full up to hi, zero 1/3 octave above


def range_weight(g: np.ndarray, lo: float, hi: float) -> np.ndarray:
    gg = np.maximum(g, 1e-3)
    a = np.clip((np.log2(gg / lo) + LO_FADE_OCT / 2) / LO_FADE_OCT, 0, 1)   # 0 at lo/sqrt2 .. 1 at lo*sqrt2
    w = 0.5 * (1 - np.cos(np.pi * a))
    b = np.clip(np.log2(gg / hi) / HI_FADE_OCT, 0, 1)
    w *= 0.5 * (1 + np.cos(np.pi * b))
    return w


# ---------------------------------------------------------------- core
class TamerCore:
    """Gain computer. Feed power spectra frame by frame (or in chunks); keeps ballistic state."""

    DET_TAU_MS = 10.0   # temporal smoothing of the detector power
    HG_THR = 0.055      # cepstral peak above which a frame counts as voiced (noise max ~0.04)

    def __init__(self, fs: float, params: Params, harmonic_guard: bool = True):
        self.harmonic_guard = harmonic_guard
        self.fs = float(fs)
        self.N = fft_size_for(fs)
        self.H = self.N // 4
        self.nb = self.N // 2 + 1
        self.bin_f = np.arange(self.nb) * self.fs / self.N
        self.win = hann_periodic(self.N)
        # full-scale sine -> 0 dB in its bin
        self.pscale = (2.0 / self.win.sum()) ** 2
        self.g = make_grid(self.fs, self.N)
        self.A = lin_to_grid_matrix(self.bin_f, self.g)
        self.B = grid_to_lin_matrix(self.bin_f, self.g)
        self._sharp = None
        self.p = None
        self.set_params(params)
        self.reset()

    def set_params(self, p: Params):
        if self._sharp is None or p.sharpness != self._sharp:
            gf = np.maximum(self.g, 1.0)
            self.sig_bank = sigma_bank(p.sharpness)
            self.Kn_bank, self.Kw_bank = [], []
            for sfl in self.sig_bank:
                sn = narrow_sigma_with_floor(gf, p.sharpness, sfl)
                sw = wide_sigma_hz(gf, sn)
                self.Kn_bank.append(gauss_smooth_matrix(self.g, sn))
                self.Kw_bank.append(gauss_smooth_matrix_warped(self.g, sw))
            self.Kn, self.Kw = self.Kn_bank[0], self.Kw_bank[0]
            self._sharp = p.sharpness
        self.p = p
        hop_s = self.H / self.fs
        self.a_att = 1.0 - np.exp(-hop_s / max(p.attack_ms, 0.01) * 1000.0)
        self.a_rel = 1.0 - np.exp(-hop_s / max(p.release_ms, 0.01) * 1000.0)
        self.det_alpha = np.exp(-hop_s / self.DET_TAU_MS * 1000.0)
        self.T = threshold_db(p.selectivity)
        self.W = range_weight(self.g, p.lo_hz, p.hi_hz)

    def reset(self):
        self.det_state = None
        self.R_state = np.zeros(len(self.g))

    VALLEY_DB = 3.0      # valleys deeper than this below the first envelope are filled

    def bank_index(self, P: np.ndarray) -> np.ndarray:
        """Per-frame smoothing-bank index from the harmonic guard."""
        M = P.shape[1]
        if not self.harmonic_guard:
            return np.zeros(M, dtype=int)
        f0, peak = harmonic_spacing(P, self.fs, self.N)
        voiced = peak > self.HG_THR
        need = np.where(voiced, HG_K * f0, 0.0)
        idx = np.searchsorted(self.sig_bank, need, side="left")
        return np.clip(idx, 0, len(self.sig_bank) - 1)

    def smooth(self, Pg: np.ndarray, bidx: np.ndarray):
        """Sn (narrow, power domain -> dB) and envelope Sw (wide, dB domain, valley-filled)."""
        G, M = Pg.shape
        Sn = np.empty((G, M))
        Sw = np.empty((G, M))
        for b in np.unique(bidx):
            cols = np.where(bidx == b)[0]
            Kn, Kw = self.Kn_bank[b], self.Kw_bank[b]
            sn = 10.0 * np.log10(Kn @ Pg[:, cols] + EPS)
            sw0 = Kw @ sn
            sw = Kw @ np.maximum(sn, sw0 - self.VALLEY_DB)
            Sn[:, cols] = sn
            Sw[:, cols] = sw
        return Sn, Sw

    def target_reduction(self, Pg: np.ndarray, bidx: np.ndarray) -> tuple[np.ndarray, np.ndarray, np.ndarray]:
        """Pg: (G, M) grid power (linear). Returns target R (G,M), E (G,M), Sn (G,M).
        Narrow smoothing in the power domain (voice harmonics average out instead of
        their valleys dragging the level down); envelope = wide smoothing of that in dB."""
        p = self.p
        Sn, Sw = self.smooth(Pg, bidx)
        E = Sn - Sw
        u = np.clip((E - self.T) / RAMP_DB, 0.0, 1.0)
        R = max(p.depth_db, 0.0) * (u * u * (3.0 - 2.0 * u))     # smoothstep ramp to Depth
        R = np.minimum(R, np.maximum(E, 0.0))                     # never cut below the envelope
        fl = np.clip((Sn - p.floor_db) / 12.0, 0.0, 1.0)
        fl = fl * fl * (3.0 - 2.0 * fl)
        R = R * self.W[:, None] * fl
        return R, E, Sn

    def process_power(self, P: np.ndarray, return_debug: bool = False):
        """P: (nb, M) linear power (already scaled, channel-averaged if linked).
        Returns R_bins (nb, M) in dB (positive = cut)."""
        M = P.shape[1]
        # temporal detector smoothing (one-pole), stateful
        Ps = np.empty_like(P)
        s = self.det_state if self.det_state is not None else P[:, 0].copy()
        a = self.det_alpha
        for m in range(M):
            s = a * s + (1.0 - a) * P[:, m]
            Ps[:, m] = s
        self.det_state = s
        bidx = self.bank_index(P)
        Pg = self.A @ Ps
        Rt, E, Sn = self.target_reduction(Pg, bidx)
        R = np.empty_like(Rt)
        r = self.R_state
        aa, ar = self.a_att, self.a_rel
        for m in range(M):
            t = Rt[:, m]
            coef = np.where(t > r, aa, ar)
            r = r + (t - r) * coef
            R[:, m] = r
        self.R_state = r
        Rb = self.B @ R
        if return_debug:
            return Rb, dict(R_grid=R, Rt_grid=Rt, E=E, Sn=Sn, bidx=bidx)
        return Rb


# ---------------------------------------------------------------- offline processing
def stft_frames(x: np.ndarray, N: int, H: int, pad: int):
    xp = np.pad(x, ((pad, pad + N), (0, 0)))
    M = (len(xp) - N) // H + 1
    return xp, M


def process_offline(x: np.ndarray, fs: float, p: Params, chunk_frames: int = 2048,
                    return_reduction: bool = False):
    """x: (n,) or (n, ch) float. Zero-latency offline render (time aligned with input).
    Returns wet output with mix/delta applied (and optionally grid reduction matrix)."""
    mono = x.ndim == 1
    if mono:
        x = x[:, None]
    n, ch = x.shape
    core = TamerCore(fs, p)
    N, H, win = core.N, core.H, core.win
    pad = N
    xp, M = stft_frames(x, N, H, pad)
    y = np.zeros_like(xp)
    wsum = np.zeros(len(xp))
    w2 = win * win
    red_grid = [] if return_reduction else None
    for m0 in range(0, M, chunk_frames):
        m1 = min(M, m0 + chunk_frames)
        idx = (np.arange(m0, m1) * H)[:, None] + np.arange(N)[None, :]
        fr = xp[idx]                                   # (m, N, ch)
        X = np.fft.rfft(fr * win[None, :, None], axis=1)
        P = (np.abs(X) ** 2) * core.pscale             # (m, nb, ch)
        if p.link or ch == 1:
            Pd = P.mean(axis=2).T                      # (nb, m)
            if return_reduction:
                Rb, dbg = core.process_power(Pd, return_debug=True)
                red_grid.append(dbg["R_grid"])
            else:
                Rb = core.process_power(Pd)
            g = 10.0 ** (-Rb.T / 20.0)                 # (m, nb)
            Y = X * g[:, :, None]
        else:
            raise NotImplementedError("unlinked mode: one core per channel (add when needed)")
        yf = np.fft.irfft(Y, n=N, axis=1) * win[None, :, None]
        for i, m in enumerate(range(m0, m1)):
            s = m * H
            y[s:s + N] += yf[i]
            wsum[s:s + N] += w2
    wsum[wsum < 1e-9] = 1.0
    y = y / wsum[:, None]
    wet = y[pad:pad + n]
    mix = np.clip(p.mix, 0, 100) / 100.0
    if p.delta:
        out = x - wet
    else:
        out = (1.0 - mix) * x + mix * wet
    if mono:
        out = out[:, 0]
    if return_reduction:
        return out, core, np.concatenate(red_grid, axis=1)
    return out
