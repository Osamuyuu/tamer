"""Reference model of the Tamer plugin (streaming, same framing/latency as the C++ engine).

Built on the prototype in tamer_dsp.py; with default parameters it reproduces that prototype exactly.
Adds: Q (= sharpness), Sensitivity, Mix, Output, Threshold/Slope (level floor), amount-curve nodes,
stereo Link % and Mid/Side, Auto Gain, sensitivity-curve nodes (per-frequency Sensitivity offset), an
external sidechain (detection on the sidechain, cuts on the main input; Listen outputs the sidechain),
Process (cut only one of the two channels) and the input guard (NaN / Inf / absurd samples are silence).
tests/ci_parity.py checks the built plug-in against this model.

Streaming framing (identical in C++):
  hop H = N/4, frame j uses input [(j+1)H-N, (j+1)H), latency = N samples.
  output block j+1 = first H samples of the overlap-add accumulator after frame j, / 1.5.
"""
from __future__ import annotations

import copy
from dataclasses import dataclass, field

import numpy as np

from tamer_dsp import (EPS, HG_K, RAMP_DB, fft_size_for, gauss_smooth_matrix,
                       gauss_smooth_matrix_warped, grid_to_lin_matrix, hann_periodic,
                       harmonic_spacing, lin_to_grid_matrix, make_grid, narrow_sigma_with_floor,
                       sigma_bank, wide_sigma_hz)

HIGHCUT_DEFAULT = 16000.0 * 2.0 ** (1.0 / 6.0)   # == approved range: full to 16 kHz, zero at 20.16 kHz
DET_TAU_MS = 10.0
HG_THR = 0.055
VALLEY_DB = 3.0
FLOOR_RAMP_DB = 12.0

# auto gain: slow K-weighted loudness match of the (mixed) output to the dry input
AG_BLOCK = 256
AG_TAU_S = 2.0
AG_GATE_LUFS = -60.0
AG_MAX_DB = 12.0


def ola_norm(N: int, hop: int) -> float:
    """1 / sum of Hann^2 over the overlapping frames (= 0.375 * N / hop for N / hop >= 3)."""
    return 1.0 / (0.375 * N / hop)


def k_weighting(fs: float):
    """K-weighting (BS.1770 style) as two RBJ biquads: high shelf +4 dB @1.5 kHz, high pass 38 Hz."""
    A = 10 ** (4.0 / 40.0)
    w0 = 2 * np.pi * 1500.0 / fs
    alpha = np.sin(w0) / (2 * (1 / np.sqrt(2)))
    cw, sA = np.cos(w0), np.sqrt(A)
    b = np.array([A * ((A + 1) + (A - 1) * cw + 2 * sA * alpha), -2 * A * ((A - 1) + (A + 1) * cw),
                  A * ((A + 1) + (A - 1) * cw - 2 * sA * alpha)])
    a = np.array([(A + 1) - (A - 1) * cw + 2 * sA * alpha, 2 * ((A - 1) - (A + 1) * cw),
                  (A + 1) - (A - 1) * cw - 2 * sA * alpha])
    shelf = (b / a[0], a / a[0])
    w0 = 2 * np.pi * 38.0 / fs
    alpha = np.sin(w0) / (2 * 0.5)
    cw = np.cos(w0)
    b = np.array([(1 + cw) / 2, -(1 + cw), (1 + cw) / 2])
    a = np.array([1 + alpha, -2 * cw, 1 - alpha])
    hp = (b / a[0], a / a[0])
    return shelf, hp


def default_nodes():
    return [
        dict(on=True, type="lowcut", freq=1200.0, amt=100.0, width=1.0),
        dict(on=True, type="highcut", freq=HIGHCUT_DEFAULT, amt=100.0, width=1.0 / 3.0),
        dict(on=False, type="bell", freq=500.0, amt=100.0, width=1.0),
        dict(on=False, type="bell", freq=2000.0, amt=100.0, width=1.0),
        dict(on=False, type="bell", freq=5000.0, amt=100.0, width=1.0),
        dict(on=False, type="bell", freq=10000.0, amt=100.0, width=1.0),
    ]


def default_sens_nodes():
    return [dict(on=False, type="bell", freq=f, amt=30.0, width=1.0) for f in (1000.0, 2500.0, 5000.0, 10000.0)]


@dataclass
class PluginParams:
    depth: float = 6.0        # dB 0..20
    sens: float = 50.0        # % 0..100
    q: float = 50.0           # % 0..100 (detection/cut narrowness)
    attack: float = 5.0       # ms
    release: float = 80.0     # ms
    thresh: float = -90.0     # dB (level floor at 1 kHz)
    slope: float = 0.0        # dB/oct (floor tilt, pivot 1 kHz)
    mix: float = 100.0        # %
    output: float = 0.0       # dB
    delta: bool = False
    bypass: bool = False
    ms: bool = False
    link: float = 100.0       # %
    auto_gain: bool = False
    nodes: list = field(default_factory=default_nodes)
    sidechain: bool = False   # detect on the sidechain input
    sc_listen: bool = False   # output the sidechain (only while sidechain is on)
    sens_nodes: list = field(default_factory=default_sens_nodes)
    target: int = 0           # Process: 0 both channels, 1 only the first (L / Mid), 2 only the second (R / Side)


BAD_SAMPLE = 2.0 ** 24        # at and above this magnitude (+144 dBFS), and NaN / Inf, an input sample is silence


def clean_input(x: np.ndarray) -> np.ndarray:
    x = np.asarray(x, dtype=float)
    with np.errstate(invalid="ignore"):
        ok = np.isfinite(x) & (np.abs(x) < BAD_SAMPLE)
    return np.where(ok, x, 0.0)


def threshold_from_sens(sens: float) -> float:
    return 0.5 + 5.5 * (1.0 - np.clip(sens, 0, 100) / 100.0)


def node_weight(g: np.ndarray, nodes) -> np.ndarray:
    W = np.ones_like(g, dtype=float)
    gg = np.maximum(g, 1.0)
    for n in nodes:
        if not n["on"]:
            continue
        w = max(float(n["width"]), 0.05)
        x = np.log2(gg / n["freq"])
        if n["type"] == "lowcut":
            a = np.clip((x + w / 2) / w, 0, 1)
            W = W * (0.5 * (1 - np.cos(np.pi * a)))
        elif n["type"] == "highcut":
            a = np.clip((x + w / 2) / w, 0, 1)
            W = W * (0.5 * (1 + np.cos(np.pi * a)))
        else:
            s = w / 2.3548
            W = W * (1 + (n["amt"] / 100.0 - 1) * np.exp(-0.5 * (x / s) ** 2))
    return np.clip(W, 0.0, 2.0)


def sens_offset(g: np.ndarray, nodes) -> np.ndarray:
    """Sensitivity curve: sum of node offsets in % (bell / lowshelf / highshelf), clipped to [-100, 100]."""
    off = np.zeros_like(g, dtype=float)
    gg = np.maximum(g, 1.0)
    for n in nodes:
        if not n["on"]:
            continue
        w = max(float(n["width"]), 0.05)
        x = np.log2(gg / n["freq"])
        if n["type"] == "lowshelf":
            a = np.clip((x + w / 2) / w, 0, 1)
            shape = 0.5 * (1 + np.cos(np.pi * a))
        elif n["type"] == "highshelf":
            a = np.clip((x + w / 2) / w, 0, 1)
            shape = 0.5 * (1 - np.cos(np.pi * a))
        else:
            s = w / 2.3548
            shape = np.exp(-0.5 * (x / s) ** 2)
        off = off + n["amt"] * shape
    return np.clip(off, -100.0, 100.0)


class Kernels:
    """Everything that depends only on (fs, q)."""

    def __init__(self, fs: float, q: float):
        self.fs = float(fs)
        self.N = fft_size_for(fs)
        self.H = self.N // 4
        self.nb = self.N // 2 + 1
        self.bin_f = np.arange(self.nb) * self.fs / self.N
        self.win = hann_periodic(self.N)
        self.pscale = (2.0 / self.win.sum()) ** 2
        self.g = make_grid(self.fs, self.N)
        self.A = lin_to_grid_matrix(self.bin_f, self.g)
        self.B = grid_to_lin_matrix(self.bin_f, self.g)
        gf = np.maximum(self.g, 1.0)
        self.sig_bank = sigma_bank(q)
        self.Kn, self.Kw = [], []
        for sfl in self.sig_bank:
            sn = narrow_sigma_with_floor(gf, q, sfl)
            sw = wide_sigma_hz(gf, sn)
            self.Kn.append(gauss_smooth_matrix(self.g, sn))
            self.Kw.append(gauss_smooth_matrix_warped(self.g, sw))


class Detector:
    def __init__(self, K: Kernels):
        self.K = K
        self.s = None
        self.r = np.zeros(len(K.g))

    def process(self, P: np.ndarray, c: dict) -> np.ndarray:
        """P: (nb,) power of this frame. c: per-block constants. Returns R on grid (dB)."""
        K = self.K
        self.s = P.copy() if self.s is None else c["det_a"] * self.s + (1 - c["det_a"]) * P
        f0, pk = harmonic_spacing(P[:, None], K.fs, K.N)
        need = HG_K * f0[0] if pk[0] > HG_THR else 0.0
        b = int(np.clip(np.searchsorted(K.sig_bank, need, side="left"), 0, len(K.sig_bank) - 1))
        Pg = K.A @ self.s
        Sn = 10.0 * np.log10(K.Kn[b] @ Pg + EPS)
        sw0 = K.Kw[b] @ Sn
        Sw = K.Kw[b] @ np.maximum(Sn, sw0 - VALLEY_DB)
        E = Sn - Sw
        u = np.clip((E - c["T"]) / RAMP_DB, 0, 1)
        Epos = np.maximum(E, 0.0)
        R = np.minimum(c["depth"] * u * u * (3 - 2 * u), Epos)
        fl = np.clip((Sn - c["floor"]) / FLOOR_RAMP_DB, 0, 1)
        fl = fl * fl * (3 - 2 * fl)
        R = np.minimum(R * c["W"] * fl, Epos)
        coef = np.where(R > self.r, c["aa"], c["ar"])
        self.r = self.r + (R - self.r) * coef
        self.last_Sn = Sn
        return self.r


class Engine:
    def __init__(self, fs: float, nch: int, p: PluginParams):
        self.p = copy.deepcopy(p)
        self.K = Kernels(fs, p.q)
        self.nch = nch
        self.hop = self.K.H                      # N / 4

    def consts(self):
        K, p = self.K, self.p
        hop_s = self.hop / K.fs
        return dict(
            depth=max(p.depth, 0.0), T=threshold_from_sens(p.sens + sens_offset(K.g, p.sens_nodes)),
            aa=1 - np.exp(-hop_s / max(p.attack, 0.01) * 1000.0),
            ar=1 - np.exp(-hop_s / max(p.release, 0.01) * 1000.0),
            det_a=np.exp(-hop_s / DET_TAU_MS * 1000.0),
            W=node_weight(K.g, p.nodes),
            floor=p.thresh - p.slope * np.log2(np.maximum(K.g, 20.0) / 1000.0),
        )

    def process(self, x: np.ndarray, sc: np.ndarray | None = None, return_red: bool = False):
        """x: (n, ch). sc: optional sidechain (n', 1 or 2), zero-padded / cut to n; None = not connected.
        Streaming emulation; returns y (n, ch) exactly as the plugin outputs it (latency N),
        optionally the per-frame mean grid reduction applied (frames, G)."""
        K, p = self.K, self.p
        N, H = K.N, self.hop
        norm = ola_norm(N, H)
        x = clean_input(x)
        n, ch = x.shape
        ms = p.ms and ch == 2
        xp = np.stack([(x[:, 0] + x[:, 1]) * 0.5, (x[:, 0] - x[:, 1]) * 0.5], 1) if ms else x
        # sidechain mapped onto the main layout: mono into stereo feeds both, stereo into mono is summed
        scm = np.zeros((n, ch))
        if sc is not None:
            sc = clean_input(sc)
            if sc.ndim == 1:
                sc = sc[:, None]
            L = min(len(sc), n)
            if ch == 2:
                scm[:L] = sc[:L, :2] if sc.shape[1] >= 2 else np.repeat(sc[:L, :1], 2, axis=1)
            else:
                scm[:L, 0] = sc[:L, 0] if sc.shape[1] == 1 else 0.5 * (sc[:L, 0] + sc[:L, 1])
        scp = np.stack([(scm[:, 0] + scm[:, 1]) * 0.5, (scm[:, 0] - scm[:, 1]) * 0.5], 1) if ms else scm
        c = self.consts()
        link = np.clip(p.link, 0, 100) / 100.0
        shared = Detector(K)
        own = [Detector(K) for _ in range(ch)] if (ch == 2 and link < 1.0) else None
        inbuf = np.zeros((N, ch))
        scbuf = np.zeros((N, ch))
        acc = np.zeros((N, ch))
        outfifo = np.zeros((H, ch))
        wet = np.zeros((n, ch))
        nblk = int(np.ceil(n / H))
        xpad = np.zeros((nblk * H, ch))
        xpad[:n] = xp
        scpad = np.zeros((nblk * H, ch))
        scpad[:n] = scp
        reds = []
        for j in range(nblk):
            s0 = j * H
            m = min(H, n - s0)
            wet[s0:s0 + m] = outfifo[:m]
            inbuf = np.concatenate([inbuf[H:], xpad[s0:s0 + H]])
            scbuf = np.concatenate([scbuf[H:], scpad[s0:s0 + H]])
            X = np.fft.rfft(inbuf * K.win[:, None], axis=0)          # (nb, ch)
            D = np.fft.rfft(scbuf * K.win[:, None], axis=0) if p.sidechain else X
            P = (np.abs(D) ** 2) * K.pscale                          # detection power
            Rs = shared.process(P.mean(axis=1), c)
            Rch = []
            for ci in range(ch):
                if own is not None:
                    Rc = link * Rs + (1 - link) * own[ci].process(P[:, ci], c)
                else:
                    Rc = Rs
                Rch.append(Rc)
            if ch == 2 and p.target in (1, 2):
                Rch[2 - p.target] = np.zeros_like(Rs)      # Process: the other channel passes uncut
            if return_red:
                reds.append(Rch[p.target - 1] if (ch == 2 and p.target in (1, 2)) else np.mean(Rch, axis=0))
            for ci in range(ch):
                gk = 10.0 ** (-(K.B @ Rch[ci]) / 20.0)
                yf = np.fft.irfft(X[:, ci] * gk, n=N) * K.win
                acc[:, ci] += yf
            outfifo = acc[:H].copy() * norm
            acc = np.concatenate([acc[H:], np.zeros((H, ch))])
        if ms:
            wet = np.stack([wet[:, 0] + wet[:, 1], wet[:, 0] - wet[:, 1]], 1)
        dry = np.zeros_like(x)
        dry[N:] = x[:n - N]
        scd = np.zeros_like(x)
        scd[N:] = scm[:n - N]
        mix = np.clip(p.mix, 0, 100) / 100.0
        g_out = 10.0 ** (p.output / 20.0)
        mixed = (1 - mix) * dry + mix * wet
        self.auto_gain_curve = self.auto_gain(dry, mixed)
        if p.bypass:
            y = dry
        elif p.sidechain and p.sc_listen:
            y = scd
        elif p.delta:
            y = mix * (dry - wet) * g_out
        else:
            g = self.auto_gain_curve[:, None] if p.auto_gain else 1.0
            y = mixed * g * g_out
        if return_red:
            return y, np.array(reds)
        return y

    def auto_gain(self, dry: np.ndarray, mixed: np.ndarray) -> np.ndarray:
        """Per-sample linear gain that slowly matches the K-weighted loudness of `mixed` to `dry`.
        Block-causal: the gain for block b ramps linearly to the target computed after block b-1."""
        from scipy.signal import lfilter
        fs = self.K.fs
        (bs, as_), (bh, ah) = k_weighting(fs)
        kd = lfilter(bh, ah, lfilter(bs, as_, dry, axis=0), axis=0)
        km = lfilter(bh, ah, lfilter(bs, as_, mixed, axis=0), axis=0)
        pd = (kd ** 2).sum(axis=1)
        pm = (km ** 2).sum(axis=1)
        n = len(pd)
        a = 1.0 - np.exp(-AG_BLOCK / (fs * AG_TAU_S))
        g = np.empty(n)
        ag, step, PD, PM, tgt_db, valid = 1.0, 0.0, 0.0, 0.0, 0.0, False
        for b0 in range(0, n, AG_BLOCK):
            L = min(AG_BLOCK, n - b0)
            g[b0:b0 + L] = ag + step * np.arange(L)
            ag = ag + step * L
            if L < AG_BLOCK:
                break
            msD = pd[b0:b0 + L].mean()
            msM = pm[b0:b0 + L].mean()
            if -0.691 + 10 * np.log10(msD + 1e-30) > AG_GATE_LUFS:
                PD += a * (msD - PD)
                PM += a * (msM - PM)
                valid = True
            if valid and PM > 0:
                tgt_db = float(np.clip(10 * np.log10(PD / PM), 0.0, AG_MAX_DB))
            step = (10 ** (tgt_db / 20) - ag) / AG_BLOCK
        return g
