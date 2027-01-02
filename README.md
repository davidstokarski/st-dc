# ST DC

A drum compressor for every part of the kit. Tell it which part of the kit the track is — **Drum Bus, Kick, Snare,
Tom, Cymbals, Room or Verb** — and it runs the compression engine built for that part, with a starting point dialled
in. It is part of the ST family (built on [st-shell](https://github.com/davidstokarski/st-shell)): near-black with
warm white and purple, a scrolling level display, and a **Drum Multiview** that shows every drum track in the session with the other ST
plug-ins on those tracks.

![ST DC](docs/screenshot.png)

**Download (macOS, Apple Silicon + Intel):**
[ST-DC-macOS.zip](https://github.com/davidstokarski/st-dc/releases/latest/download/ST-DC-macOS.zip) —
copy `ST DC.vst3` to `~/Library/Audio/Plug-Ins/VST3/` and `ST DC.component` to `~/Library/Audio/Plug-Ins/Components/`.
The same folders in `/Library`, for every user of the Mac, work too.
The builds are ad-hoc signed; if macOS blocks them run
`sudo find /Library/Audio/Plug-Ins ~/Library/Audio/Plug-Ins -name "ST DC.*" -exec xattr -dr com.apple.quarantine {} +`.
It asks for your Mac password, which stays invisible while you type.

**Download (Windows, 64-bit):**
[ST-DC-Windows.zip](https://github.com/davidstokarski/st-dc/releases/latest/download/ST-DC-Windows.zip).
On Windows (64-bit, VST3), extract the zip and run `Install.cmd`, or copy `ST DC.vst3` to
`C:\Program Files\Common Files\VST3\`. The builds aren't code-signed yet: if Windows warns you, choose More info, then Run anyway.

**Download (Linux, 64-bit):**
[ST-DC-Linux.tar.gz](https://github.com/davidstokarski/st-dc/releases/latest/download/ST-DC-Linux.tar.gz).
On Linux (64-bit Intel / AMD, VST3; Ubuntu 22.04, Debian 12, Fedora 36 or newer), extract the archive and run `./install.sh`,
or copy `ST DC.vst3` to `~/.vst3/`.

## Which engine for which drum

| Part | Engine | Why |
|---|---|---|
| Drum Bus | **Bus VCA** — feed-forward VCA, blended peak/RMS detector, auto release | The classic bus "glue" compressor is a clean, neutral VCA design: low ratio (2–4:1), slow attack (10–30 ms) so the hits come through, programme-dependent release so it doesn't pump. Side-chain high-pass on (90 Hz) so the kick doesn't drive it. |
| Kick | **Punch VCA** — true-RMS detector, programme-dependent attack, constant-rate (dB/s) release | RMS sensing holds the low end steady without the distortion a fast FET adds to the sub; the attack lets the beater click through and the linear release gives the punchy recovery of the classic RMS VCA units used on kicks. |
| Snare | **FET** — feedback FET, attack down to 20 µs, harmonics that grow with gain reduction | FETs are the fastest classic design and are the usual pick for kick and snare "snap" and crack: they grab the stick hit and add bite. |
| Tom | **FET** (slower starting point) | Same FET, but with a slower attack so the stick stays and a medium release that brings the ring and sustain up. |
| Cymbals | **Opto** — optical feedback cell: soft wide knee, ratio that rises with level, two-stage release with memory | Optical compressors are the slow, smooth, programme-dependent option (~10 ms average attack); they level overheads gently without grabbing transients, so the wash doesn't swirl or pump. Side-chain high-pass at 160 Hz keeps the kick from triggering it. |
| Room | **FET All** — FET with every ratio engaged: over-compressing curve, faster release, much more distortion | "All buttons in" with the fastest attack and release is the standard room-mic crush: aggressive, distorted, pumping, bringing up the room and shell resonance. Starts at 70% mix so some of the room's own sound stays. |
| Verb | **Vari-Mu** — tube feedback compressor whose ratio rises gradually with gain reduction, with even harmonics | I didn't find a clear published convention for compressing reverb returns, so this one is a judgment call: a very soft-kneed, slow, tube-coloured compressor makes the tail denser and more even without clamping it. For ducking the verb under the dry kit, use the **Verb Ducker (Side-Chain)** preset and feed the dry drums into the side-chain. |

You can run any engine on any part with the **Engine** menu above the threshold; the engine that's running is named
at the top left of the level display.

## Controls

- **Drum Part** (left): picks the engine and loads that part's starting point (one undo step; right-click a part to
  switch the engine but keep your settings). Automating the Drum Part parameter only switches the engine.
- **Input, Threshold, Ratio, Knee, Range** — the threshold is also a line on the level display: take it anywhere along its length.
- **Attack, Release** with **Auto** release (programme-dependent: short hits recover fast, sustained compression slowly). Release goes
  down to 0.1 ms: below 5 ms the same knob moves a second parameter, so automation from older versions means what it did.
- **Drive** with **Character** (Tube / Tape / Transformer): analog-modelled saturation after the compressor, on top
  of the colour each engine brings by itself. Tube grows even harmonics into the note, Tape gives way at loud highs first, and
  Transformer works hardest on the lows.
- **Mix** (parallel compression, latency aligned), **Output** with **Auto Gain**: it measures the loudness before and after and keeps them
  the same, so you hear what the compression does and not that it got louder. Right-click it to estimate the gain from the curve
  instead, as versions up to 0.3.9 did; sessions from those keep the estimate.
- **Link** (stereo link, 50 % in a new instance), **SC HPF** (side-chain high-pass, also a handle on the spectrum), **External** side-chain
  input.
- Footer: **Oversampling** (Off / 2x / 4x for the colour stage), level display **Range** and **Time**,
  **Drum Multiview**, **Delta**, **Bypass**. Delta plays only what the compression takes away, without Drive and make-up gain: click to
  switch it, or press and hold to listen until you let go. Presets and A/B leave Delta and Bypass as they are.
- Gestures, as everywhere in the family, on every knob, on the threshold's line and on the SC HPF handle: drag to change, Shift to drag
  finely, the wheel for small steps (0.2 dB a notch, other values half a percent; Shift a quarter of it), double-click to type a value,
  Cmd-click (Ctrl-click on Windows and Linux) or Option-click (Alt-click) to reset, right-click for the menu. In a menu the wheel goes to
  the next entry, but not in Oversampling, which changes the latency.

## Display

- **Level history**: input as a dark fill, output as a light fill with a line, gain reduction as a purple
  trace hanging from the top, newest at the right; the threshold is a line with a handle.
- **Knee**: the running engine's transfer curve with the live detector level riding it.
- **Meters**: In / GR / Out with peak hold.
- **Spectrum** (FFT) of the input with the compression on top of it: the purple band is what the compressor is taking
  away right now. The side-chain high-pass is a dashed curve with a handle, and the region the detector doesn't hear
  is shaded.

## Drum Multiview

![Drum Multiview](docs/multiview.png)

Click the multiview icon in the header (or **Drum Multiview** in the footer). It shows **only tracks that have an ST
DC on them**, sorted in kit order (bus, kick, snare, toms, cymbals, room, verb), with ST DC leftmost so the
compressors line up in one column — and **every other ST plug-in on those tracks** (ST EQ, ST Sat...) next to it,
fully editable. Each ST DC module shows the part (click it to change), engine, live gain reduction, a level/GR
history with the threshold, a bypass switch and Threshold / Ratio / Attack / Release / Mix / Out.

## Build & test

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DSTDC_BUILD_TESTS=ON && cmake --build build
./build/tests/StDcPluginTests_artefacts/Release/StDcPluginTests              # engine curves, timing, nulls, stress, state, multiview
./build/tests/StDcPluginTests_artefacts/Release/StDcPluginTests --snapshot /tmp/stdc   # PNGs of the editor and multiview
auval -v aufx Stdc StAu
```

Uses `../st-shell` when it is checked out next to this repo, otherwise fetches it. Release: `scripts/release.sh`.

Inter typeface © The Inter Project Authors, SIL Open Font License.

## Contributing

See the shared [contributor notes](https://github.com/davidstokarski/st-shell/blob/main/CONTRIBUTING.md) in ST Shell. All PRs to `main` need approval from @davidstokarski.

## License

Copyright © 2026 David Stokarski. ST DC is free software under the
[GNU Affero General Public License, version 3](LICENSE) (`AGPL-3.0-only`), and so is every version published before the
license was added. Use it, change it and share it: whoever gets a copy from you, changed or not, gets the same
license and the source code. There is no warranty.

The license does not cover the names "ST DC" and "Stokarski Studios" or the ST logo (its section 7e). Pass on unchanged
copies under them, but give a changed version a name and a logo of its own.

Built on [ST Shell](https://github.com/davidstokarski/st-shell) and [JUCE](https://juce.com) (both AGPL-3.0). All licenses of
parts by others:
[THIRD-PARTY-LICENSES.txt](https://github.com/davidstokarski/st-shell/blob/main/resources/licenses/THIRD-PARTY-LICENSES.txt).
