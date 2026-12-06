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
- Still to do (the whole list, 11:40 AM ET):
  1. Flow routing per algorithm from the SRV / SDE / SDX-330 manuals' block diagrams (now: the pages' section order).
  2. T0 items not built: Edit (undo / redo, initialise), Compare section, MIDI (clear all, controller pages, program
     change map), Unit (ROM info, rate, reset, latency as their own entries; now one "Unit settings..."), and on the
     control right-click: type a value, default, add to controller page (paste value, MIDI learn, lock, link exist).
  3. The full DESIGN_GUIDE review checklist (contrast measured, keyboard focus visible, targets at 100 %); only the
     text floor and zoom range were checked.
  4. The owner's visual check of c5cac10 and any fixes from it.
  5. 24-segment meters (open question; the unit's 7 LEDs a side now).
  6. Merge ui/2026-12-05 to main (tools/merge_main.sh --wait) once the owner approves the look.