# Tamer — dynamic resonance suppressor (VST3 / AU)

귀에 거슬리게 튀는 소리(치찰음, 울림)를 찾아, 튀는 순간에 그 주파수만 깎는 플러그인입니다.

![Tamer, Simple 화면](docs/screenshot_simple.png)

## 한눈에 보기

| 컨트롤 | 하는 일 | 언제 만지나 |
|---|---|---|
| **Depth** | 튀는 소리를 최대 몇 dB까지 깎을지 | 아직 거슬리면 올리고, 소리가 답답해지면 내립니다 |
| **Sensitivity** | 얼마나 작게 튀는 소리까지 잡을지 | 놓치는 소리가 있으면 올리고, 멀쩡한 소리까지 깎이면 내립니다 |
| **Mix** | 원음과 깎은 소리를 섞는 비율 | 원음을 조금 남기고 싶을 때만. 보통은 100 % 그대로 둡니다 |
| **Output** | 나가는 소리의 크기 | 깎은 뒤에 크기를 직접 맞출 때 |
| **Auto Gain** | 깎여서 줄어든 만큼 자동으로 올리기 | 원음과 비교할 때 켜 두면 크기 차이에 속지 않습니다 |
| **Delta** | 깎아 낸 소리만 듣기 | 무엇이 깎이는지 확인할 때. 들어 본 뒤에는 끕니다 |
| **Bypass** | 처리하지 않은 원음 듣기 | 전후를 비교할 때 |
| **그래프의 선과 점** | 주파수마다 얼마나 깎을지 | 어떤 대역만 더 깎거나 그대로 두고 싶을 때 점을 끌어 옮깁니다 |

## 이렇게 쓰세요

1. 트랙에 걸고 재생합니다. 그래프 위 큰 글자(`지금 최대 -6.0 dB · 10.4 kHz`)가 최근 1.5초 동안 가장 많이 깎은 양과 그 주파수입니다.
2. **Delta**를 켜고 깎아 낸 소리만 들어 봅니다. 치찰음과 울림만 들리면 잘 잡은 것입니다. 말소리까지 들리면
   **Sensitivity**를 내리고, 거슬리는 소리가 남아 있으면 올립니다. 다 들었으면 Delta를 끕니다.
3. **Depth**로 깎는 양을 정하고, **Bypass**를 켰다 껐다 하면서 원음과 비교합니다.

컨트롤에 마우스를 올리면 창 맨 아래 줄에 설명이 나옵니다. Shift(또는 Ctrl, Mac은 Cmd)를 누른 채 끌면 10분의 1씩 미세하게 움직입니다.
Dark 테마와 화면 배율(75~200 %)은 오른쪽 위 톱니바퀴에 있습니다.

![Tamer, Simple 화면, Dark 테마](docs/screenshot_simple_dark.png)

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

## Full view

오른쪽 위 `Simple | Full`로 바꿉니다. 보이는 것만 달라지고 소리와 설정은 그대로입니다. 마지막에 고른 쪽을 이 컴퓨터가 기억합니다.
Simple에서 안 보이는 설정이 기본값과 다르면 버튼이 `Full (3)`처럼 바뀌고, 마우스를 올리면 어떤 설정인지 아래 줄에 나옵니다.

![Tamer, Full view](docs/screenshot.png)
![Tamer, Full view, Dark theme](docs/screenshot_dark.png)

**Tamer** finds resonances that stick out of the spectrum *at that moment* (harshness, ringing, sibilance)
and turns down only those, only while they stick out. It was tuned on close-miked voice recordings,
so by default it leaves the voice's fundamental and first formant alone.

- Windows: VST3 · macOS: VST3 + AU (Apple Silicon / Intel universal)
- Version 1.5.0 · built with [JUCE](https://juce.com) 9 · latency 2048 samples at 44.1/48 kHz (4096 at 88.2/96 kHz, 8192 at 176.4/192 kHz), host-compensated

## 기능 / Features

| | |
|---|---|
| Depth | maximum cut (dB) where the Amount curve is at 100 % |
| Sensitivity | how small a peak still gets caught |
| Q | narrow vs. wide detection and cuts |
| Attack / Release | how fast cuts engage / release |
| Threshold / Slope | level floor (dB, tilt dB/oct around 1 kHz): quieter parts are left alone |
| Mix / Output | dry/wet, output gain |
| Auto Gain | slowly matches the K-weighted output loudness to the input (off by default) |
| Amount curve | up to 6 nodes (Bell / Low Cut / High Cut) scale the processing per frequency |
| Sensitivity curve | up to 4 nodes (Bell / Low Shelf / High Shelf) add -100..+100 % to Sensitivity per frequency: catch smaller resonances in one range, fewer in another |
| Sidechain | external detection input (mono or stereo): the sidechain decides where to cut, the cuts apply to the track; Listen monitors the sidechain |
| Delta / Bypass | listen to what is removed / latency-compensated bypass |
| Band Listen | hold Alt (Option on a Mac) and press in the graph: only the band under the mouse is heard while the button is down (drag = frequency, wheel = width); with Delta on, only what is removed in that band. A monitor state, not a parameter |
| GR peak hold | a thin line keeps the largest cut per frequency, `Max -x.x dB @ f` above the graph shows the largest one; click the number to reset (Full; Simple shows the largest cut of the last 1.5 s instead) |
| Stereo | L/R or Mid/Side, Link 0–100 % (100 % keeps the stereo / binaural image); on a mono track these and Process are switched off |
| Process | which channel of a stereo track is cut: Both (default), or only Left / Right (L/R mode) or only Mid / Side (Mid/Side mode); the other channel passes uncut (Output and Auto Gain still apply to both) |
| Band-limited sources | where a file ends at a steep edge below about 19 kHz (MP3 / AAC at 16–18 kHz, 22–32 kHz sample rates) the half octave under the edge is cut by the full Depth all the time; move the High Cut node of the Amount curve half an octave below the edge |
| A/B, Undo/Redo, presets | 7 factory presets + user presets (`Documents/Tamer/Presets`); A/B and presets leave Bypass, Delta, Auto Gain and the sidechain switches as they are; each slot keeps the name of its preset, and Undo of a preset load brings the previous name back |
| Fine movement | hold Shift, Ctrl or Cmd while you drag or turn the wheel: a tenth of the way, on knobs, Link, the nodes and the threshold line (on a Mac Ctrl + click on a node opens its menu) |
| Meters | IN / OUT: the highest peak of the last 1.5 s; the number turns red when it reaches 0 dBFS |
| Simple / Full | the switch left of the gear button: only what one needs, large and with a few words on each control (the default), or every control. `Full (3)`: three settings that only Full shows differ from their defaults and have an effect now |
| Themes, UI scale | Sakura (white & pink, the default) or Dark, and 75 / 100 / 125 / 150 / 200 %, from the gear button. A window that would be larger than the screen opens smaller; the size and scale you chose stay stored |
| Hints | the line at the bottom of the window says what the mouse is over (Korean) |
| Remembered | view, theme and UI scale are kept per computer, not per project, and apply to every open Tamer window at once |

![Band Listen at 6 kHz, with the GR peak hold line and the largest cut](docs/screenshot_listen.png)

## How it works

1. STFT, 2048-point Hann (44.1/48 kHz; 4096 at 88.2/96 kHz, 8192 above), hop N/4, Hann synthesis window, overlap-add.
2. Power spectrum on a hybrid frequency grid (bin-spaced at low frequencies, 1/48 octave above), of the input,
   or of the sidechain input when SC is on (the cuts are always applied to the input).
3. *Narrow* smoothing in the power domain (width = Q) gives the local level; *wide* (~1 octave)
   smoothing on a log-frequency axis, with valley filling, gives the spectral envelope.
   Excess = local − envelope (dB).
4. **Harmonic guard:** a per-frame cepstral pitch estimate widens the narrow smoothing to ≥ 0.42 × f0
   in voiced frames, so individual voice harmonics are never mistaken for resonances.
5. Cut = Depth × smoothstep((excess − T(Sensitivity + sensitivity-curve offset at that frequency)) / 6 dB),
   never deeper than the excess,
   weighted by the amount curve (0–200 %: above 100 % the cut can be deeper than Depth, up to twice, still never deeper
   than the excess) and the threshold floor, then attack/release per frequency
   (once per hop, about 11 ms: Attack settings below roughly 3 ms behave alike).
6. Zero-phase gains interpolated back to FFT bins.

`reference/tamer_ref.py` is the Python reference model of the whole plug-in (sample-exact framing).
CI builds the plug-in on macOS and Windows and checks that the real VST3 and AU, run in a host,
output the same audio as the reference model (`tests/ci_parity.py`, synthetic signals, 44.1 to 192 kHz),
that the same offline render twice gives the same file, that bad input samples (NaN / Inf) leave nothing
behind, and that a state saved by 1.3.2 still loads; `tools/TamerUiShot.cpp` drives the real editor
(undo, A/B, presets, Band Listen, menus, keyboard, drags, wheels, meters, window sizes, both views, size and contrast of every text);
plus `auval` on macOS. On Windows also
`tests/win_starve.py` (starting and removing the plug-in on a CPU that is kept busy) and `tests/check_install_bat.py`
(the installer scripts, on copies that install into a temp folder).

## Changes in 1.5.0

The sound and the parameters are those of 1.4.1. A project saves one thing more, the preset's name for each A/B slot, which
1.4.1 ignores.

The window:

- **Simple view**, the one the window opens in the first time: Depth, Sensitivity, Mix, Output, Auto Gain, Delta, Bypass and
  the graph, large and with a few plain words. The switch `Simple | Full` changes nothing but the view; Full is the window as it was.
- Simple does not keep quiet about the rest: `Full (3)` counts the settings that only Full shows, and while Delta or the
  sidechain is what one hears, a red `LISTEN` sign says so and ends it with a click.
- In Simple the largest cut of the last 1.5 s stands in large type above the graph.
- **Everything is larger and has more contrast**, in both views and both themes: letters of at least 14 px (the smallest were
  8 px), with at least 4.5 : 1 against what is behind them (4 : 1 where something is switched off), curves of 2 px. Numbers no
  longer stand under curves or handles.
- UI scale 75 to 200 % from the gear button. A window larger than the screen opens smaller.
- A hint line at the bottom of the window takes the place of the tooltips.
- Shift, Ctrl or Cmd make every movement a tenth as large: knobs, Link, nodes, the threshold line, the wheel.
- `tools/ViewTests.h` measures sizes, contrast and overlaps in the drawn window, at every UI scale and seven window sizes;
  `tools/UseTests.h` uses it: drags, wheels, buttons, meters, hints.

Fixed:

- The window always opened at its smallest size, and that size replaced the one saved in the project. Projects that carry it
  open at the usual size now.
- A node at the edge of the graph jumped when it was touched (16 kHz to 14.1 kHz), and a node or the threshold line taken a
  little beside its middle jumped there. A drag now starts from where things are.
- Wheels and touchpads that send many small messages turned a knob much too far (a notch in 120 parts: Sensitivity 12 instead of
  3.5 %), and the glide after the fingers had left turned it on. A run of wheel steps is one step for Undo now, and a pause of
  0.7 s ends it; for the width of a node any later turn was undone with the first. The wheel does nothing to what is being dragged.
- A double-click with the right or middle button added a node; both buttons also turned knobs and pressed buttons.
- Saving a preset that could not be saved said nothing. Now it says why.
- The IN / OUT numbers started again from the current level every 1.5 s, so a peak could be gone after a moment; now they show the
  highest of the last 1.5 s. At exactly 0 dBFS they stayed as they were instead of turning red.
- With a host that delivers audio in portions of more than 0.25 s the meters and the spectrum fell between the portions.
- After one broken sample, far above any sound, the IN / OUT bars stood at the top for seconds.
- A connected sidechain was "not connected" until the first playback. Near 0 dB the threshold's label could not be read. On a mono
  track Stereo and Link looked usable.
- A settings file that another program held for a moment set the theme back to Sakura. It is read again a second later now.
- Two presets in A and B showed one name, that of the last one loaded. Undo of a preset load brought the values back but not the
  name, and after Undo or an A/B switch the `*` for "changed" could stay without a change. Copy with A and B already equal left an
  Undo step that undid nothing.
- Typed values: `0,125` was read as 125, `1/3` as 13 and `12k5` as 125 kHz. The first number counts, and a comma is a decimal
  comma (`1,200` in a frequency is still 1200 Hz).
- Hosts that list programs showed an empty name (now "Default").
- `설치.bat` / `제거.bat`: from folders in which Windows cannot start a batch file as administrator (`&` or `^` in the path,
  `( , ; =` in a path without a blank, `@` in one with a blank) the scripts say so before the prompt, and what to do, instead of
  "in use". A path that is too long to copy from is refused before the installed version is touched.

## Changes in 1.4.1

The audio is that of 1.4.0 bit for bit (58 renders of the test suite compared).

- **The host could stall or hang on a busy computer.** The thread that builds the analysis kernels ran at the lowest
  priority, and stopping it (at every start of playback and when the plug-in is removed) had a time limit of 4 s after
  which it was ended by force. With the CPU busy it did not get to run: each stop took seconds, and a thread killed at the
  wrong moment left a Windows lock behind that no other thread could take any more. It now runs at normal priority (it
  sleeps unless Q changes), notices a stop in the middle of a build, and is never killed. `tests/win_starve.py`: 0.2 s per
  run; with 1.4.0 a median of 9.6 s, and 2 of 5 runs did not end.
- The mouse wheel on a cut or shelf node stopped working after one or two notches: the handle moves with the width and
  slid away from under the pointer. The wheel now stays with its node until the pointer moves.
- A clicked button or list kept the keyboard: Enter clicked the button again, the arrow keys changed the preset.
- Loading a preset sends the host only the parameters that change, once each, and no half-loaded settings. An A/B switch
  no longer sends values that differ by rounding only.
- `<` / `>` pass over preset files that are gone or broken; opening the list re-reads the folder.
- Copy, an A/B switch, and loading or saving a preset tell a VST3 host that the project has changed. (JUCE 9.0.6 does
  not pass this on to an Audio Unit host.)
- With Link below 100 % the GR display showed the mean of the two channels; it shows the larger one.
- A newly opened window no longer shows peaks from the time it was closed. The gear menu and the node menu have the
  theme's look.
- Text in a host's own fields: the unit appears once (the parameters gave it as a label too), text without a number
  changes nothing, Threshold takes a number without its minus sign, and 0 is never "-0.0".
- The gear menu shows the version.
- `설치.bat` / `제거.bat` handle a plug-in installed as a single file, touch nothing while a program has it loaded, and ask
  for administrator rights once. The request itself is unchanged.
- CI on macOS fails when a binary is not universal or a signature is not valid (both lines could not fail before).

## Changes in 1.4.0

New: Band Listen, GR peak hold (with the cut at the mouse in the readout), Process (cut only one channel of a
stereo track).

Fixed (each plug-in fix has a test in `tests/ci_parity.py` or `tools/TamerUiShot.cpp`):

- One NaN / Inf / absurdly large (1e25) input sample (main or sidechain) left the output NaN for good, also with
  Bypass on or Mix at 0 %. Such samples are now silence.
- Switching Stereo Mode while audio ran decoded one latency of audio the wrong way (a loud burst).
- An offline render with Q changing in it was not the same twice, and a Q change came late. Now a change lands on
  its block; while Q keeps moving (automation) the render follows it at most once per latency of audio, about as
  often as playback does.
- While Q was automated during playback, every replaced set of analysis kernels was kept for a second: over
  100 MB per instance (measured at 44.1 kHz). A set is now freed as soon as the audio is done with it.
- Undo right after a change could undo the edit before it instead; a mouse-wheel width change was undone together
  with the edit before it; values moved by the host (automation) became undo steps; A/B cleared the undo history
  and switched Bypass, Delta, Auto Gain and the sidechain switches with the slot.
- `reset()` (Audio Unit Reset, VST3 when processing stops) did not clear the delay lines, the analysis or the
  Auto Gain amount.
- Closing the window during a drag left the parameter gesture open.
- Value boxes: an empty box or text without a number set 0 or a range end (Threshold jumped to 0 dB), `3,5` was
  read as 35, and a box being typed into closed when the value moved.
- After switching Sakura → Dark in an open window, a value box being typed into was white on white.
- At the minimum window size the hint text was squashed and cut and the title disappeared; tooltips never showed;
  a double-click with every node in use did nothing without saying why.
- Lowering Link from 100 % brought back the per-channel reduction of an earlier passage for a moment.
- Presets: the list pointed at the wrong preset after another instance saved one, a user preset named like a
  factory preset showed as the factory one, a preset could not be picked again to reload it, and saving over an
  existing name did not ask.
- The curve tab being edited (Amount / Sensitivity) was not saved with the session.
- Below 8 kHz sample rate the harmonic guard read past the spectrum (at 3 kHz the process crashed).

Installers and releases:

- `설치.bat` said `[OK]` while a running host kept the old plug-in file in place, and the installer / uninstaller
  failed with a ' in the folder path; `install.command` said `[OK]` when the old copy could not be replaced
  (checked in a sandbox on Windows, `install.command` with Git Bash; not part of CI).
- Releases: both zips are attached by one job after both platforms pass, and the macOS install check runs after it
  (not yet run on GitHub at the time of writing).

Existing projects open unchanged: Process is new and defaults to Both. At the same settings the output is that of
1.3.2 sample for sample in L/R mode, and within float rounding (about −134 dB) in Mid/Side mode, where the
conversion now happens inside each analysis frame.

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
