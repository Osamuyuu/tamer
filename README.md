# Tamer — dynamic resonance suppressor (VST3 / AU)

![Tamer](docs/screenshot.png)
![Tamer, Dark theme](docs/screenshot_dark.png)

**Tamer** finds resonances that stick out of the spectrum *at that moment* (harshness, ringing, sibilance)
and turns down only those, only while they stick out. It was tuned on close-miked voice recordings,
so by default it leaves the voice's fundamental and first formant alone.

- Windows: VST3 · macOS: VST3 + AU (Apple Silicon / Intel universal)
- Built with [JUCE](https://juce.com) 9 · latency 2048 samples at 44.1/48 kHz (4096 at 88.2/96 kHz), host-compensated

## 다운로드 / Download

**macOS** — 터미널(Terminal)에 아래 한 줄을 붙여 넣고 Enter → DAW 재시작. 관리자 암호 필요 없음, 보안 경고 안 뜸.

```
curl -fsSL https://raw.githubusercontent.com/Osamuyuu/tamer/main/install-mac.sh | bash
```

The macOS build is not notarized. Files downloaded by a browser get macOS's quarantine flag and Gatekeeper
blocks them ("Apple could not verify ... is free of malware"); files downloaded with `curl` are not quarantined,
so the one-liner above installs without that warning (it also replaces an earlier, quarantined install).
If you install from the zip instead: System Settings → Privacy & Security → *Open Anyway* after the first
blocked attempt (right-click → Open no longer works since macOS 15).

**Windows** — [Releases](../../releases)에서 `Tamer-windows.zip` → 압축 해제 → `설치.bat` 더블클릭 → 관리자 승인 → DAW 재시작
(`C:\Program Files\Common Files\VST3`).

## 기능 / Features

| | |
|---|---|
| Depth | maximum cut (dB) |
| Sensitivity | how small a peak still gets caught |
| Q | narrow vs. wide detection and cuts |
| Attack / Release | how fast cuts engage / release |
| Threshold / Slope | level floor (dB, tilt dB/oct around 1 kHz): quieter parts are left alone |
| Mix / Output | dry/wet, output gain |
| Auto Gain | slowly matches the K-weighted output loudness to the input (off by default) |
| Priority curve | up to 6 nodes (Bell / Low Cut / High Cut) scale the processing per frequency |
| Sensitivity curve | up to 4 nodes (Bell / Low Shelf / High Shelf) add -100..+100 % to Sensitivity per frequency: catch smaller resonances in one range, fewer in another |
| Sidechain | external detection input (mono or stereo): the sidechain decides where to cut, the cuts apply to the track; Listen monitors the sidechain |
| Delta / Bypass | listen to what is removed / latency-compensated bypass |
| Stereo | L/R or Mid/Side, Link 0–100 % (100 % keeps the stereo / binaural image) |
| A/B, Undo/Redo, presets | 7 factory presets + user presets (`Documents/Tamer/Presets`) |
| Themes | Sakura (white & pink, the default) or Dark from the gear button; applies to every open Tamer window and is remembered per computer, not per project |

## How it works

1. STFT, 2048-point Hann (44.1/48 kHz), hop N/4, Hann synthesis window, overlap-add.
2. Power spectrum on a hybrid frequency grid (bin-spaced at low frequencies, 1/48 octave above), of the input,
   or of the sidechain input when SC is on (the cuts are always applied to the input).
3. *Narrow* smoothing in the power domain (width = Q) gives the local level; *wide* (~1 octave)
   smoothing on a log-frequency axis, with valley filling, gives the spectral envelope.
   Excess = local − envelope (dB).
4. **Harmonic guard:** a per-frame cepstral pitch estimate widens the narrow smoothing to ≥ 0.42 × f0
   in voiced frames, so individual voice harmonics are never mistaken for resonances.
5. Cut = Depth × smoothstep((excess − T(Sensitivity + sensitivity-curve offset at that frequency)) / 6 dB),
   never deeper than the excess,
   weighted by the priority curve and the threshold floor, then attack/release per frequency.
6. Zero-phase gains interpolated back to FFT bins.

`reference/tamer_ref.py` is the Python reference model of the whole plug-in (sample-exact framing).
CI builds the plug-in on macOS and Windows and checks that the real VST3 and AU, run in a host,
output the same audio as the reference model (`tests/ci_parity.py`, synthetic signals), plus `auval`
on macOS.

## Build

Requirements: CMake ≥ 3.22, a C++17 compiler (Visual Studio 2019+ / Xcode 12.4+). JUCE 9.0.6 is fetched
automatically (or put a JUCE checkout in `./JUCE`).

```
cmake -S . -B build                    # macOS: add -G Xcode
cmake --build build --config Release
```

Artefacts: `build/Tamer_artefacts/Release/VST3/Tamer.vst3` (and `AU/Tamer.component` on macOS).
`TamerHost` (test host) and `TamerUiShot` (renders the editor to PNG and runs UI interaction tests) are
built too; turn them off with `-DTAMER_BUILD_TOOLS=OFF`.

## License

AGPL-3.0 (see [LICENSE](LICENSE)). Tamer uses the JUCE framework under its AGPLv3 option; if you
distribute a closed-source build you need a commercial JUCE licence instead.
VST is a registered trademark of Steinberg Media Technologies GmbH.
