# DigiSpace review, 2026-12-04

Scope: stability, performance and sonics of the DigiSpace device (digiSpaceLib), measured headless with the new
`digiSpaceRender` tool (source/ronaldo/digispace/digiSpaceTestConsole). RE-3 firmware 1.0.0 (A/B lanes) supplied by the
owner, never committed.

## Tool
`digiSpaceRender <rom> <rate> <seconds> <scene> [out.wav]`; scene `m<0..24>` (factory memory) or
`k<mode>:<mask>:<input>:<balance>` (knob ends). A fixed synthetic stereo programme goes in; an FNV-1a hash of the output
bits, peak, largest sample step, DC and the non-finite count come out. `DS_BLOCK=<n>` sets the host block size.

## Baseline (before)
- 420 scenes (25 factory memories + 80 knob-end settings, at 44.1 / 48 / 96 / 192 kHz): all output finite, two runs
  bit-identical. Peak 1.99 FS (the converter clips about 4 dB above host full scale by design).
- Block-size dependence: the same scene at host blocks of 1, 37, 256, 1024 and 4096 gave a different output every time
  (null against the 256 render only -11 to -15 dB, not settling over 6 s).

## Fixed: control logic ran once per host block (stability)
`Device::update` is the state machine that recalls programs and steps the knobs, and it took one decision per host
block. A big buffer made recalls and knob sweeps slow, a small one fast, so the same patch played differently at
different buffer sizes and an offline bounce differed from a live render. It now runs at a fixed interval of host
samples (about 1 ms, counted from the first sample), together with the meter and the analog path. Result:
bit-identical output across block sizes 1 / 37 / 256 / 1024 / 4096 for 18 of 18 scene / rate combinations tested
(3 rates x 6 scenes), where it was 0 of 18 before. The new code at any block size is bit-identical to the old code at
a 48-sample block at 48 kHz (6 of 6 scenes), so nothing else in the sound moved; what is declared is that the
reference timing is now 1 ms control steps instead of "once per block".
After: 420 / 420 scenes finite, two runs bit-identical.

## Performance (measured, nothing taken)
callgrind, clang + LTO (the macOS / Windows configuration), 48 kHz, factory memory 1: about 0.59 G instructions per
second of audio, about 6.5 % of one core on the 2-core Linux box; the boot (6 s of board time in the constructor)
costs about 2.1 G instructions (about 0.15 s at load). Per audio second: MB87126 reverb chip 22 %,
HostRateBridge wet() + nextFeed() 24 %, MCS-96 firmware CPU about 25 %, AnalogIo wetTick + feedTick 15 %.
Not taken: the chip code is hand-unrolled integer fixed point; the bridge sums in a fixed order (a vectorised
reduction would change the output at rounding level, about -150 dBFS) and is shared by other devices. Each is worth
under 1.5 % of a core; revisit only with a Mac measurement.
On Linux with GCC (no LTO, by the project's setting) the MCS-96 accessors are not inlined (about 15 % of
instructions); the shipped clang / MSVC builds do inline them.

## Sonics
No change. The device runs the unit's firmware; nothing was found that traces to the firmware or the analog
model, and without a unit to capture there is no reference to fit to.

## Left
- Mid-run sample-rate switch, parameter sweeps and transport reset were not exercised by the tool yet.
- The tool needs the ROM, so the CI runs belong on the machine that holds it (never in git).

## Addendum: interface work and the remaining stress tests (same day, uncommitted)

Interface (digiSpaceJucePlugin): a 40 dp preset bar under the panel. Value readout of the knob under the mouse
(FocusedParameterName / FocusedParameterValue, filled by the framework, the unit's 0..99 display values); previous / next
arrows around the preset name; a click on the name opens the list (five modes, five memories each, then the user's
presets); SAVE writes the knobs as a user preset (`Presets/<name>.dspreset` next to the plug-in's settings file, a number
is added to a name another preset has; saving the current user preset overwrites it); DELETE (user presets only, asks
twice); `*` after the name when the mode or a knob differs from the preset. INPUT and DRY/WET are not stored in presets,
as with the unit's memories. The host's program list stays the 25 factory memories. Knobs the mode fixes (the firmware's
`knobActive()`) are dimmed and now also ignore the mouse and the wheel. The current preset is saved in the project
(chunk DSPU, by name). Zoom (Ctrl + wheel / +/-), double-click reset, Shift/Ctrl/Alt fine adjust already came from the
framework.

Checked: the three changed plug-in sources compile against the real JUCE / RmlUi headers (-fsyntax-only). NOT checked:
the editor running (no GL/ALSA headers here); the Chrome preview in work/preview is a layout approximation, not the
RmlUi renderer.

Stress tests (digiSpaceRender, DS_RATE / DS_SWEEP / DS_TRANSPORT): 100 runs, 10 scenes, mid-run rate switches
(48k->96k, 96k->44.1k, 44.1k->192k, 192k->48k, 48k->48k), a knob sweep every block, host stop/start with reset on
transport, and all three together: finite, bounded (peak <= 4) and bit-identical between two runs in every one.

### Second round (same day): output trim, zoom buttons, and a Clear that was NOT shipped

- Bar now also has OUT (the framework's output gain, -24..+24 dB in half dB steps, drag / wheel / double-click for
  exactly 0 dB; the same value as the Settings slider, saved with the project) and zoom - / + through the framework's
  50..400 % list (the Settings dialog, the context menu and Ctrl + wheel already offered it).
- Clear (silence the echo / reverb tail) was built and backed out. The command, a 20 ms fade around
  `MB87126::clearMemory()` (and a variant that also zeroed the chip's frame-edge carries) was measured with
  DS_SILENT / DS_CLEAR in digiSpaceRender: with every knob at maximum the runaway echo fell only 18 dB (RMS 0.064 ->
  0.008) and stayed there; clearing again every 100 ms did not lower it, so what keeps ringing is not recirculating
  DRAM; on ordinary tails (m2, m13) the clear raised the tail 4x for ~0.3 s (a re-settling transient) instead of
  silencing it. The library is back to the verified state (m0 and m13 bit-identical to the earlier verified build).
  Open question for a later round: what state outside the chip's DRAM carries that signal (the framework's own "reset
  on transport", which uses the same clearMemory(), may share the residual).
