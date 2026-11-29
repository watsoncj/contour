# Contour

A pitch-and-transient timeline plugin for Ableton Live (VST3 / AU, macOS universal).

Drop it on an audio track. While Live's transport runs with **Capture** on, Contour
records what passes through it onto a timeline locked to the song position, and shows:

- a waveform lane with a marker on every detected transient
- a piano-roll grid with each detected note drawn as a blob at its pitch, shaped by
  its level, with the measured pitch curve through it
- bars and beats from Live's tempo, plus the playhead

Audio passes through untouched. You can also drop an audio file on the window (or use
**Load audio...**) to analyse it without playing it through.

Contour analyses and displays; it does not edit pitch or timing yet.

## Controls

| Action | Gesture |
| --- | --- |
| Scroll time / pitch | two-finger scroll, or drag |
| Zoom time | pinch, or Cmd + scroll |
| Zoom pitch | Option + scroll |
| Fit everything | double-click, or **Fit** |
| Note details | hover a note |

**Transients** sets how readily transients are marked. **Follow** keeps the playhead in view.
The analysis is saved with the Live set; the audio itself is not.

## Install

Download the zip from Releases and copy:

- `Contour.vst3` to `~/Library/Audio/Plug-Ins/VST3/`
- `Contour.component` to `~/Library/Audio/Plug-Ins/Components/`

Releases from 0.1.1 on are Developer ID signed and notarized. Rescan plug-ins in Live
after copying.

## Build

Needs Xcode and CMake 3.22+. JUCE is fetched automatically.

```sh
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
./build/ContourTest_artefacts/Release/ContourTest        # analysis self-test
```

The build installs the plugins into `~/Library/Audio/Plug-Ins` (disable with
`-DCONTOUR_INSTALL=OFF`). `ContourSnapshot <audio> <out.png>` renders the editor offscreen.

`Scripts/release.sh` builds a signed, notarized release zip (see the header of the script).

## How it works

Pitch is tracked per 5 ms hop with YIN (difference function via FFT), transients by
log-magnitude spectral flux with an adaptive threshold. Notes are runs of voiced frames,
split at silences, transients, and sustained pitch jumps. Range is roughly 50 Hz to 1.6 kHz,
monophonic material.
