"""CI parity test: the built plug-in, hosted by TamerHost, must produce the same audio as the
Python reference model (reference/tamer_ref.py). Uses synthetic signals only.

usage: python tests/ci_parity.py <TamerHost executable> <Tamer.vst3 | Tamer.component> <work dir>
exit code 0 = all cases pass
"""
import math
import os
import subprocess
import sys

import numpy as np
import soundfile as sf
from scipy.signal import iirpeak, lfilter

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "reference"))
from tamer_ref import Engine, PluginParams, default_nodes, default_sens_nodes  # noqa: E402

HOST, PLUGIN, WORK = (os.path.abspath(a) for a in sys.argv[1:4])
os.makedirs(WORK, exist_ok=True)


# ---------------------------------------------------------------- signals
def pink(n, rng):
    return lfilter([0.049922035, -0.095993537, 0.050612699, -0.004408786],
                   [1, -2.494956002, 2.017265875, -0.522189400], rng.standard_normal(n))


def synth_voice(fs, seconds, seed):
    """Voice-like test signal: harmonic source with gliding pitch through formant resonators,
    a harsh fixed resonance, sibilant noise bursts and a low noise floor."""
    rng = np.random.default_rng(seed)
    n = int(fs * seconds)
    t = np.arange(n) / fs
    f0 = 240 + 60 * np.sin(2 * np.pi * 0.3 * t) + 15 * np.sin(2 * np.pi * 5.5 * t)
    ph = 2 * np.pi * np.cumsum(f0) / fs
    src = sum(np.sin(k * ph) / k for k in range(1, 40))
    v = 0.3 * src
    for fc, q, g in [(800, 4, 1.0), (1700, 6, 0.6), (3200, 12, 1.2)]:
        b, a = iirpeak(fc, q, fs)
        v = v + g * lfilter(b, a, src)
    env = 0.5 * (1 - np.cos(2 * np.pi * np.clip((t % 0.6) / 0.45, 0, 1)))
    v = v * env
    b, a = iirpeak(7000, 2, fs)
    sib = lfilter(b, a, rng.standard_normal(n))
    sib_env = np.clip(np.sin(np.pi * np.clip(((t % 1.2) - 0.85) / 0.3, 0, 1)), 0, 1)
    x = v / np.max(np.abs(v)) * 0.5 + 0.12 * sib / np.std(sib) * sib_env
    x = x + 10 ** (-70 / 20) * pink(n, rng) / 0.05
    return x / np.max(np.abs(x)) * 0.7


def stereo_of(x, fs):
    """Second channel: slightly delayed / darker copy (binaural-ish level and time differences)."""
    d = int(0.0004 * fs)
    r = np.concatenate([np.zeros(d), x[:-d]])
    r = lfilter([0.75, 0.25], [1.0], r) * 0.8
    return np.stack([x, r], 1)


def noise_resonance(fs, seconds, seed):
    rng = np.random.default_rng(seed)
    p = pink(int(fs * seconds), rng)
    b, a = iirpeak(3150, 8, fs)
    y = p + 4.0 * lfilter(b, a, p)
    return y / np.max(np.abs(y)) * 0.5


# ---------------------------------------------------------------- normalised parameter values
def lin(v, lo, hi):
    return (v - lo) / (hi - lo)


def skew(v, lo, hi, centre):
    s = math.log(0.5) / math.log((centre - lo) / (hi - lo))
    return ((v - lo) / (hi - lo)) ** s


def logr(v, lo, hi):
    return math.log(v / lo) / math.log(hi / lo)


def norm_args(p: PluginParams, base: PluginParams = PluginParams()):
    """Host arguments ("Name=@normalised") for every parameter that differs from the defaults."""
    args = []
    table = [("Depth", "depth", lambda v: lin(v, 0, 20)), ("Sensitivity", "sens", lambda v: lin(v, 0, 100)),
             ("Q", "q", lambda v: lin(v, 0, 100)), ("Attack", "attack", lambda v: skew(v, 0.5, 50, 5)),
             ("Release", "release", lambda v: skew(v, 10, 500, 80)), ("Threshold", "thresh", lambda v: lin(v, -120, 0)),
             ("Slope", "slope", lambda v: lin(v, 0, 12)), ("Mix", "mix", lambda v: lin(v, 0, 100)),
             ("Output", "output", lambda v: lin(v, -12, 12)), ("Link", "link", lambda v: lin(v, 0, 100))]
    for name, attr, f in table:
        if getattr(p, attr) != getattr(base, attr):
            args.append(f"{name}=@{f(getattr(p, attr)):.10f}")
    for name, attr in [("Delta", "delta"), ("Bypass", "bypass"), ("Auto Gain", "auto_gain")]:
        if getattr(p, attr) != getattr(base, attr):
            args.append(f"{name}=@{1.0 if getattr(p, attr) else 0.0}")
    if p.ms != base.ms:
        args.append(f"Stereo Mode=@{1.0 if p.ms else 0.0}")
    for name, attr in [("Sidechain", "sidechain"), ("SC Listen", "sc_listen")]:
        if getattr(p, attr) != getattr(base, attr):
            args.append(f"{name}=@{1.0 if getattr(p, attr) else 0.0}")
    stypes = {"bell": 0, "lowshelf": 1, "highshelf": 2}
    for i, (n, d) in enumerate(zip(p.sens_nodes, base.sens_nodes)):
        pre = f"Sens Node {i + 1} "
        if n["on"] != d["on"]:
            args.append(pre + f"On=@{1.0 if n['on'] else 0.0}")
        if n["type"] != d["type"]:
            args.append(pre + f"Type=@{stypes[n['type']] / 2.0}")
        if n["freq"] != d["freq"]:
            args.append(pre + f"Freq=@{logr(n['freq'], 20, 20000):.10f}")
        if n["amt"] != d["amt"]:
            args.append(pre + f"Amount=@{lin(n['amt'], -100, 100):.10f}")
        if n["width"] != d["width"]:
            args.append(pre + f"Width=@{skew(n['width'], 0.1, 4.0, 1.0):.10f}")
    types = {"bell": 0, "lowcut": 1, "highcut": 2}
    for i, (n, d) in enumerate(zip(p.nodes, base.nodes)):
        pre = f"Node {i + 1} "
        if n["on"] != d["on"]:
            args.append(pre + f"On=@{1.0 if n['on'] else 0.0}")
        if n["type"] != d["type"]:
            args.append(pre + f"Type=@{types[n['type']] / 2.0}")
        if n["freq"] != d["freq"]:
            args.append(pre + f"Freq=@{logr(n['freq'], 20, 20000):.10f}")
        if n["amt"] != d["amt"]:
            args.append(pre + f"Amount=@{lin(n['amt'], 0, 200):.10f}")
        if n["width"] != d["width"]:
            args.append(pre + f"Width=@{skew(n['width'], 0.1, 4.0, 1.0):.10f}")
    return args


def custom(ms=True, link=30.0, auto_gain=False):
    nodes = default_nodes()
    nodes[0]["freq"] = 1500.0
    nodes[2].update(on=True, type="bell", freq=3500.0, amt=170.0, width=0.7)
    return PluginParams(depth=10.0, sens=70.0, q=75.0, attack=2.0, release=200.0, mix=80.0, output=-3.0,
                        thresh=-70.0, slope=4.5, ms=ms, link=link, auto_gain=auto_gain, nodes=nodes)


def sens_bell():
    sn = default_sens_nodes()
    sn[0].update(on=True, type="bell", freq=3150.0, amt=40.0, width=1.0)
    return sn


def sens_shelves():
    sn = default_sens_nodes()
    sn[1].update(on=True, type="highshelf", freq=5000.0, amt=30.0, width=1.0)
    sn[2].update(on=True, type="lowshelf", freq=400.0, amt=-40.0, width=1.5)
    return sn


def with_(p: PluginParams, **kw) -> PluginParams:
    for k, v in kw.items():
        setattr(p, k, v)
    return p


# ---------------------------------------------------------------- cases
voice44 = synth_voice(44100, 10, 1)
voice48 = synth_voice(48000, 10, 2)
inputs = {
    "voice_m44": (voice44[:, None], 44100),
    "voice_s48": (stereo_of(voice48, 48000), 48000),
    "voice_s44": (stereo_of(voice44, 44100), 44100),
    "noise_m44": (noise_resonance(44100, 6, 3)[:, None], 44100),
    "voice_m48": (voice48[:, None], 48000),
    # sidechain sources (different material from the main input)
    "scnoise_m44": (noise_resonance(44100, 10, 5)[:, None], 44100),
    "scvoice_s48": (stereo_of(synth_voice(48000, 10, 7), 48000), 48000),
}
for name, (x, fs) in inputs.items():
    sf.write(os.path.join(WORK, name + ".wav"), x.astype(np.float32), fs, subtype="FLOAT")

CASES = [
    ("defaults, mono 44.1k", "voice_m44", PluginParams()),
    ("defaults, stereo 48k", "voice_s48", PluginParams()),
    ("custom (M/S, link 30, Q 75, bell, thresh/slope), stereo 48k", "voice_s48", custom()),
    ("custom, mono 44.1k", "voice_m44", custom(ms=False, link=100.0)),
    ("auto gain on, stereo 44.1k", "voice_s44", PluginParams(auto_gain=True)),
    ("auto gain on + custom, stereo 48k", "voice_s48", custom(auto_gain=True)),
    ("delta, mix 70, mono 48k", "voice_m48", PluginParams(delta=True, mix=70.0)),
    ("bypass, stereo 44.1k", "voice_s44", PluginParams(bypass=True)),
    ("depth 12 on noise + resonance, mono 44.1k", "noise_m44", PluginParams(depth=12.0)),
    # 1.3: sensitivity curve
    ("sens curve: bell +40 % @3.15k, noise + resonance, mono 44.1k", "noise_m44",
     PluginParams(depth=8.0, sens_nodes=sens_bell())),
    ("sens curve: high shelf +30 / low shelf -40, stereo 48k", "voice_s48", PluginParams(sens_nodes=sens_shelves())),
    # 1.3: external sidechain
    ("sidechain: noise SC detects, voice main, mono 44.1k", "voice_m44",
     PluginParams(sidechain=True, depth=10.0), "scnoise_m44"),
    ("sidechain: stereo SC, M/S, link 30, custom, stereo 48k", "voice_s48",
     with_(custom(ms=True, link=30.0), sidechain=True), "scvoice_s48"),
    ("sidechain: mono SC into stereo main, 44.1k", "voice_s44", PluginParams(sidechain=True), "scnoise_m44"),
    ("sidechain: stereo SC into mono main + sens bell, 48k", "voice_m48",
     PluginParams(sidechain=True, sens_nodes=sens_bell()), "scvoice_s48"),
    ("sidechain Listen, stereo 44.1k", "voice_s44", PluginParams(sidechain=True, sc_listen=True), "scnoise_m44"),
    ("sidechain on, nothing connected, mono 48k", "voice_m48", PluginParams(sidechain=True)),
    ("Listen while sidechain is off does nothing, mono 44.1k", "voice_m44", PluginParams(sc_listen=True), "scnoise_m44"),
]

fails = 0
for i, (title, base, p, *rest) in enumerate(CASES):
    scn = rest[0] if rest else None
    inp = os.path.join(WORK, base + ".wav")
    out = os.path.join(WORK, f"{base}_out{i}.wav")
    sc_args = ["--sc", os.path.join(WORK, scn + ".wav")] if scn else []
    r = subprocess.run([HOST, PLUGIN, inp, out, "--block", "512", "--random"] + sc_args + norm_args(p),
                       capture_output=True, text=True, timeout=600)
    if r.returncode != 0:
        print(f"[FAIL] {title}: host exit {r.returncode}\n{r.stdout}\n{r.stderr}")
        fails += 1
        continue
    x, fs = sf.read(inp, dtype="float64", always_2d=True)
    y, _ = sf.read(out, dtype="float64", always_2d=True)
    scx = sf.read(os.path.join(WORK, scn + ".wav"), dtype="float64", always_2d=True)[0] if scn else None
    ref = Engine(fs, x.shape[1], p).process(x, sc=scx)
    d = np.abs(y - ref)
    peak = max(np.max(np.abs(ref)), 1e-12)
    worst = 20 * np.log10(max(d.max(), 1e-30) / peak)
    finite = np.all(np.isfinite(y))
    ok = finite and worst < -60.0
    fails += 0 if ok else 1
    fmt = [l for l in r.stdout.splitlines() if l.startswith("format:")]
    print(f"[{'OK  ' if ok else 'FAIL'}] {title:62s} max err {worst:7.1f} dB re peak"
          f"{'' if finite else ' NON-FINITE'}  ({fmt[0] if fmt else ''})")
print("ALL OK" if fails == 0 else f"{fails} FAILED")
sys.exit(1 if fails else 0)
