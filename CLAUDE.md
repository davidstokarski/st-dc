# ST DC — guide for agents

ST DC is a drum compressor in the ST family: pick the drum part a track is (bus, kick, snare, tom, cymbals, room,
verb) and it runs the engine built for it. Built on the shared module in `../st-shell`
(https://github.com/davidstokarski/st-shell). Read the shell docs first:

- `../st-shell/CLAUDE.md` — non-negotiables (design, real-time safety, native menus, verification)
- `../st-shell/docs/DESIGN.md`, `../st-shell/docs/ARCHITECTURE.md`, `../st-shell/docs/EXAMPLES.md`
- `../st-sat` is the reference plugin; `../st-eq` the second one.

Plugin-specific notes:

- North star: the hits of one drum scrolling across the window, gain reduction hanging from the top, a large centre dial
  (Threshold, ringed by the live gain reduction) with the seven drum parts in an arc over it, glass cards for the spectrum
  and the knee. The family's silk style on graphite: warm white for what you set, purple for gain reduction
  (`Source/ui/Style.cpp::applyTheme`). Never mention other companies' products, presets or artwork, in code, comments,
  docs or tests.
  Live meters / readouts read the `st::LevelHistory` (`st::LiveLevels`), never per-chunk atomics.
- Parameters: `Source/Params.*` (IDs are permanent — never rename). Drum parts and engines: `Source/Roles.*`
  (order is permanent: it is the parameter value). Each part has an engine, a "why" and a starting point;
  `StDcProcessor::selectRole` applies it as one undo step (UI only; automation of `role` only switches the engine).
- DSP: `Source/dsp/Compressor.*` — the six engines in one class (detector → gain computer → ballistics, dB domain).
  Feedback engines (FET, Opto, Vari-Mu) solve their output-detecting curve so the steady state equals
  `Compressor::staticGainDb` (what the knee display draws); keep that true (tests check it). `Source/dsp/Saturation.*`
  is the colour stage (engine colour + Drive), `Source/dsp/Engine.*` the whole path (input → side-chain HPF →
  gain → oversampled colour → make-up → latency-aligned mix → measured Auto Gain → output → Delta → bypass) plus the `st::LevelHistory` the
  displays read (gain change is always <= 0 here). Oversampling changes re-prepare on the message thread
  (`applyQualityChange`).
- Auto Gain: `auto_gain_mode` is the estimate by the curve (the default, for sessions up to 0.3.9) or `st::dsp::LoudnessMatch`, which
  a new instance and every factory preset use (`StDcProcessor` constructor, `prepareState`). What it has learned goes with the session
  (`addToSession`), and renders begin from it, so they repeat. When a control moves, `Engine::follow` says what that will
  do, by the curve and by how much of it an attack and a release get of what the detector heard lately (`LevelSpread::reachIn`); what comes
  after the measurement (Output, Delta) is none of that. Delta = mix x (input - input x gain): no colour, no make-up. Both run
  in `Engine::finish`, only while they are needed; without them the path is the one of 0.3.9 to the last bit (`--sound`).
  `release_fast` counts while `release` is at its 5 ms (`st::Knob::setLowerRange`).
- UI: `Source/ui/Display.*` (level history, spectrum with GR band and side-chain handle, knee, meters),
  `Source/ui/Panels.*` (drum-part selector, control bar, footer), `Source/ui/Strip.*` (ST DC's multiview module),
  `Source/PluginEditor.*`. The level-history classes (`st::LevelHistory`, `st::HistoryReader`, `st::SmoothScroll`,
  `st::HistoryPaths`, `st::LiveLevels`) live in the shell (shared with ST Comp); don't copy them back here.
- Drum Multiview: the shell's `st::MultiView` with `Options::requiredKind = "ST DC"` (only tracks with an ST DC, but
  every ST plug-in on them), `leftmostKind = "ST DC"`, `orderFor` = drum part (kit order), title "Drum Multiview".
  The strip may be rendered off screen by other ST plug-ins: knobs and self-handled clicks only.
- Verify: `StDcPluginTests` (engine curves / timing, bypass + mix nulls per oversampling, stress over parts / engines
  / block sizes, side-chain, state, presets, multiview with the installed ST Sat / ST EQ AUs),
  `--sound` (0.3.9's sound, block by block), `--listening` (Auto Gain, Delta, fast release, new instances), `--feel` (drags, Shift, wheel, what the handles answer to),
  `--auto-gain` (a table of how exact the measured Auto Gain is),
  `StDcPluginTests --snapshot <dir>` (look at the PNGs), `auval -v aufx Stdc StAu`.
  Website videos: `StDcPluginTests --video <dir> [scene ...]` (`tests/VideoRender.cpp`, on the shell's
  `st_shell/testing/st_video.h`): scenes snare-punch, room-crush, and reel (no pointer: 5.3 s of it from 1.5 s is ST DC's segment
  of the website reel, between ST Sat and ST Split with 0.5 s cross-fades).
- Release: `scripts/release.sh`.
- Anything reusable belongs in st-shell, not here.
