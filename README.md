# Futaba — EQ for the transient and tonal parts of a sound (VST3 / AU)

![Futaba](docs/screenshot.png)
![Futaba, Dark theme](docs/screenshot_dark.png)
![Futaba, Delta and Match](docs/screenshot_delta.png)
![Futaba, masking detection](docs/screenshot_masking.png)
![Futaba, masking detection, Dark theme](docs/screenshot_masking_dark.png)

**Futaba** (双葉) splits the incoming audio into a **Transient** stream (what changes quickly: attacks, hits,
consonants) and a **Tonal** stream (what stays: pitch, ring, sustain) and gives each its own EQ, dynamics and
panning. "More thud on the kick without more boom", "tame the sibilance but leave the tone" become one band.
The two streams always add up to the input exactly, so with nothing dialled in the plug-in is transparent.

- Windows: VST3 · macOS: VST3 + AU (Apple Silicon / Intel universal, macOS 10.15+)
- Version 1.1.1 · built with [JUCE](https://juce.com) 9 · 64-bit internal processing · latency 3584 samples at 44.1 / 48 kHz
  (host-compensated; *Tracking Bypass* removes it from every instance at once)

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
| Presets | factory presets, user presets in `Documents/Futaba/Presets`, save to / load from / import a file, A/B (sound settings only, kept with the session), undo / redo |
| Look | Sakura (white & pink, the default) or Dark, UI scale 75–200 %, resizable; green = Transient, blue = Tonal, one colour where both agree; Korean hint bar |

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
pass, sample rates and speed. `tools/UiShot.cpp` renders the editor and runs the interaction tests without putting a
window on the desktop. `tests/check_install_bat.py` runs the Windows installer scripts on copies that install into a
temporary folder. CI runs the first two on macOS (VST3 and AU, plus `auval`; an Intel runner, so the x86_64 half of the
universal build) and all three on Windows, and publishes a release only after both platforms have passed.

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
