# TUS interface work: hand-off (2026-12-05 4:00 AM ET)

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

## Approved, to build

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

## Open bug: DigiSpace mode buttons

The owner reports that clicking a mode does nothing in the build installed from
`review/2026-12-04`. The engine is fine: `DS_MODE` changes the output for modes 1, 2 and 4
through the same SetParam path the plug-in uses. The skin and the `ElemButton` radio binding look
correct on reading. The owner was asked:

1. Does the lit label move to the clicked mode?
2. Does the mouse wheel over the mode names change it?
3. Does the sound change after about 0.5 s?

Read their answer first, then fix it as part of the DigiSpace rework.

## Process

- Mockups are approved, so no new boards are needed unless the build differs from them.
- Build on the Mac with the manual workflow: Actions › "Review plug-ins (macOS)", branch
  `ui/2026-12-05`. Add CandyVerb and the three Triplex synths to its configure flags. The owner
  runs it, because the `gh` token in these sessions is invalid.
- Keep the determinism matrix results the same as before (`scripts/review/*_matrix.sh`, which expect the ROMs under /home/claude/work/rom_*:
  0 failures in 348 / 306 / 894 runs). Interface changes must not change the sound.
