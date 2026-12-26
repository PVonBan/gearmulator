# Triplex redesign: approved design and build plan (2026-12-06)

Owner approval: menu structure (board T0) 6:59 AM ET; the family design (board T14) 9:22 AM ET; the D-330 and X-330
editor views (boards T15, T16) 11:01 AM ET.
Boards: DCI Design Hub, page "TUS plug-ins" (https://claude.ai/artifact/DgAtSXJwuqG5nyfSfmys7T):
T14 (approved), T0 (approved menu structure), and as reference T6 / T6b (editor views), T8 (Flow lanes),
T9 (Editor button, ▲ ▼), T13 (the layout). Rules: dci-core `DESIGN_GUIDE.md` (approved 2026-12-06).

## The three plug-ins

| Plug-in | Hardware | Look | Name colour | Display |
|---|---|---|---|---|
| R-330 | SRV-330 Dimensional Space Reverb | JV-2080 (black panel, blue #5AA8E6) | blue | one large yellow-green LCD #A3DB1E, dark text #0B1A01 |
| D-330 | SDE-330 Dimensional Space Delay | RSP-550 (black, orange #F07A3C) | orange | yellow-green LED program digits #BDE63C + green LCD #22A80C, dark text |
| X-330 | SDX-330 Dimensional Expander | JP-8000 face in the 2080 blue (#3383B8 → #2A6F9E) | black #0B0B0B | dark LCD #132016, green text #9BE58A |

Colours were sampled from the owner's photo of his RSP-550 and JV-2080 (2026-12-06 7:08 AM); full palettes in the
board generator (`TriplexT14_Family`, palettes `rsp550` / `jv2080` / `jp8000`). They go into the dci-core tokens file
as per-plug-in tokens when that exists.

## The window (editor closed: how every instance opens)

1. **Shared bar** (no fold button any more): ◀ preset ▶ with quick list, ☆, Browser, A | B, OUT trim, Save, ⋯, zoom.
2. **Front panel**, 188 tall at 100 %, two columns:
   - **Left label column** (150 wide): DCI (top of the display band), the model name 34 pt italic bold centred on the
     display's centre line, DIMENSIONAL SPACE (or DIMENSIONAL) ending on the display's bottom line, the last word
     (REVERB / DELAY / EXPANDER) one line below. **Editor** button (96 × 28, ▸ / ▾) at the bottom left.
   - **Control group**, one unit centred horizontally and vertically in the remaining width, all on the display's
     three lines (top: labels; centre: knob centres, algorithm box, power button, model name; bottom: knob values):
     Input knob 52 · display 360 × 92 with ▲ ▼ beside it (each half the display's height; they step presets, and the
     bar's name and quick list follow) · algorithm drop-down (box centred on the centre line) · Mix knob 64 (the focus)
     · Volume knob 52 · power button (bypass, kept as is).
   - **Meter band** under the display, same width: L / R horizontal LED meter, dB scale −36 … 0 / CLIP, **IN | OUT**
     selector at its bottom left (what the meter shows).
   - **About** button (96 × 28, external-link icon) at the far right on the Editor button's line: opens
     https://theusualsuspects.io in the browser.
3. **Separator line.** The Editor button stays above it, always in the same place.
4. **Editor area** below the line, closed by default; opened / closed by the Editor button, saved with the project.
   Same height in every view; the window never resizes when switching views or algorithms.

## The editor (open)

- **View switch** at the top of the editor area: Tabs | Flow | Graph (⋯ › View › Edit view; Ctrl+1 / 2 / 3).
  The selected section is shared by all three views.
- **Tabs** (T1): one tab per function group; groups the algorithm doesn't use are dimmed and say why.
- **Flow** (T2 / T8): the algorithm as blocks left to right, split into up to three rows inside the fixed area; a
  block cap shows its job (time / space / tone / dynamics). Real routing per algorithm from the manuals' block diagrams.
- **Graph** (T5): time picture (pre-delay, early reflections, tail) and frequency picture (damping), draggable,
  computed from the parameters (not an analyser); group tabs below.
- R-330 groups and every parameter with its firmware range: board T0 column 4. D-330 (T15): Delay, Feedback,
  Modulation, Pitch, 3D space, Envelope, Damping, EQ, Control; Graph = taps and repeats over time. X-330 (T16):
  Modulation, Bands, Voices, Detune, Flanger, Space, Mode, EQ, Control; Graph = the L / R LFOs and the band split.
  Flow sizes its blocks from the number of lanes so the chain and the selected block's controls always fit.

## Menus (approved, board T0)

Shared bar items · ⋯ menu: Preset, Edit (undo / redo, copy / paste, initialise), Compare, View (Editor, Edit view,
Zoom, values, tooltips, reset size), MIDI (learn, clear, controller pages, program change map), Unit (ROM info, rate,
reset, latency), Help (manual, shortcuts, report, About) · right-click on every control (type value, default, MIDI
learn / forget, lock, link, copy / paste, add to controller page) · algorithm picker grouped in families · keyboard.
Controller page 1 (R-330): Mix, Time, Pre-delay, Size, High cut, Low cut, ER level, Volume.

## Build plan (next chat)

1. Boards: D-330 and X-330 editor views (Tabs / Flow / Graph); owner approval.
2. Shared code in `framework/juce/jucePluginEditorLib` + `jucePluginData`: the front-panel layout (label column,
   centred control group on the display's lines, horizontal meter with IN | OUT, Editor / About buttons), the editor
   area with the view switch, Tabs pages from the parameter descriptions. RmlUi limits from `tus_ui_handoff_2026-12-05.md`
   apply (no text-overflow, no removing an element inside its own event, flex children need heights in popups).
3. Per plug-in: palette, display style, model text; R-330 first, then D-330, X-330.
4. Flow and Graph views: the block layouts per algorithm family; the two graph controls.
5. DESIGN_GUIDE review checklist, Linux compile check, Mac build on the M5 (dci-amps `mac-run.yml`, runner `dci-mac`,
   checkout `~/dci-cache/gearmulator-ui`), download link for the owner.

## Progress

- 2026-12-06 9:46 AM: R-330 front panel built (4d0757a): T14 panel over the old rack art, page area moved up 92dp,
  folded height 309dp, Editor (lua `editorToggle`) and About (`url` attribute), bar fold hidden when the skin has
  `btEditor`, meter IN | OUT (`btMeterIn` / `btMeterOut`, OUT = the processor's output levels). Mac build OK.
- 2026-12-06 11:05 AM: D-330 (RSP-550 look) and X-330 (JP-8000 look) front panels, the same markup and code.
- 2026-12-06 11:30 AM: the editor area and the T0 menus, all three plug-ins.
  - Views (triplex.lua `setupEditorViews`, triplex.rcss "editor views"): Tabs | Flow | Graph above the pages,
    saved as skin variable `editView`, Ctrl/Cmd+1/2/3. Groups are built from the skin: every `.sec` of the
    algorithm's edit family, then the other effect pages; a page the algorithm doesn't use is a dimmed tab that
    says so (`grpHint`). Family / page conditions are evaluated in lua (the bound classes update a frame later).
  - Flow: IN, the groups in page order as blocks with a coloured cap (time / space / tone / dynamics / modulation)
    and their first control's value, parallel sections (L / R, A / B, bands) as lanes of up to three rows, OUT; the
    selected block's section below. The order is the skin's section order, not yet the manuals' routing.
  - Graph: every section's graph, the selected group's controls with its graph, group tabs below.
  - ⋯ menu (sxxEditor `addMoreMenuSections`, PresetBar `setMoreMenuExtension`): preset copy / paste, View
    (Editor, Edit view, Zoom), MIDI learn, Unit settings, Help (shortcuts, About). Algorithm picker grouped in
    families (combo attribute `families`, juceRmlUi ElemComboBox). Zoom 100-200 % for Triplex (13dp text is 10 pt
    at 100 %), the bar's default steps now 75-200.
- 2026-12-06 1:05 PM: the complete list built (e7c07e5, c8560fd, d44361a); Mac build d44361a installed on the
  owner's Mac and checked in Logic Pro. What was done and what is left, by the list's numbers:
  - Done: 1 approved groups (fixed per plug-in, dimmed when unused, controls by parameter); 2 meter 24 segments on
    -36 .. 0 / CLIP; 3 Flow from the R-330 and D-330 block diagrams in the skins; 4 Graph = the existing graphs
    (time and damping); 5 shared skin script and styles (skins/shared); 6-12 T0 menus and right-click (undo / redo,
    initialise, lanes, compare with level-match, values, tooltips, MIDI clear / controller pages / program change,
    unit info and reset, help); 13 controller pages (CC 102-109, page 1 + one per group + the user's page);
    14 keyboard (Tab, arrows, Enter, [ ], Cmd+Z / S / 1-3; checked headless); 17 contrast checked by
    scripts/triplex_tokens.py (X-330 face now dark print); 21 no RmlUi warnings in the log; 22 tokens in dci-core
    tokens/dci-tokens.json, generated styles; 24 the other TUS plug-ins built and installed; 26 changelog.
  - Found and fixed: the T14 front panel never rendered (LCD canvas filled the panel, the unit art covered the bar)
    since 4d0757a; now checked with scripts/editor_snapshot.sh (pluginTester -window, headless X).
  - 1:40 PM: X-330 Flow redrawn from the block diagrams in the SDX-330 owner's manual (chapter 3, pages 42 to 57,
    supplied by the owner): input mode / L + R sum, pre delays, LFO and chorus lanes, cross mix, pans, 3D effects,
    band splits and mixes, effect / total level, EQ, for all 16 algorithms; stacks of three get a compact block.
    Checked in headless captures of every algorithm. Not yet in the build installed on the Mac.
  - Open: 20 idle editor about 6 % of a core in Logic (52.7 % open vs 46.2 % closed, AUHostingService), over
    the 1 % target, cause not found (frames already idle at 2 per second); host automation in two hosts, preset
    click-free / audition, 1x display and monitor moves, VoiceOver (Logic hosts the AU out of process, keys and the
    reader could not be driven) not run; 23 owner's look; 27 merge to main (not granted).

- Still to do: the complete list (11:45 AM ET), checked against this spec, board T0 and the DESIGN_GUIDE checklist.

  A. Built, but not as approved (fix first)
   1. Group tabs: the approved fixed sets (R-330 T0 column 4; D-330 Delay, Feedback, Modulation, Pitch, 3D space,
      Envelope, Damping, EQ, Control; X-330 Modulation, Bands, Voices, Detune, Flanger, Space, Mode, EQ, Control),
      always all shown, dimmed when unused. Built: the current algorithm's own section names (Taps, Tempo, Pan / 3D...).
   2. Meter scale: approved −36 … 0 / CLIP; built −15 … OVER.
   3. Flow: routing per algorithm from the manuals' block diagrams; built in the pages' section order.
   4. Graph (R-330): the approved time picture (pre-delay, early reflections, tail) and frequency picture (damping);
      built from the existing per-section graphs. Check against T5 / T15 / T16 and add what is missing.
   5. Shared code: the plan puts the panel and editor area in jucePluginEditorLib / jucePluginData; built as three
      copies of the same skin files (triplex.lua / .rcss identical). Move to shared, or record the decision.

  B. T0 menus not built
   6. ⋯ Edit: undo / redo, initialise (copy / paste preset is there).
   7. ⋯ Compare section (A | B on the bar and "Copy A to B" exist).
   8. ⋯ View: values, tooltips (Editor, Edit view, Zoom, default size are there).
   9. ⋯ MIDI: clear all, controller pages, program change map (learn mode is there).
  10. ⋯ Unit: ROM info, rate, reset, latency as entries (now one "Unit settings...").
  11. ⋯ Help: manual, report a problem (shortcuts, About are there).
  12. Right-click on a control: type a value, default, copy value, add to controller page (paste value, MIDI learn /
      forget, lock, link exist).
  13. Controller pages: R-330 page 1 (Mix, Time, Pre-delay, Size, High cut, Low cut, ER level, Volume); D-330 and
      X-330 pages to define and approve.
  14. Keyboard: tab order, visible focus, every control by keyboard, Esc closes popups (only Ctrl+1/2/3 now).

  C. DESIGN_GUIDE checklist not yet run (each passes or is fixed)
  15. Sharp at every zoom on 1x and 2x displays and when moving between monitors; window fits 1366 × 768 at 100 %.
  16. Every gesture in the Controls table; double-click and Alt-click reset; every value typed and shown with its unit.
  17. Contrast measured (4.5 : 1 text, 3 : 1 marks, APCA advisory); no state by colour alone (the dimmed tabs, the
      IN | OUT switch, power).
  18. VoiceOver / Narrator read names and values.
  19. Preset change without clicks; browser audition reverts on Esc; undo / redo; project reload restores the editor
      state, view, A / B; destructive actions confirm; factory presets protected.
  20. Idle editor under 1 % of a core, opens within 300 ms; host automation both ways in two hosts.
  21. No RmlUi / JUCE warnings in the log on open, resize, close.
  22. Colours and sizes from dci-core tokens (the tokens file doesn't exist yet: per-plug-in palettes go there).

  D. Checks and delivery
  23. The owner's look at the c5cac10 build, and fixes.
  24. DigiSpace, CandyVerb, OL-3S still right after the shared bar change (zoom 175 / 200 %, ⋯ menu hook).
  25. 24-segment meters: owner decision (the unit's 7 LEDs a side now).
  26. doc/changelog.txt entry (Triplex: [Imp] new interface) per the repo's release notes rule.
  27. Merge ui/2026-12-05 to main once approved; Mac build of main.

  Outside Triplex, from the same chat: Guitar Shop 0.5.2 interface fixes (queued in its own chat); the offered
  shared-skill write-ups (board method, photo-sampled palettes, twin-unit crossover, SRAM diff by two resets).

## 2026-12-25: boards T17 to T19 built (owner approved T17 12/14, T18 and T19 12/16)

Built on ui/2026-12-05, merged to main at db509c9, installed on the M1 only (old copies in
~/Library/Audio/Plug-Ins/_old_triplex_1225_1150). Tested in Logic Pro and Studio One 7.

Decisions taken in the build (reported to the owner):
- rootScale stays 0.565; the T17 sizes are written in pt and the token generator turns pt into dp.
- Undo and redo buttons are in the shared preset bar, so every TUS effect has them (DigiSpace, OL-3S, CandyVerb too).
- BYPASS moves into the bar for Triplex only; the bar's fold button opens and closes the editor like the
  panel's Editor button.
- The closed algorithm box shows a short family name ("Chorus › Space Chorus"); the menu keeps the full one.
- The Flow view's card shows its controls alone (the graphs are in the Graph view): with them it did not fit.
- Graph view scale: about 1.85 on the X and D as on the boards, 1.35 on the R (three graphs side by side).
- The active A or B shows in the unit's accent; ON and BYPASS are the same width.
- Controller pages: the script's Main page (Input, Algorithm, Mix, Volume) and one page per group already
  exist, so no new data file.

Bugs found and fixed on the way: undo / redo / A/B did nothing on Triplex (non-sysex state), moved the sound
but not the knobs on DigiSpace, CandyVerb and OL-3S; a quick click on BYPASS was missed; the folded OL-3S
picture was squashed; knob rows overflowed their cards in Tabs and Flow.

## 2026-12-26: idle CPU and host automation (all six TUS effects)

Measured on the M1 in a test host (`scripts/hostcheck`, JUCE hosting, real windows, 48 kHz / 512), not in Logic or
Studio One: the chat had no screen access to the M1. Run it as arm64 (the M1's runner is Rosetta) with HOME set to a
folder holding a copy of `Documents/The Usual Suspects`. Percent of one core, VST3.

| | open, over an empty window: before -> now | closed again, over never opened: before -> now |
|---|---|---|
| Triplex X | 1.9 -> 1.0 | 45.7 -> 2.8 |
| Triplex R | 2.7 -> 1.5 | 39.5 -> 2.8 |
| Triplex D | 1.8 -> 1.9 | 43.5 -> 3.0 |
| DigiSpace | 0.9 -> 0.6 | 16.5 -> 1.2 |
| OL-3S | 2.6 -> 2.1 | 19.5 -> 1.8 |
| CandyVerb | 40.6 -> 1.0 | 15.6 -> 1.3 |

(One run each, about +-0.5; "now" is d3a34e7, the last commit after it changed parameter flags only.)

Fixed: endless updates off screen; CandyVerb's display glow counted as a change in every frame; input LEDs of DigiSpace
and CandyVerb up to 2 s late; 15 wake-ups per idle frame; OL-3S 10 ms timer; parameters that change others flagged as
meta (auval failed on all three Triplex units before); no patch reload for an envelope the algorithm does not have.

Open: the same two checks inside Logic Pro and Studio One; Triplex R / D and OL-3S still over the 1 % target; Triplex
closed about 3 %; [CTL] and [NAM] on the R-330 and D-330 return to 0 after being automated; the LED timing was not looked at on screen; the
12/05 VST3s in /Library/Audio/Plug-Ins/VST3 (admin password) share the IDs of the new ones. Old copies on the M1:
~/Library/Audio/Plug-Ins/_old_tus_1226_1754. Not on main yet. Builds reach the M1 through dci-amps `mac-run.yml` on
branch infra/mac-run-token (the job's own token in the run step).
