"""Starvation test (Windows only): stopping the plug-in's background kernel builder must not stall the host when
the CPU is busy.

The script confines itself to ONE CPU (the processes it starts inherit that) and keeps that CPU busy with a
normal-priority loop. Then it renders 2 s of audio five times. Every render prepares the plug-in more than once
and then removes it, and each of these stops the builder thread. Up to 1.4.0 the builder ran at the lowest
priority and was given 4 s to stop: starved like this it does not get the CPU, every stop waits out the 4 s (a
render takes 5 s and more instead of well under one), the thread is then killed by force, and now and then the
host never exits.

usage: python tests/win_starve.py <TamerHost.exe> <Tamer.vst3> <work dir>
exit code 0 = every run exited within 30 s and the median is at most 3 s

A timing test: run it on its own. On a machine that is busy with other work a slow run proves nothing.
"""
import array
import ctypes
import math
import os
import statistics
import subprocess
import sys
import time
import wave

RUNS = 5
RUN_LIMIT_S = 30.0      # a run that takes longer counts as "never exits" and is killed
MEDIAN_LIMIT_S = 3.0    # at 1.4.0: about 7 s; with the builder at normal priority: well under 1 s

if sys.platform != "win32":
    print("win_starve.py: Windows only, nothing to do on this system")
    sys.exit(0)
if len(sys.argv) != 4:
    sys.exit(__doc__)

HOST, PLUGIN, WORK = (os.path.abspath(a) for a in sys.argv[1:4])
os.makedirs(WORK, exist_ok=True)

k32 = ctypes.WinDLL("kernel32", use_last_error=True)
k32.GetCurrentProcess.restype = ctypes.c_void_p
k32.GetProcessAffinityMask.argtypes = [ctypes.c_void_p, ctypes.POINTER(ctypes.c_size_t), ctypes.POINTER(ctypes.c_size_t)]
k32.SetProcessAffinityMask.argtypes = [ctypes.c_void_p, ctypes.c_size_t]
k32.CreateJobObjectW.restype = ctypes.c_void_p
k32.CreateJobObjectW.argtypes = [ctypes.c_void_p, ctypes.c_wchar_p]
k32.SetInformationJobObject.argtypes = [ctypes.c_void_p, ctypes.c_int, ctypes.c_void_p, ctypes.c_uint32]
k32.AssignProcessToJobObject.argtypes = [ctypes.c_void_p, ctypes.c_void_p]


def write_input(path, fs=44100, seconds=2.0):
    """A harmonic tone with a slow vibrato, stereo, 16 bit: something for the plug-in to work on."""
    samples = array.array("h")
    for i in range(int(fs * seconds)):
        t = i / fs
        ph = 2 * math.pi * 220 * t + 3.0 * math.sin(2 * math.pi * 0.7 * t)
        v = 0.2 * sum(math.sin(k * ph) / k for k in range(1, 9))
        s = int(max(-1.0, min(1.0, v)) * 32767)
        samples.append(s)
        samples.append(s)
    if sys.byteorder != "little":
        samples.byteswap()
    with wave.open(path, "wb") as w:
        w.setnchannels(2)
        w.setsampwidth(2)
        w.setframerate(fs)
        w.writeframes(samples.tobytes())


def end_children_with_this_script():
    """Puts this script into a job that ends all its processes when the script is gone, whichever way it goes
    (also killed from outside): the busy loop and a host that hangs must never be left behind. Best effort; the
    normal paths below stop both themselves."""
    class Basic(ctypes.Structure):
        _fields_ = [("PerProcessUserTimeLimit", ctypes.c_int64), ("PerJobUserTimeLimit", ctypes.c_int64),
                    ("LimitFlags", ctypes.c_uint32), ("MinimumWorkingSetSize", ctypes.c_size_t),
                    ("MaximumWorkingSetSize", ctypes.c_size_t), ("ActiveProcessLimit", ctypes.c_uint32),
                    ("Affinity", ctypes.c_size_t), ("PriorityClass", ctypes.c_uint32),
                    ("SchedulingClass", ctypes.c_uint32)]

    class Extended(ctypes.Structure):
        _fields_ = [("Basic", Basic), ("IoInfo", ctypes.c_uint64 * 6), ("ProcessMemoryLimit", ctypes.c_size_t),
                    ("JobMemoryLimit", ctypes.c_size_t), ("PeakProcessMemoryUsed", ctypes.c_size_t),
                    ("PeakJobMemoryUsed", ctypes.c_size_t)]

    job = k32.CreateJobObjectW(None, None)
    if not job:
        return
    info = Extended()
    info.Basic.LimitFlags = 0x2000                                           # JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE
    if k32.SetInformationJobObject(job, 9, ctypes.byref(info), ctypes.sizeof(info)):   # 9: extended limits
        k32.AssignProcessToJobObject(job, k32.GetCurrentProcess())           # the handle stays open until exit


def use_one_cpu():
    """Confines this process to the last CPU it may use; returns that CPU's number."""
    me = k32.GetCurrentProcess()
    mine, system = ctypes.c_size_t(), ctypes.c_size_t()
    if not k32.GetProcessAffinityMask(me, ctypes.byref(mine), ctypes.byref(system)) or mine.value == 0:
        sys.exit(f"win_starve.py: cannot read the CPU affinity (error {ctypes.get_last_error()})")
    cpu = mine.value.bit_length() - 1
    if not k32.SetProcessAffinityMask(me, 1 << cpu):
        sys.exit(f"win_starve.py: cannot set the CPU affinity (error {ctypes.get_last_error()})")
    return cpu


inp = os.path.join(WORK, "starve_in.wav")
write_input(inp)            # before the CPU is made busy
end_children_with_this_script()
cpu = use_one_cpu()

# The busy loop also ends by itself, in case nothing else stops it.
busy_for = RUNS * RUN_LIMIT_S + 60
busy = subprocess.Popen([sys.executable, "-c",
                         f"import time\nend = time.monotonic() + {busy_for}\nwhile time.monotonic() < end: pass"])
host = None
times, failures = [], []
try:
    time.sleep(0.5)         # the loop is running before the first render starts
    print(f"host and one busy loop share CPU {cpu}; {RUNS} renders of 2 s", flush=True)
    for i in range(RUNS):
        out = os.path.join(WORK, f"starve_out{i}.wav")
        if os.path.exists(out):
            os.remove(out)
        t0 = time.perf_counter()
        host = subprocess.Popen([HOST, PLUGIN, inp, out, "--block", "512", "Depth=@0.5"],
                                stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="replace")
        try:
            log, _ = host.communicate(timeout=RUN_LIMIT_S)
        except subprocess.TimeoutExpired:
            host.kill()
            host.communicate()
            failures.append(f"run {i + 1} did not exit within {RUN_LIMIT_S:.0f} s")
            print(f"run {i + 1}: no exit after {RUN_LIMIT_S:.0f} s, killed", flush=True)
            continue
        seconds = time.perf_counter() - t0
        times.append(seconds)
        print(f"run {i + 1}: {seconds:.2f} s", flush=True)
        if host.returncode != 0 or not os.path.exists(out):
            failures.append(f"run {i + 1}: host exit {host.returncode}")
            print("    " + "\n    ".join(log.splitlines()[-6:]), flush=True)
finally:
    for p in (host, busy):
        if p is not None and p.poll() is None:
            p.kill()
            p.wait()

if times:
    median = statistics.median(times)
    print(f"median {median:.2f} s (limit {MEDIAN_LIMIT_S:.0f} s), slowest {max(times):.2f} s", flush=True)
    if median > MEDIAN_LIMIT_S:
        failures.append(f"median {median:.2f} s is over {MEDIAN_LIMIT_S:.0f} s")
for f in failures:
    print("FAIL: " + f)
print("STARVATION TEST: " + ("PASS" if not failures else "FAILED"))
sys.exit(1 if failures else 0)
