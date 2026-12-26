"""CI parity test: the built plug-in, hosted by TamerHost, must produce the same audio as the
Python reference model (reference/tamer_ref.py). Uses synthetic signals only.
After the parity cases come checks the reference model has no say in: the same render twice gives the same
file, Q changes in offline and real-time renders, reset(), a stereo-mode switch in the middle, state save / restore,
a state saved by 1.3.2; and sample rates below 8 kHz against the reference model (VST3 only).

usage: python tests/ci_parity.py <TamerHost executable> <Tamer.vst3 | Tamer.component> <work dir>
exit code 0 = all cases pass
"""
import math
import os
import re
import shutil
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
    if p.target != base.target:
        args.append(f"Process=@{p.target / 2.0}")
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
def with_bad_samples(x, at):
    """A burst of NaN / Inf / absurdly large samples (a broken plug-in upstream)."""
    y = x.copy()
    y[at:at + 48] = np.nan
    y[at + 48:at + 64] = np.inf
    y[at + 64] = -np.inf
    y[at + 65] = 1.0e25
    return y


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
    # 1.4: higher sample rates (FFT 4096 / 8192)
    "voice_s96": (stereo_of(synth_voice(96000, 4, 11), 96000), 96000),
    "voice_m88": (synth_voice(88200, 4, 12)[:, None], 88200),
    "voice_m192": (synth_voice(192000, 3, 13)[:, None], 192000),
}
# 1.4: bad samples at the inputs
inputs["voicenan_s44"] = (with_bad_samples(inputs["voice_s44"][0], 3 * 44100), 44100)
inputs["scnoisenan_m44"] = (with_bad_samples(inputs["scnoise_m44"][0], 2 * 44100), 44100)
# 1.4: L == R, for the stereo-mode switch
inputs["voice_d44"] = (np.repeat(voice44[:4 * 44100, None], 2, axis=1), 44100)
# 1.4: sample rates no audio interface runs at (below 8 kHz the harmonic guard used to read past the spectrum)
def low_rate_signal(fs, seconds, seed):
    rng = np.random.default_rng(seed)
    t = np.arange(int(fs * seconds)) / fs
    y = 0.2 * pink(len(t), rng) + sum(np.sin(2 * np.pi * f * t) / k for k, f in enumerate([200, 400, 600, 900], 1))
    return y / np.max(np.abs(y)) * 0.5


inputs["voice_m6"] = (low_rate_signal(6000, 3, 14)[:, None], 6000)
inputs["voice_m3"] = (low_rate_signal(3000, 3, 15)[:, None], 3000)
for name, (x, fs) in inputs.items():
    sf.write(os.path.join(WORK, name + ".wav"), x.astype(np.float32), fs, subtype="FLOAT")

RANDOM = ["--block", "512", "--random"]

# (title, input, parameters, sidechain input or None, options)
#   options: block = host block arguments, late = parameter names set right before the render (--late)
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
    # 1.4: NaN / Inf / absurd samples at the inputs are silence and leave nothing behind
    ("bad samples in the input, stereo 44.1k", "voicenan_s44", PluginParams()),
    ("bad samples in the input, bypassed, stereo 44.1k", "voicenan_s44", PluginParams(bypass=True)),
    ("bad samples in the sidechain, mono 44.1k", "voice_m44", PluginParams(sidechain=True, depth=10.0),
     "scnoisenan_m44"),
    # 1.4: Process (only one channel is cut)
    ("Process Mid only, M/S, link 30, custom, stereo 48k", "voice_s48", with_(custom(ms=True, link=30.0), target=1)),
    ("Process Right only, L/R, link 0, stereo 44.1k", "voice_s44", PluginParams(link=0.0, target=2, depth=10.0)),
    ("Process Mid only + sidechain, M/S, stereo 48k", "voice_s48",
     PluginParams(ms=True, target=1, sidechain=True, depth=10.0), "scvoice_s48"),
    ("Process Side only, M/S, link 100, stereo 44.1k", "voice_s44", PluginParams(ms=True, target=2, depth=10.0)),
    ("Process set on a mono track changes nothing, mono 44.1k", "voice_m44", PluginParams(target=2)),
    # 1.4: an offline render started right after a Q change uses the new Q from the first sample
    ("Q changed right before an offline render, mono 44.1k", "voice_m44", PluginParams(q=85.0, depth=10.0), None,
     dict(late=["Q"])),
    # 1.4: block sizes that are not a multiple of the hop, real-time mode (with Q held this is the same audio as an
    # offline render; a Q change in real time, which goes through the background builder, is checked further down),
    # higher sample rates
    ("custom, fixed blocks of 300, stereo 48k", "voice_s48", custom(), None, dict(block=["--block", "300"])),
    ("defaults, fixed blocks of 4096, mono 44.1k", "voice_m44", PluginParams(), None, dict(block=["--block", "4096"])),
    ("defaults, real-time mode, stereo 44.1k", "voice_s44", PluginParams(), None, dict(block=RANDOM + ["--realtime"])),
    ("defaults, stereo 96k (FFT 4096)", "voice_s96", PluginParams()),
    ("custom, stereo 96k, fixed blocks of 300", "voice_s96", custom(), None, dict(block=["--block", "300"])),
    ("auto gain + depth 10, mono 88.2k", "voice_m88", PluginParams(auto_gain=True, depth=10.0)),
    ("depth 10, mono 192k (FFT 8192)", "voice_m192", PluginParams(depth=10.0)),
]

fails = 0
total = 0


def host(inp, out, extra, timeout=180):
    cmd = [HOST, PLUGIN, inp, out] + extra
    try:
        return subprocess.run(cmd, capture_output=True, encoding="utf-8", errors="replace", timeout=timeout)
    except subprocess.TimeoutExpired:       # one failed check, and the others still run
        report(False, f"host did not exit within {timeout} s", " ".join(extra))
        return subprocess.CompletedProcess(cmd, 124, "", "")


def report(ok, title, detail=""):
    global fails, total
    total += 1
    fails += 0 if ok else 1
    print(f"[{'OK  ' if ok else 'FAIL'}] {title:62s} {detail}", flush=True)
    return ok


def wav(name):
    return os.path.join(WORK, name + ".wav")


def read(path):
    return sf.read(path, dtype="float64", always_2d=True)[0]


def db(v, ref=1.0):
    return 20 * np.log10(max(v, 1e-30) / max(ref, 1e-30))


for i, (title, base, p, *rest) in enumerate(CASES):
    scn = rest[0] if rest else None
    opts = rest[1] if len(rest) > 1 else {}
    inp = wav(base)
    out = os.path.join(WORK, f"{base}_out{i}.wav")
    sc_args = ["--sc", wav(scn)] if scn else []
    args, late = [], []
    for a in norm_args(p):
        if a.split("=")[0] in opts.get("late", []):
            late += ["--late", a]
        else:
            args.append(a)
    r = host(inp, out, opts.get("block", RANDOM) + sc_args + args + late)
    if r.returncode != 0:
        report(False, title, f"host exit {r.returncode}\n{r.stdout[-600:]}\n{r.stderr[-300:]}")
        continue
    x, fs = sf.read(inp, dtype="float64", always_2d=True)
    y = read(out)
    scx = read(wav(scn)) if scn else None
    ref = Engine(fs, x.shape[1], p).process(x, sc=scx)
    finite = bool(np.all(np.isfinite(y)))
    d = np.abs(np.where(np.isfinite(y), y, 0.0) - ref)
    peak = max(np.max(np.abs(ref)), 1e-12)
    worst = db(d.max(), peak)
    fmt = [l for l in r.stdout.splitlines() if l.startswith("format:")]
    report(finite and worst < -60.0, title,
           f"max err {worst:7.1f} dB re peak{'' if finite else ' NON-FINITE'}  ({fmt[0] if fmt else ''})")

# ---------------------------------------------------------------- checks without the reference model
IS_VST3 = PLUGIN.lower().rstrip("/\\").endswith(".vst3")


def render(tag, base, extra):
    out = os.path.join(WORK, f"x_{tag}.wav")
    if os.path.exists(out):
        os.remove(out)
    r = host(wav(base), out, extra)
    return r, (read(out) if r.returncode == 0 and os.path.exists(out) else None)


# the same offline render twice is the same file, also while Q changes during the render
for tag, title, extra in [
    ("q_at", "Q changed twice during an offline render: same file twice",
     ["--block", "512", "--at", "44100", "Q=@0.9", "--at", "132300", "Q=@0.15", "Depth=@0.5"]),
    ("q_stress", "Q changed every 7th block, offline: same file twice",
     ["--block", "512", "--stressq", "Depth=@0.5"]),
]:
    ra, a = render(tag + "_a", "voice_s44", extra)
    rb, b = render(tag + "_b", "voice_s44", extra)
    if a is None or b is None:
        report(False, title, f"host exit {ra.returncode} / {rb.returncode}")
    else:
        diff = float(np.max(np.abs(a - b)))
        report(diff == 0.0 and bool(np.all(np.isfinite(a))), title, f"max difference {diff:.3g}")

# ... and the change is really in the render: it is heard one latency after the block it was made in
ra, a = render("q_at_c", "voice_s44", ["--block", "512", "Depth=@0.5"])
rb, b = render("q_at_a2", "voice_s44", ["--block", "512", "--at", "44100", "Q=@0.9", "Depth=@0.5"])
if a is None or b is None:
    report(False, "Q change in an offline render lands on its block", "host failed")
else:
    N = 2048
    first = np.flatnonzero(np.max(np.abs(a - b), axis=1) > 1e-7)
    where = int(first[0]) if len(first) else -1
    report(44100 <= where <= 44100 + N + 4 * 512, "Q change in an offline render lands on its block",
           f"first differing sample {where} (changed at 44100, latency {N})")

# Q automated with a new value every block (a ramp from 1 s to 2 s) in an offline render: the same file twice, and the
# last value is in use afterwards (from 4 s on, the render equals one where Q jumped straight to that value at 2 s)
RAMP = 86
ramp = []
for k in range(RAMP):
    ramp += ["--at", str(44100 + k * 512), f"Q=@{0.2 + 0.6 * k / (RAMP - 1):.4f}"]
ra, a = render("q_ramp_a", "voice_s44", ["--block", "512", "Depth=@0.5"] + ramp)
rb, b = render("q_ramp_b", "voice_s44", ["--block", "512", "Depth=@0.5"] + ramp)
rc, c = render("q_jump", "voice_s44", ["--block", "512", "Depth=@0.5", "--at", str(44100 + (RAMP - 1) * 512), "Q=@0.8000"])
if a is None or b is None or c is None:
    report(False, "Q ramp (new value every block), offline: same file twice",
           f"host exit {ra.returncode} / {rb.returncode} / {rc.returncode}")
else:
    diff = float(np.max(np.abs(a - b)))
    report(diff == 0.0 and bool(np.all(np.isfinite(a))), "Q ramp (new value every block), offline: same file twice",
           f"max difference {diff:.3g}")
    err = db(float(np.max(np.abs(a[4 * 44100:] - c[4 * 44100:]))), float(np.max(np.abs(c))))
    report(err < -100.0, "Q ramp, offline: the last value is in use afterwards",
           f"from 4 s on {err:.1f} dB re peak off a jump to it")

# real time: a Q change reaches the audio through the background builder. The render waits 0.3 s after the block with
# the change (real time would go on meanwhile); from 4 s on it equals an offline render with the same change.
r1, y1 = render("q_rt", "voice_s44", ["--block", "512", "--realtime", "Depth=@0.5", "--at", "44100", "Q=@0.9",
                                      "--wait", "300"])
r0, y0 = render("q_rt_held", "voice_s44", ["--block", "512", "--realtime", "Depth=@0.5"])
rf, yf = render("q_rt_offline", "voice_s44", ["--block", "512", "Depth=@0.5", "--at", "44100", "Q=@0.9"])
if y1 is None or y0 is None or yf is None:
    report(False, "real time: a Q change reaches the audio", f"host exit {r1.returncode} / {r0.returncode} / {rf.returncode}")
else:
    changed = np.flatnonzero(np.max(np.abs(y1 - y0), axis=1) > 1e-7)
    first = int(changed[0]) if len(changed) else -1
    err = db(float(np.max(np.abs(y1[4 * 44100:] - yf[4 * 44100:]))), float(np.max(np.abs(yf))))
    report(first >= 44100 and err < -100.0, "real time: a Q change reaches the audio",
           f"first change at sample {first} (set at 44100), from 4 s on {err:.1f} dB re peak off the offline render")

# a host reset between two passes: nothing of the first pass comes out afterwards. For an Audio Unit this is the
# unit's reset alone; JUCE's VST3 hosting also deactivates and prepares the plug-in again, so for the VST3 it is
# not reset() on its own (tools/TamerUiShot.cpp calls reset() directly)
r, _ = render("reset", "voice_s44", ["--block", "512", "--reset", "Depth=@0.5", "Auto Gain=@1.0"])
tail = [l for l in r.stdout.splitlines() if l.startswith("reset:")]
report(r.returncode == 0 and len(tail) == 1, "reset(): silence in gives silence out",
       tail[0] if tail else f"host exit {r.returncode}")

# stereo mode switched while audio runs (Depth 0, so the output has to stay the delayed input)
for tag, title, extra in [
    ("ms_on", "Stereo Mode L/R -> Mid/Side while running: no burst", ["--at", "66150", "Stereo Mode=@1.0"]),
    ("ms_off", "Stereo Mode Mid/Side -> L/R while running: no burst",
     ["Stereo Mode=@1.0", "--at", "66150", "Stereo Mode=@0.0"]),
]:
    r, y = render(tag, "voice_d44", ["--block", "512", "Depth=@0.0"] + extra)
    if y is None:
        report(False, title, f"host exit {r.returncode}")
        continue
    x = read(wav("voice_d44"))
    N = 2048
    err = float(np.max(np.abs(y[N:] - x[:-N])))
    report(err < 1e-4, title, f"max |out - delayed in| {db(err, np.max(np.abs(x))):.1f} dB re peak")

# Process "Left only": the right channel is the delayed input, untouched
r, y = render("target_left", "voice_s44", RANDOM + ["Process=@0.5", "Depth=@0.6", "Link=@0.0"])
if y is None:
    report(False, "Process Left only: the right channel passes unchanged", f"host exit {r.returncode}")
else:
    x = read(wav("voice_s44"))
    N = 2048
    err = float(np.max(np.abs(y[N:, 1] - x[:-N, 1])))
    cut = float(np.max(np.abs(y[N:, 0] - x[:-N, 0])))
    report(err < 1e-4 and cut > 1e-3, "Process Left only: the right channel passes unchanged",
           f"right {db(err):.1f} dBFS off the input, left changed by up to {db(cut):.1f} dBFS")

# state: save / restore into a second instance
r, _ = render("state", "voice_s44",
              ["--block", "512", "--state"] + norm_args(with_(custom(), target=2, sens_nodes=sens_shelves())))
line = [l for l in r.stdout.splitlines() if l.startswith("state round trip")]
report(r.returncode == 0 and len(line) == 1, "state save / restore round trip",
       line[0] if line else f"host exit {r.returncode}")

if IS_VST3:
    # a state saved by Tamer 1.3.2 (VST3), loaded into an instance where a parameter added in 1.4 is not at
    # its default: what the old state does not know goes back to the default, the rest is what was saved
    OLD_STATE = os.path.join(os.path.dirname(os.path.abspath(__file__)), "data", "state_1.3.2_vst3.bin")
    r, _ = render("oldstate", "voice_s44", ["--block", "512", "--loadstate", OLD_STATE, "Process=@1.0", "Depth=@0.1"])
    vals = {}
    for l in r.stdout.splitlines():
        if l.startswith("param: "):
            k, v = l[7:].split(" = ", 1)
            vals[k] = v.split(" | ")[0]
    want = {"Process": "Both", "Depth": "9.5 dB", "Sensitivity": "62.0 %", "Stereo Mode": "Mid/Side",
            "Sens Node 1 On": "On", "Node 3 Freq": "3.50 kHz", "Link": "30 %", "Auto Gain": "On"}
    bad = [f"{k}: {vals.get(k)} (want {v})" for k, v in want.items() if vals.get(k) != v]
    report(r.returncode == 0 and not bad, "state saved by 1.3.2 loads, Process back to Both", "; ".join(bad))

    # sample rates below 8 kHz, where the harmonic guard's 4 kHz band is above Nyquist: the same audio as the reference
    # model (which reads no further than the spectrum either), three runs each (1.4.0 read past the spectrum: whatever
    # was in memory there, at 3 kHz a crash)
    for base in ["voice_m6", "voice_m3"]:
        x, fs = read(wav(base)), inputs[base][1]
        ref = Engine(fs, x.shape[1], PluginParams(depth=10.0)).process(x)
        ok, detail = True, ""
        for k in range(3):
            r, y = render(f"{base}_{k}", base, ["--block", "512", "Depth=@0.5"])
            if y is None or not np.all(np.isfinite(y)):
                ok, detail = False, f"run {k + 1}: host exit {r.returncode}"
                break
            worst = db(float(np.max(np.abs(y - ref))), max(float(np.max(np.abs(ref))), 1e-12))
            detail = f"max err {worst:7.1f} dB re peak (run {k + 1})"
            if not worst < -60.0:
                ok = False
                break
        report(ok, f"{fs} Hz sample rate: same as the reference model (3 runs)", detail)

# folder and file names in any language
hangul_in, hangul_out = os.path.join(WORK, "한글_입력.wav"), os.path.join(WORK, "한글_출력.wav")
shutil.copyfile(wav("voice_s44"), hangul_in)
if os.path.exists(hangul_out):
    os.remove(hangul_out)
r = host(hangul_in, hangul_out, ["--block", "512"])
r2, y = render("ascii_name", "voice_s44", ["--block", "512"])
same = r.returncode == 0 and os.path.exists(hangul_out) and y is not None and np.array_equal(read(hangul_out), y)
report(same, "a file with a Hangul name: read, written, same audio", f"host exit {r.returncode}")

# an output that cannot be written is an error, not a silent success
r = host(wav("voice_s44"), os.path.join(WORK, "no_such_folder", "out.wav"), ["--block", "512"])
report(r.returncode == 6, "output folder missing: the host says so (exit 6)", f"host exit {r.returncode}")

# the plug-in under test is the version these sources build
with open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "CMakeLists.txt"), encoding="utf-8") as f:
    want = re.search(r"project\(Tamer VERSION ([0-9.]+)\)", f.read()).group(1)
got = [l.split("| version ")[1].split(" ")[0] for l in r.stdout.splitlines() if l.startswith("loaded:") and "| version " in l]
report(got == [want], "the plug-in reports the version in CMakeLists.txt", f"{got} (want {want})")

if IS_VST3:
    # text typed into a host's own field goes through the plug-in's parser
    r, _ = render("typed", "voice_s44",
                  ["--block", "512", "Depth=@0.5", "Threshold=30", "Output=-0.04", "Node 2 Freq=2,5k", "Stereo Mode=mid/side",
                   "--late", "Depth=abc", "--late", "Stereo Mode=x"])
    want = ["  set Depth -> 10.0 dB", "  set Threshold -> -30.0 dB", "  set Output -> 0.0 dB", "  set Node 2 Freq -> 2.50 kHz",
            "  set Stereo Mode -> Mid/Side", "  late set Depth -> 10.0 dB", "  late set Stereo Mode -> Mid/Side"]
    lines = r.stdout.splitlines()
    missing = [w.strip() for w in want if w not in lines]
    report(r.returncode == 0 and not missing, "typed text: no number = no change, Threshold is negative, no -0.0", "missing: " + "; ".join(missing) if missing else "")
    units = [l for l in lines if l.startswith("unit labels:")]
    report(len(units) == 1 and units[0].endswith("value text: 0"), "no parameter shows its unit twice", units[0] if units else "no line")
    # the first number counts, by itself; a comma is a decimal comma unless it separates thousands
    r, _ = render("typed2", "voice_s44",
                  ["--block", "512", "Node 1 Width=0,250", "Node 2 Width=1/2", "Depth=3,500", "Node 1 Freq=1,200", "Node 2 Freq=12k5",
                   "Node 3 Freq=0,850k", "Output=\u20143.5", "Mix=\uff15\uff10\uff05"])
    want = ["  set Node 1 Width -> 0.25 oct", "  set Node 2 Width -> 1.00 oct", "  set Depth -> 3.5 dB", "  set Node 1 Freq -> 1.20 kHz",
            "  set Node 2 Freq -> 12.0 kHz", "  set Node 3 Freq -> 850 Hz", "  set Output -> -3.5 dB", "  set Mix -> 50.0 %"]
    missing = [w.strip() for w in want if w not in r.stdout.splitlines()]
    report(r.returncode == 0 and not missing, "typed text: 0,250 and 1/2 and 1,200 and 12k5", "missing: " + "; ".join(missing) if missing else "")

print(f"{total} checks, " + ("ALL OK" if fails == 0 else f"{fails} FAILED"))
sys.exit(1 if fails else 0)
