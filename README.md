# Futaba — EQ for the transient and tonal parts of a sound (VST3 / AU)

소리를 **순간적인 부분**(Transient — 어택, 타격음, 자음)과 **지속되는 부분**(Tonal — 울림, 음정)으로 나눠 따로 EQ하는 플러그인입니다.

![Futaba, Simple view](docs/screenshot_simple.png)

## 한눈에 보기

초록은 언제나 Transient, 파랑은 언제나 Tonal입니다.

| 컨트롤 | 하는 일 | 언제 만지나 |
|---|---|---|
| **그래프** | 빈 곳을 클릭하면 밴드가 생김. 번호를 드래그하면 주파수와 크기가 바뀜 | 거의 모든 작업을 여기서 |
| **Band** (HP 1–6 LP) | 아래 줄에서 만질 밴드 고르기. 고른 것을 한 번 더 누르면 켜고 끔 | 이미 있는 밴드를 다시 고칠 때 |
| **Type** | 밴드 모양 (Peak = 한 곳만, Shelf = 한쪽 전체 …) | 넓게 올릴지, 한 곳만 깎을지 정할 때 |
| **Freq** | 건드릴 주파수 | 거슬리는 자리를 찾을 때 |
| **Transient** (초록) | 순간적인 소리만 올리거나 내림 | 킥의 어택을 살릴 때, 치찰음을 누를 때 |
| **Tonal** (파랑) | 지속되는 소리만 올리거나 내림 | 킥의 붕붕거림, 방 울림을 줄일 때 |
| **Q** | 건드릴 폭. 클수록 좁게 | 옆 대역까지 같이 변할 때 |
| **On / Off** | 고른 밴드를 켜고 끔. 꺼도 값은 남음 | 그 밴드가 있을 때와 없을 때를 비교할 때 |
| **Solo** | Transient만, 또는 Tonal만 듣기 | 소리가 어떻게 나뉘었는지 확인할 때 |
| **Output** | Transient와 Tonal 각각의 크기 | EQ 없이 어택과 울림의 비율만 바꿀 때 |
| **Source** | 소리 종류에 맞춘 나누기 | 플러그인을 꽂고 제일 먼저 |
| **Bypass** | 전체를 끄고 원래 소리 듣기 | 정말 좋아졌는지 확인할 때 |
| **Simple / Full** | 이 화면과 모든 설정이 있는 화면 전환. 소리는 그대로 | 다이내믹스, Pan, Masking이 필요할 때 |

HP와 LP를 고르면 Type 자리가 **Slope**(기울기)로 바뀌고, 초록·파랑 상자에서 Transient와 Tonal을 깎을 주파수를 따로 정합니다.

## 이렇게 쓰세요

1. **Source**에서 들어오는 소리와 맞는 것을 고릅니다 (Drums, Vocal, Bass …).
2. 그래프에서 고치고 싶은 자리를 누른 채 위로 드래그하면 커지고, 아래로 드래그하면 작아집니다.
3. 한쪽만 바꾸고 싶으면 번호 위아래의 작은 화살표를 드래그합니다. 초록은 순간적인 소리만, 파랑은 지속되는 소리만 움직입니다.

예: 킥이 물렁하면 60–80 Hz에서 초록만 올립니다. 붕붕거리면 같은 자리에서 파랑만 내립니다.

어디든 마우스를 올리면 맨 아래 줄에 설명이 나옵니다. 그래프 위에 빨간 `LISTEN: DELTA` 같은 표시가 켜져 있으면 평소 출력이 아닌 소리를 듣고 있는 것입니다. 누르면 꺼집니다. 오른쪽 위에 `Full (3)`처럼 숫자가 붙으면, 이 화면에 보이지 않는 설정 세 개가 소리나 화면을 바꾸고 있다는 뜻입니다. 그 위에 마우스를 올리면 무엇인지 나옵니다.

## 다운로드 / Download

**macOS** — 터미널(Terminal)에 아래 한 줄을 붙여 넣고 Enter → DAW 재시작. 관리자 암호 필요 없음, 보안 경고 안 뜸.

```
curl -fsSL https://raw.githubusercontent.com/Osamuyuu/futaba/main/install-mac.sh | bash
```

The macOS build is not notarized. Files downloaded by a browser get macOS's quarantine flag and Gatekeeper
blocks them; files downloaded with `curl` are not quarantined, so the one-liner above installs without that
warning. If you install from the zip instead: System Settings → Privacy & Security → *Open Anyway* after the
first blocked attempt.

**Windows** — [Releases](../../releases)에서 `Futaba-windows.zip` → 압축 해제 → `설치.bat` 더블클릭 → 관리자 승인 → DAW 재시작
(`C:\Program Files\Common Files\VST3`).

사용법(한국어): [Windows](packaging/windows/사용법.txt) · [macOS](packaging/mac/사용법.txt)

## Full view

`Full`을 누르면 모든 컨트롤이 나옵니다. 어느 화면을 쓰는지는 이 컴퓨터에 기억됩니다.

![Futaba, Full view](docs/screenshot.png)

**Futaba** (双葉) splits the incoming audio into a **Transient** stream (what changes quickly: attacks, hits,
consonants) and a **Tonal** stream (what stays: pitch, ring, sustain) and gives each its own EQ, dynamics and
panning. "More thud on the kick without more boom", "tame the sibilance but leave the tone" become one band.
The two streams always add up to the input exactly, so with nothing dialled in the plug-in is transparent.

- Windows: VST3 · macOS: VST3 + AU (Apple Silicon / Intel universal, macOS 10.15+)
- Version 1.2.0 · built with [JUCE](https://juce.com) 9 · 64-bit internal processing · latency 3584 samples at 44.1 / 48 kHz
  (host-compensated; *Tracking Bypass* removes it from every instance at once)

| Simple, Dark | Full, Dark |
|---|---|
| ![Simple view, Dark theme](docs/screenshot_simple_dark.png) | ![Full view, Dark theme](docs/screenshot_dark.png) |

| Delta | Masking | Masking, Dark |
|---|---|---|
| ![Delta: only what the plug-in changes](docs/screenshot_delta.png) | ![Masking detection](docs/screenshot_masking.png) | ![Masking detection, Dark theme](docs/screenshot_masking_dark.png) |

## 기능 / Features

| | |
|---|---|
| Split | Transient + Tonal = input, always. Source tunings (Full Mix, Drums, Kick, Snare, Electronic Beat, Bass, Acoustic / Distorted Guitar, Piano, Vocal, Strings, Synth Lead / Pad, Horn, Horn Section, Woodwinds), Source Lock, Transient Separation, Transient Decay, Smoothing, solo of either stream |
| EQ | High pass and low pass with separate Transient / Tonal cutoffs, six bands (Low Shelf, Peak, Notch, High Shelf, Tilt Shelf, Bandpass) with one frequency and separate Transient / Tonal gain and Q, slopes 6–48 dB/oct. With the same settings on both streams it is an ordinary EQ |
| Dynamic bands | per band and per stream: Range (± 30 dB, expansion or compression), Thresh, Ratio 1:1–20:1, Attack / Release with Auto, key source Split / All / External × width Band / Full Spectrum |
| Global dynamics | per stream, pre or post EQ, Range, Thresh, Knee 0–30 dB, Ratio, Attack, Release, key Split / All / External |
| Panning | per band: Pan (L/R) or Width (M/S) of the band's effect per stream, or the band assigned to Left / Right / Mid / Side only; per stream: balance or width, output gain, EQ scale |
| Plot | click to create a band, pull tabs to split a handle into Transient and Tonal, drag the band area to move both, double-click to join, Alt-click off, Shift / wheel Q, Ctrl fine, Ctrl+Alt momentary solo, right-click menu (dynamics, type, slope, join, *Swap Transient and Tonal*); live gain change of the dynamic bands as thin curves |
| Masking detection | pick another instance (or the sidechain input) as the reference: full-height colour bands show where one track covers the other (nothing → indigo → magenta → pink / red), live, averaged or both, with what the EQ has removed shown pale; both directions, sensitivity, the reference's spectrum as a line |
| Analyzer | All / Split / Transient / Tonal, pre / post, four resolutions, four decay rates, freeze |
| Listening | *Delta*: only what the plug-in changes (output − input). *Match*: shows how much the plug-in changes the loudness (K-weighted, last 3 s) and takes it out of the Output gains with one click, so bypass comparisons are level-matched |
| Bypass | Plug-in (latency-compensated), EQ only, Tracking Bypass (all instances in the session, latency 0) |
| Presets | factory presets, user presets in `Documents/Futaba/Presets`, save to / load from / import a file, A/B (sound settings only, kept with the session), undo / redo (Copy included) |
| Look | Simple view (the graph and one row of large controls for the chosen band) or Full view, Sakura (white & pink, the default) or Dark, UI scale 75–200 %, resizable, never larger than the screen; green = Transient, blue = Tonal, one colour where both agree; Korean hint bar |

## How it works

1. **Split.** STFT (2048 samples at 48 kHz, hop 256, square-root Hann windows). For every bin the magnitude
   is compared along two directions: its median over time (energy that stays put is tonal — FitzGerald 2010)
   and a low percentile over frequency (energy that is broad is transient). The ratio becomes a soft mask with
   a separation factor (Driedger, Müller, Disch 2014); *Transient Separation* moves the decision point and
   sharpens the mask, *Smoothing* low-passes the mask in time, *Transient Decay* holds transient regions open.
   One mask is used for both channels (computed from their combined magnitude), so the stereo image of the
   streams does not wander, and it depends on magnitude ratios only, so the split is the same at any level.
   Tonal = inverse STFT of mask × spectrum; Transient = the equally delayed input − Tonal, which makes the sum
   exact. Six frames of look-ahead shorten the time a note has to last before it counts as tonal (about
   16 ms with the default tuning); latency = window + look-ahead.
2. **EQ.** Each stream runs its own chain of biquad sections (RBJ designs; shelves and cut filters of higher
   order are Butterworth cascades). Parameters are smoothed and the coefficients interpolated per sample;
   a change of type or slope glides over about 20 ms.
3. **Dynamics.** A dynamic band adds a gain change to the band's gain: the key (peak envelope of the split,
   unsplit or external signal, optionally band-limited to the band) over the threshold, times the ratio,
   limited to the range, with attack / release. The global dynamics do the same broadband, with a knee.
4. **Panning.** A band's effect is applied per channel pair (L/R or M/S) with a weight per channel: gain-type
   bands scale their gain in dB, the others cross-fade. An assigned band leaves the other channel bit-exact.
5. **Listening aids.** *Delta* subtracts the equally delayed input from the output, as it would be heard now: with its
   phase inverted when *Phase* is on, and only the soloed stream when one is soloed. *Match* compares the
   K-weighted (ITU-R BS.1770) energy of the delayed input and of the output over the last 3 s or so; the
   button moves both Output gains by the opposite of that difference.
6. **Masking detection.** Every instance publishes third-Bark band levels of its input, output and sidechain
   to a process-wide table (lock-free). The viewer turns the masker's levels into an excitation pattern
   (level-dependent spreading, Terhardt), subtracts a masking index that depends on how tone-like the masker
   is (Johnston), and shows the bands where the other track's level sinks into that threshold — only where
   that track is audible (threshold in quiet) and has meaningful energy. The display interpolates the
   band amounts smoothly along frequency and lets this track's own spectrum shape the columns inside a band,
   which is where the thin lines at low frequencies come from.

`tests/check.py` measures the built plug-in in a host (`TestHost`, several instances in one process): null
against the delayed input, what goes to which stream, response of every filter type and slope against the
formulas, static curves and timing of the dynamics, key sources, panning and channel assignment, tracking
bypass (also with 34 instances, switched while the audio runs), masking detection between two instances, Delta and the Level Match reading against the BS.1770
K-weighting, state, parameter jumps, typed values and value texts, extremes, NaN / infinite input, clips behind a high
pass, sample rates and speed. `tools/UiShot.cpp` renders the editor in both views, measures its texts and runs the interaction
tests without putting a window on the desktop. `tests/check_install_bat.py` runs the Windows installer scripts on copies that install into a
temporary folder. CI runs the first two on macOS (VST3 and AU, plus `auval`; an Intel runner, so the x86_64 half of the
universal build) and all three on Windows, and publishes a release only after both platforms have passed.

## Changes in 1.2.0

New:

- A *Simple* view, which is what opens first: the graph, one row of large controls for the chosen band, Solo and
  Output, each with a few words on what it does. The switch `Simple | Full` is beside the settings button and is
  remembered per computer. Settings that only the Full view shows and that have an effect are counted on it, `Full (3)`,
  and listed in the hint bar; Solo, Delta and the bypasses light a red mark over the graph that ends them with one click.
- Larger letters in both views. At 100 % and in em px (what a text program calls "15 px"): names and values 14 or more in
  the Full view (13 in the band table, which has two values side by side) and 18 and 20 in the Simple view, the hint bar
  15, nothing below 12.5. Every text has at least 4.5:1 against its background (values that are switched off 3:1), the
  curves are thicker, meters and clip lamps clearer. The Full view keeps its arrangement.
- The mouse wheel turns the value boxes too; fine wheels and touchpads add up to the same steps.
- *Copy* can be undone, and A and B have a preset name each.
- Hints for the names, the meters and the lamps as well. Nothing opens larger than the screen.

Fixed:

- Save after an A/B switch or an Undo could write over another preset; Import wrote over a preset of the same name
  without asking (it is stored as "Name (2)" now); a damaged preset showed its name although nothing had been loaded (the
  bar at the bottom says so now); the current preset could not be loaded again after changes; a preset saved in one window
  was missing in the lists of the others.
- Masking detection: two tracks of the same name could not be told apart as the reference, and the choice was lost or went
  to the other one when the project was opened again.
- A pasted minus sign (−6) was read as plus, `1/3` as 13, and `1,200` as 1200 where only 1.2 can be meant (as a gain it
  became +30 dB).
- *Zoom* left curves outside the graph with Scale above 100 %, with several bands on one frequency and with a low cut of
  high Q; a handle beyond the range was cut off at the edge.
- The peak numbers forgot a peak that came while a higher one was still shown (they show the highest of the last 1.5 s
  now); the clip lamps looked at the two streams only and stayed dark when their sum, or the input in Bypass, reached
  0 dBFS; meters and analyzer fell between bursts of audio more than 250 ms apart (large buffers).
- A band's solo `[S]` was gone after another band had been heard with Ctrl+Alt; A/B and automation changed which curve
  group was in front; *GAIN CHANGE* showed a gain for a band that is off.
- The middle mouse button turned value boxes, and the right and the middle one pressed buttons.
- `설치.bat` / `제거.bat`: an apostrophe in the folder's path no longer ends in "permission was not granted" without a
  prompt. From folders in which Windows cannot start a batch file as administrator (`&` or `^` in the path, `( , ; =` in a
  path without a blank, `@` in one with a blank) the scripts say so before the prompt, and what to do, instead of "in use".
  A path that is too long to copy from is refused before the installed version is touched.

What sounds different (everything else is bit for bit 1.1.1, measured on Windows):

- Global Dynamics switched off, or its Range set to 0, while the audio runs lets go within about 0.2 s whatever the
  Release is (it used to hold for the Release time, up to several seconds).
- A mono track with a stereo side chain hears both of its channels (it used to hear the left one only).
- No click when the Routing (Pre / Post) of the Global Dynamics changes while the audio runs.

Sessions and presets saved with 1.1.1 and before open as they are.

## Changes in 1.1.1

- Fixed: a clip that starts a certain time after the previous one behind an ordinary high pass or EQ (a level near the
  smallest float, then a loud onset) turned the split's mask into NaN; the output stayed NaN, also with Bypass on.
- Fixed: Undo recorded what the host changed and the switches presets leave alone (it could put the whole session into
  Tracking Bypass), was emptied by every A/B switch, and took a band made with a click together with the edit before it,
  or with a value that was still being typed when the click came. It now holds the edits made in the window to the sound settings, with a history for A and one for B.
- Fixed: buttons and the preset list took the keyboard, so that Enter or an arrow key after a click somewhere else
  pressed a button or loaded the next preset; Ctrl or Shift pressed or let go during a drag made the value jump; a touch
  pad changed Q far too fast.
- Fixed: Delta with Phase Invert played the whole signal 6 dB louder, with a soloed stream the other stream.
- Fixed: from the 33rd instance on, Tracking Bypass did not reach the reported latency. (Masking detection has 32 places;
  an instance without one says so.) Switching Tracking Bypass fades over 5 ms; its meters fall instead of freezing.
- Fixed: Attack / Release read "13.6921 ms"; text without a number became 0; units typed with the Korean input mode on and
  a decimal comma were misread; a time below the range became Auto; VST3 hosts were handed the unit twice; a VST3
  host was not told when A/B or Copy changed what is saved (JUCE 9.0.6 does not pass this on to an Audio Unit host);
  *Save as* replaced a preset without asking; menus ignored the theme;
  masking detection went on in every instance with all windows closed.
- Fixed: `설치.bat` reported success when the plug-in was in use and had not been replaced; `제거.bat` could not remove a
  single-file install.
- New: the settings menu shows the version. The Windows release waits for the macOS tests and runs the UI test.
- The output is that of 1.1.0 bit for bit in all 287 renders of the 1.1.0 measurement suite (Windows). Only Delta together
  with Phase or a solo, the 5 ms around a Tracking Bypass switch and the NaN case sound different.

## Changes in 1.1.0

- New: *Delta*, *Match* (level match), *Swap Transient and Tonal* in the band menu.
- Fixed: one NaN / infinite input sample silenced the plug-in from then on; A/B also
  switched bypass, solo and the analyzer / masking view (and could end the session's tracking bypass); a mouse
  wheel change of Q was undone together with the edit before it; closing the editor during a Ctrl+Alt solo
  drag left the band solo on; tracking bypass outlived the last instance; a reference picked by hand was
  replaced when the track named in the session appeared; the Global Dynamics popout was not kept with the
  session; `reset()` from the host (AU Reset, VST3 when processing stops) did not clear the look-ahead.
- Sessions and presets saved with 1.0.0 load with the same sound (the new parameter defaults to off).

## Build

Requirements: CMake ≥ 3.22, a C++17 compiler (Visual Studio 2019+ / Xcode 12.4+). JUCE 9.0.6 is fetched
automatically (or put a JUCE checkout in `./JUCE`, or pass `-DFUTABA_JUCE_DIR=/path/to/JUCE`).

```
cmake -S . -B build                    # macOS: add -G Xcode
cmake --build build --config Release
```

Artefacts: `build/Futaba_artefacts/Release/VST3/Futaba.vst3` (and `AU/Futaba.component` on macOS).

## License

AGPL-3.0 (see [LICENSE](LICENSE)). Futaba uses the JUCE framework under its AGPLv3 option; if you
distribute a closed-source build you need a commercial JUCE licence instead.
VST is a registered trademark of Steinberg Media Technologies GmbH.
