# State fixtures

Saved by the source of the **released** ST DC versions, with `capture/`. Never regenerate them with new code: they stand for the
sessions people already have. `../StateCompat.cpp` loads them: `StDcPluginTests --state-compat` (a minute). The normal run does the
same without the side-by-side part (half a minute).

| File | What |
|---|---|
| `sessions-<version>.zip` | per session `<name>.state` (what the plug-in gives a host to store), and `user.stpreset`, a preset saved by the user |
| `released-params.csv` | every parameter: index, ID, name, unit, group, range, default, steps, host ID, texts, the texts typed back in, choices |
| `released-values.csv` | per session, after the released version loaded it: latency at 48 kHz, preset name, a hash of what it saves again, and every value (normalised, then plain) |
| `released-presets.csv` | factory presets: index, name, category and every value that isn't the default |
| `released-renders.csv.gz` | the reference sound: latency, then a hash of every block |
| `released-renders.f32.gz` | 4 x 64 samples of each render and channel as floats, in the order of `renderSpecs()` (`../StateCompatShared.h`) |

| Version | Tag | st-shell |
|---|---|---|
| 0.1.0 | `v0.1.0` | `8ab6332` |
| 0.1.1 | `v0.1.1` | `b70ef7b` |
| 0.1.2 | `v0.1.2` | `5020f07` |
| 0.1.3 | `v0.1.3` | `16cca75` |
| 0.1.4 | `v0.1.4` | `2a8a990` |

The st-shell commit is the newest one from before each release was built (its `dist/` bundle); that the references are what the
bundles play is checked too, see below. The `released-*` files are from 0.1.4; every other version gave the same ones, bit for bit.
0.1.2 has no zip: it only changed the display, and its sessions are those of 0.1.1 but for the version number.

Sessions (48, see `sessions()` in `../StateCompatShared.h`): `default`; `dense` (every parameter away from its default, bypassed,
another display range and time, larger window) and `dense_audible` (the same idea worth hearing); `sweep000..100` (every parameter
at that percentage of its range); `part_*` (each drum part clicked; one with changes, one where only the part changed); `engine1..6`
(each engine chosen by hand); `colour0..8` (every character at every oversampling); side chain, levels, Bypass; presets; A / B on
either side; undo and redo, also over drum parts; three window sizes with their Range and Time.

Range and Time are native menus, which the capture can't click: they are put where the editor keeps them, then the editor opens
with them and writes them itself.

`sound-0.3.9.csv.gz` is newer and stands on its own: 217 renders by 0.3.9 (tag `v0.3.9`, st-shell `f4e80da`), 200 random settings of every engine,
character and oversampling and the factory presets, with parameters that move on the way; latency, level, and a hash every 8 blocks.
`../SoundTests.cpp` has the settings. It was printed by `--record-sound` of that file, built into 0.3.9; never print it with newer code.

## Exact or with a tolerance

- Optimised arm64 Mac builds (the references' own arithmetic): loaded values and every block of sound must be identical. Values that
  went through a second save or preset may be off by 2e-7, because the released versions are too. There the test compares the
  numbers both write to the session file, exactly.
- Other builds (Intel, Windows, Debug): values 1e-6, sound -60 dB RMS over the kept samples. The same code built for arm64 without fused
  multiply-add, which is how those round, is -69.7 dB off in one render (96 kHz) and -76.5 dB or less in the others.

- Sound where the colour stage runs: it was rebuilt on analog models after 0.1.4, so there the renders are a reference for loudness only
  (2 dB), and an open window must not change the sound. `default`, `dense` and `bypass` have no colour and are compared as before.

If a new compiler breaks "identical" in *every* render, `default` included, by very little, build the tag `v0.1.4` with that
compiler: if it differs in the same way, the sound engine hasn't changed.

The side-by-side part (the references and random settings in the released AUs, new sessions opened by the old versions) needs
`dist/ST DC <version>` in the checkout or above it and is skipped otherwise. It loads the bundles where they are; they are
registered inside the test process only.

`Range` shows "∞" at its maximum, and the released versions read that text back as 0 dB. The table has it as it is.

## A new release

Export the tag and its st-shell with `git archive`, build `capture/` with them and run it. If the `released-*` files differ from
these, find out why first. Add `sessions-<version>.zip` and the version to `kVersions` in `StateCompat.cpp`.

    cmake -S tests/fixtures/capture -B <dir> -G Ninja -DCMAKE_BUILD_TYPE=Release -DRELEASED_DIR=<ST DC source> \
          -DST_SHELL_DIR=<st-shell source> -DST_COPY_AFTER_BUILD=OFF
    cmake --build <dir> --target capture
    CFFIXED_USER_HOME=<empty folder> <dir>/capture_artefacts/Release/capture <outdir>
