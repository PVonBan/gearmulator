# CandyVerb, OL-3S and Triplex review (2026-12-04)

Local only: nothing committed or pushed. Same adapted playbook as DigiSpace (doc/digispace_review_2026-12-04.md).
ROMs were copied outside git (/home/claude/work/rom_*), never committed. Reference build: clang + LTO (same-compiler
hashes only).

## Test tools added (headless, deterministic, same options as digiSpaceRender)
- candyverb/candyVerbTestConsole/candyVerbRender   scenes m<0..98>, a<alg>:<type>:<input>:<balance>
- ol3s/ol3sTestConsole/ol3sRender                  scenes p<0..127> (program change)
- sxx330/sxxTestConsole/sxxRender                  scenes p<0..127>; runs at the device's own 44.1 kHz
- Env: *_BLOCK, *_RATE=<sec>:<rate>, *_SWEEP=1, *_TRANSPORT=<sec>, *_SILENT=<sec> (prefix CV_, OL_, SX_; SX has no rate switch).
- The non-finite check reads the float's exponent bits: std::isfinite is folded away under -ffast-math (compiler warned).
  Also applied to digiSpaceRender.

## Results
| Product | Block-size invariance | Matrix | CPU (1 core, 20 s audio) |
|---|---|---|---|
| CandyVerb | already invariant (64..1000, 3 rates) | 348 runs, 0 failures | 6.5-8.4 % |
| OL-3S | was NOT; fixed (see below) | 306 runs, 0 failures | 4.5-8.4 % |
| Triplex R/D/X-330 | invariant (32..1000) | 894 runs, 0 failures | R 15 %, D 4-7 %, X 3-5 % |

Matrix = 100 % deterministic twice, no non-finite, peak under 4, block size 64 vs 777, rate switches, parameter or
program sweeps, transport stop/start, silent tail.

## OL-3S: two block-size bugs fixed (ol3sLib/ol3s.cpp, ol3s.h)
1. The control logic (edit queue, auto-exit, state refresh, panel mode) ran once per host block, so a program change
   or edit landed up to one block late: 64 vs 1000 samples differed by -52 dB after a program change.
2. The converter clock (32 vs 48 kHz) switched on a host block edge, so blocks under 48 samples diverged for the rest of
   the run (-25 dB). The first fix attempt picked the converter bridge before the switch, which was wrong; the bridge is
   now chosen after the control step.
Fix: processHostAudio runs the control step on a fixed interval of host samples (rate / 1000, about 1 ms) counted from
the first sample, in chunks. Result: identical hashes at 16, 32, 64, 1000 and 4096 samples; at 64 samples the output
equals the old code (p10 82652270795ec98d, unchanged). Sound change: none at typical blocks; it removes jitter.

## CandyVerb
No timing bug. Interface: the DigiSpace bar was ported (preset arrows and list of the 99 memories in groups of ten, user
presets with SAVE / DELETE as .cvpreset files, live value readout, output trim, zoom). Not run in the real editor (no
GL here); the three plug-in .cpp files compile against the real headers. One thing to watch on first run: "modified *"
compares what the firmware is sent, and a value the firmware clamps could show the star on a few memories.

## Triplex
Block-invariant, cheap. R-330 is the heaviest (two CSPs). No change. Interface suggestions only, see below.

## Interface suggestions (not applied)
- OL-3S and Triplex already have patch managers and large faceplates. Candidates: the value readout under the cursor
  (FocusedParameterValue), an output trim (Processor::setOutputGain) and zoom buttons like the DigiSpace and CandyVerb
  bar, a visible BYPASS state on Triplex, and an INPUT overload indicator on the OL-3S.
