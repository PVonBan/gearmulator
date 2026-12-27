# The eight older TUS plug-ins: baseline, new build, playbook plan (2026-12-26)

Osirus, OsTIrus, Vavra, Xenia, NodalRed2x, JE8086, Jade, JadeFX. Stock 2.2.29 VST3 (/Library, 12/04) against 2.2.30 built
from ui/2026-12-05 at 0d98151. M1, `scripts/hostcheck` (hostcheck_synth.mm, hostcheck_rates.mm), 48 kHz / 512. Not run in
Logic Pro or Studio One.

## Idle editor, main thread, percent of one core (one run each, about +-0.5)

| | open: 2.2.29 -> new | closed again: 2.2.29 -> new |
|---|---|---|
| Osirus | 0.6 -> 0.3 | 0.8 -> 0.8 |
| OsTIrus | 4.3 -> 4.0 | 3.3 -> 1.1 |
| Vavra | 0.4 -> 0.1 | 0.5 -> 0.4 |
| Xenia | 0.4 -> 0.5 | 0.7 -> 0.6 |
| JE8086 | 0.5 -> 0.3 | 0.7 -> 0.5 |
| Jade | 1.5 -> 0.8 | 1.5 -> 1.1 |
| JadeFX | 0.9 -> 0.4 | 0.8 -> 0.6 |
| NodalRed2x (no ROM) | 0.9 -> 0.4 | 0.6 -> 0.1 |

Open is over an empty window, closed over never opened. The emulation runs on threads of its own; whole-process figures
move by several percent from run to run, so only the main thread is compared.

## Other results

- Host to plug-in: 150 controls per VST3 and 200 per AU held (AU values read back from the plug-in). Plug-in to host: every
  gesture of 830 to 1470 drags per plug-in balanced; 7 to 50 controls reached per plug-in, not all.
- Sound at 44.1 / 48 / 96 / 192 kHz and blocks 37 / 64 / 512 / 1024, fresh and switched in one instance: always present, no
  non-finite sample (all but NodalRed2x; new build).
- auval passes on the seven AUs tried. Right after a copy it says "didn't find the component": macOS has not registered it yet.
- NodalRed2x: no sound in either version. It rejects both files in its roms folder (Nord Lead 1 and Nord Lead 2 dumps by their
  names; the loader looks for the key "nr2\0nL2\0"). It needs a Nord Lead / Rack 2x firmware. Its AU was installed, not validated.

## To look at (the same in both versions)

- Values that come back different after a project reload with every control moved: Vavra 11 of 150 (effect settings, probably
  sharing storage between effect types), OsTIrus 2 (vocoder bands, delay LFO shape), Xenia 2 (LFO rates 95 -> 96), JE8086 1
  (chorus type). Shared storage would be normal; not verified.
- OsTIrus 4 % on the main thread with the editor open and nothing playing.

## Installed on the M1

~/Library/Audio/Plug-Ins VST3, AU, CLAP, all eight. The 2.2.29 VST3s in /Library/Audio/Plug-Ins/VST3 have the same IDs.

## The review playbook on emulators

dci-core PLUGIN_REVIEW_PLAYBOOK.md is for circuit models. Here the firmware makes the sound, so:

| Playbook step | On an emulator |
|---|---|
| 0 CI | as is: build on the M5, install on the M1 through mac-run |
| 1 Review | as is, headless with the product's test console: finite, two runs bit-identical, block-size and rate independence |
| 2 Stability | bypass, program changes, rate switches, project reload (the list above), stuck notes, transport |
| 3 Optimise | as is; every change must be bit-identical to the step before |
| 4, 5 Noise and THD against the netlist | not applicable: no netlist. Compare with recordings of the unit where one exists |
| Interface | DESIGN_GUIDE checklist, as for the six effects |
| Release | auval, hostcheck, both hosts |

DigiSpace, CandyVerb, OL-3S and Triplex had this treatment (the review files of 2026-12-04). Suggested order: JE8086, Osirus,
OsTIrus, Vavra, Xenia, Jade with JadeFX, NodalRed2x once it has a firmware. One plug-in per run.

JE8086 done 2026-12-27: doc/je8086_review_2026-12-27.md. Next: Osirus.
