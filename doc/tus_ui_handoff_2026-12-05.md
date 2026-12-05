# TUS interface work: hand-off (2026-12-05 4:00 AM ET, updated 6:15 AM and 8:05 AM ET)

Approved by the owner on 2026-12-05 at 3:56 AM ET: boards A to E on the DCI Design Hub, page
"TUS plug-ins (DigiSpace, CandyVerb, OL-3S, Triplex)":
https://claude.ai/artifact/DgAtSXJwuqG5nyfSfmys7T#page-tus

## Branches

- `review/2026-12-04` holds the tested bug fixes, the test renderers and the manual macOS workflow
  (`.github/workflows/review-plugins.yml`). Run 1 of that workflow succeeded and the owner has
  it installed. Leave this branch as it is.
- `ui/2026-12-05`, branched from it, holds this hand-off and the interface work in progress. Build from here.

## Already on `ui/2026-12-05` (written, compile-checked only, never run in a real editor)

- DigiSpace: a preset bar (name, ◀ ▶, SAVE / DELETE of user presets, OUT trim, zoom, hover
  readout), dimmed knobs a mode does not use.
- CandyVerb: the same bar, user presets (`.cvpreset`, magic "CVPR", chunk "CVPU"), submenus of
  ten memories, dimmed knobs, body height 520.
- `digiSpaceRender`: `DS_MODE=<seconds>:<mode>` sends a Mode change mid-run.

## Approved, to build (nothing of this list started on 2026-12-05 6:15 AM; the gap fix came first)

1. **One bar at the top of all five** (DigiSpace, CandyVerb, OL-3S, Triplex R/D/X):
   - fold (Triplex and OL-3S only);
   - ◀, then the preset name (number, name, `*` when edited, ▾), then ▶;
   - ★ favourite;
   - a browser button;
   - A/B compare;
   - SAVE and a ⋯ menu;
   - zoom − nn% +.

   The DigiSpace and CandyVerb bar moves from the bottom to the top. Board A has the layout.
2. **Fold** (Triplex, OL-3S): the front panel alone. Unfolding shows the editor at the same width.
3. **Sizes and zoom:**
   - zoom in steps: 75, 90, 100, 110, 125 and 150%, plus Ctrl and the wheel;
   - remembered per plug-in for every new instance and session;
   - default sizes:
     - DigiSpace about 116% (800 pt wide);
     - CandyVerb about 110% (880);
     - OL-3S 100% (763 folded);
     - Triplex about 67% (990);
   - a window that would be taller than about 85% of the screen opens at the largest step that fits;
   - no label smaller than about 11 pt at the default size.

   Before changing Triplex, find out why it opens at 1483 pt wide when its RML says 1753 × 1094 at
   rootScale 0.5. A saved zoom or the framework may be enlarging it.
4. **Preset browser** (board B). This replaces the four-column patch manager view for these
   plug-ins:
   - filters on the left: algorithm or category, then tags;
   - search and All / Favourites / User / Recent chips on top;
   - one sortable list (★, name, algorithm, bank) with full names;
   - a details panel on the right.

   Click or ↑ ↓ plays a preset, double-click or Enter keeps it, Esc goes back to the one loaded
   before. This is the same behaviour as the NAM Player capture picker. ◀ ▶ in the bar walk the
   filtered list. Favourites, tags, categories and user presets already exist in PatchDB. The
   browser is shared framework code, so scope it to these five plug-ins unless the owner says
   otherwise. Tell the owner if it would reach the other TUS synths.
5. **Quick list and Save** (board C):
   - the quick list drops from the preset name: search, Recent, Favourites, Your presets, and an
     Open browser button;
   - the Save dialog has a name, tags, Save as new, and Replace (Replace only for the owner's own
     presets);
   - the board also has the table of controls.
6. **▲ ▼ beside the preset display** (board E): they step the same list as ◀ ▶. Holding one
   repeats, and the wheel over the LCD steps too. They stay when folded.
   - Triplex (R, D and X):
     - widen the black display surround in `background.png` at its right edge, by about 70 px of
       the board's 2967 px panel picture (about 41 px of `background.png`; measure it);
     - move SAVE and BYPASS right by the same amount; they then stop just short of the rack-ear
       holes;
     - the two arrows fill the new space between the NAME display and the surround's edge, one
       above the other.
   - OL-3S: the two arrows sit in the gap between the LCD frame and the VALUE knob.
7. **A/B compare** on all five.

## DigiSpace mode buttons: answered, and the real problem fixed (6:15 AM ET, commit f1c1077)

The owner's answer: the buttons work on the installed build (the lit label moves and the sound
changes; the wheel is untested, no mouse). The real problem was an audible gap on every mode or
preset change. Measured at BALANCE 100 (full wet) with a steady input (`DS_STEADY=1`): silent for
0.7 s on a SECHO change and 1.4 s into RECHO, the firmware uploading the mode's DSP image and then
taking the knobs.

**Fix (DigiSpace and CandyVerb):** each device runs two units. One plays; a mode change (DigiSpace) or
a recalled memory / new algorithm (CandyVerb) goes to the other, which is fed the input from the
start. Once it plays the new mode (DigiSpace: recalled and every knob taken; CandyVerb: the load's
silence of the wet leg over and the signal back, or 1.5 s), it warms up 0.25 s and the output
crosses over in 0.25 s (sin²/cos² for the dry part, sin/cos for the wet, shaped by BALANCE). All
decided per sample, so block-size invariant. The resting unit is not run: steady CPU unchanged, a
change costs a second unit for about 1 to 1.5 s, and a DigiSpace instance opens 0.25 s slower (two
boots). The first recall after boot is still in place, so states load and sound as before.
DigiSpace's control logic moved unchanged into `digiSpaceLib/unit.{h,cpp}`.

**Checks:** DigiSpace matrix 420/420 identical to the build before the change; all 99 CandyVerb
memories at 44.1 and 48 kHz identical; CandyVerb matrix (`cv_matrix.sh`): 0 failures in 348 runs, as before. All 20
DigiSpace mode pairs and CandyVerb memory changes at full wet: no dropout, dips at most 3 dB (a
program's own swell aside: CandyVerb memory 18 builds up over 1.3 s on the unit too), no click.

**The other plug-ins, checked with a program change on a steady input** (`OL_PROGRAM`, `SX_PROGRAM`):
- **OL-3S: fixed 2026-12-05 8:05 AM ET** (was: the whole output, dry too, down about 40 dB for 20 to 100 ms on a
  patch change, then a 10 ms ramp). `ol3sLib/ol3sDevice.{h,cpp}`: `Ol3sDevice` is now two `Ol3s` units (it was
  `Ol3s` plus the factory reset). A program change, or a whole patch DT1 into the temporary buffer (the patch
  manager's load, also inside the controller's edit envelope), goes to the resting unit once 0.5 s has played. That
  unit first gets the playing unit's 100 patch memories (SRAM 0x0000-0x3777, 100 records of 142 bytes, found by
  diffing the Standard and Guitar factory resets; recalls and menus never write there, a patch-99 DT1 lands at
  0x36ed), its System Function block when it differs, and its INPUT level. From the change on it takes all the host's
  MIDI and the editor follows it (`emitFullState`). It plays the new patch once its CSP muted and came back at full
  fader (`CSPDispatcher::isMuted()` / `faderGain()`, new), or 0.5 s with no mute, or 3 s at most; then 0.25 s warm-up and
  a 0.25 s crossover (gains halfway between sin²/cos² and sin/cos: the board cannot read a patch's direct/effect mix,
  so either is within 1.5 dB). Decisions on a 32-sample grid; when nothing is changing the one unit runs the whole
  host block as before. Checks: 356 of 364 matrix hashes identical to the build before; the 8 that changed are the
  `OL_SWEEP` scenes (a program change every 16 blocks, now taken over). `ol_matrix.sh` 0 failures in 306 runs. A
  change at 2 s on a steady input (p0>5, 4>13, 13>40, 40>0, 19>64): no dropout (base -40 to -77 dB), level goes
  straight to the new patch's own; block sizes 32/64/128/256 give one hash. Known limit: a program map edited on the
  panel in the session is not copied (its SRAM place is not found; it is not saved with the session either).
- **Found, not fixed (was there before):** an OL-3S host sample-rate change while playing can give a burst of a few
  samples up to 10x full scale about 0.2 s after the switch (base build, no patch change: `OL_STEADY=1
  OL_RATE=2.4:44100 OL_BLOCK=333`, p0, peak 10.4; `OL_RATE=1.5:44100`, block 256, peak 6.7). The matrix misses it
  (pluck input, peak limit 4). Look at the converter/analog stage on `setSamplerate`.
- **Triplex R, looked at 8:05 AM ET, left as it is:** the old patch keeps playing for about 0.8 s after the change,
  then the SRV-330's mute relay (bit 1 of the relay port, `sxxLib/device.cpp`) cuts the wet leg while the program
  loads, and the new reverb starts from an empty memory: a dip of 3 to 6 dB for about 0.3 s with the dry signal
  untouched and no click (largest steps after the change are the noise input's own). That is the unit's own
  behaviour, not a gap; the same twin cure would hide it if the owner wants that. D and X: under 2 dB, nothing to do.
- **Triplex opens at 1483 pt: answered.** Not the framework: the owner's own configs hold a saved zoom,
  `Triplex-R-330.xml` scale 169.42 (876.5 x 1.694 = 1485 pt), `Triplex-D-330.xml` 158.13, X 100. A window resized
  by its corner is saved as the zoom (`EditorWindow::resized`). Item 3's fixed steps should snap such a value to
  the nearest step on load.

To hear the fix: Actions › "Review plug-ins (macOS)" on `ui/2026-12-05` (it now also builds CandyVerb
and Triplex R/D/X; artifact `tus-effects-macos`).

## Process

- Mockups are approved, so no new boards are needed unless the build differs from them.
- Build on the Mac with the manual workflow: Actions › "Review plug-ins (macOS)", branch
  `ui/2026-12-05` (CandyVerb and Triplex R/D/X added 2026-12-05). The owner runs it, because the
  `gh` token in these sessions is invalid.
- ROMs: from the owner's `~/Documents/The Usual Suspects/<plug-in>/roms` (device bridge, Documents
  folder), copied to `/home/claude/work/rom` (both RE-3 halves), `rom_cv` (DEP-5 ROM-A and ROM-B
  together), `rom_ol`, `rom_r`, `rom_d`, `rom_x`. Never committed.
- Linux build of the renderers: clang 18 rejects the DSP library's GCC flag
  `-fconstexpr-loop-limit`; configure with a clang++ wrapper that swaps it for
  `-fconstexpr-steps=100000000` (CXX=<wrapper>), JUCE plug-ins off, build dir `/home/claude/work/ds-clang`.
- Keep the determinism matrix results the same as before (`scripts/review/*_matrix.sh`, which expect the ROMs under /home/claude/work/rom_*:
  0 failures in 348 / 306 / 894 runs). Interface changes must not change the sound.

## Next chat, in order

1. The interface, items 1 to 7 above (the OL-3S gap is fixed and the Triplex R dip and size answered, see above). It needs the JUCE plug-ins configured (compile-check here, the
   owner's Mac run to see it). Start from the shared bar (item 1) in `jucePluginData` so all five use
   one template, then zoom (3; the Triplex 1483 pt cause is a saved zoom, see above), fold (2), the browser (4) and
   quick list / Save (5), the ▲ ▼ arrows and `background.png` edits (6), A/B (7).
