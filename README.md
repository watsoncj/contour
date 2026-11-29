# Contour

A pitch-and-transient timeline plugin for Ableton Live (VST3 / AU, macOS universal).

Drop it on an audio track. While Live's transport runs with **Capture** on, Contour
records what passes through it onto a timeline locked to the song position, and shows:

- a waveform lane with a marker on every detected transient
- a piano-roll grid with each detected note drawn as a blob at its pitch, shaped by
  its level, with the measured pitch curve through it
- bars and beats from Live's tempo, plus the playhead

You can also drop an audio file on the window (or use **Load audio...**) to analyse it
without playing it through.

## Changing pitch

- **Drag a note** up or down to retune it. It lands on the chosen scale; hold Option to
  place it freely. While the mouse is down the note sounds, held, at the pitch it is on.
- **Select** by clicking, Shift-clicking, or dragging a box over empty background.
  A drag moves the whole selection.
- **Correct** (or double-clicking a note) moves notes onto the scale, using the settings
  beside it. It acts on the selection, or on every note when nothing is selected.
  - **Amount**: how far towards the scale note to go. 100 % lands on it exactly.
  - **Flatten**: how much of the drift and vibrato within the note to iron out.
  - **Scale**: key and scale that notes snap to. Rows outside the scale are dimmed.
  - **A4**: reference tuning. The pitch grid, and everything that snaps to it, follows.
- **Knife**: with it on, click a note to split it there. The pieces are separate notes
  that move independently. Option-click a cut to rejoin.
- **Reset** returns notes to their recorded pitch. **Undo** and **Redo** cover pitch
  edits and cuts.
- **Double-click any slider** to return it to its default.

Edited notes turn violet, with an outline left where they were recorded. When Live plays
through an edited note, Contour swaps in a pitch-shifted copy of what it captured there
(formants preserved, length unchanged); everything else is the track's input, untouched.

Things to know:

- Edits play back what was captured at that song position. If you move or change the clip,
  capture it again.
- Edited notes play in mono (the capture is a mono mix).
- Works on monophonic material: one voice or instrument at a time.
- A file loaded by drag-and-drop sits at the start of the timeline, so its edits are only
  heard if the same audio plays there in Live.
- Timing is not editable.

## Controls

| Action | Gesture |
| --- | --- |
| Scroll time / pitch | two-finger scroll; drag the ruler to scroll time |
| Zoom time | pinch, or Cmd + scroll |
| Zoom pitch | Option + scroll |
| Move notes, and hear them | drag (Option: free, no snap) |
| Correct a note | double-click it |
| Select several notes | Shift-click, or drag a box on the background |
| Split a note | Knife, then click it (Option-click a cut to rejoin) |
| Reset a slider | double-click it |
| Fit everything | double-click the background, or **Fit** |
| Note details | hover a note |

**Transients** sets how readily transients are marked. **Follow** keeps the playhead in view.
The analysis, the edits, the cuts, the correction settings and the captured audio (as FLAC, roughly 3 MB per minute) are saved
with the Live set.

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

Pitch is shifted with TD-PSOLA: the captured audio is cut into pitch-synchronous grains
that are overlap-added at the new spacing, which keeps formants and duration. Rendering
happens on the analysis thread; the audio thread only crossfades the finished render in.
