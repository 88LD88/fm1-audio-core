# AUDIO CORE FX — hardware validation checklist

This is a development firmware. The device build and host DSP tests pass, but
the physical FM-1 has not yet been tested. Keep the original firmware and a
known recovery method available before installing any development package.

## Before installation

- [ ] Confirm the unit is an M-VAVE FM-1 and that the firmware package is the
      AUDIO CORE FM-1 development build.
- [ ] Back up the currently installed firmware/settings using the supported
      FM-1 backup/update workflow.
- [ ] Keep the original firmware package available for recovery.
- [ ] Use a reliable USB cable and connect directly to the computer.

## First boot

- [ ] Confirm the AUDIO CORE splash and main effect screen appear.
- [ ] Confirm macOS enumerates the FM-1 as a USB audio device in both playback
      and recording directions.
- [ ] Confirm the unit remains connected without repeated USB disconnects.
- [ ] Start with the computer and MASTER output levels turned down.

## Audio path

- [ ] Send a low-level stereo test signal from the computer to the FM-1.
- [ ] Record the FM-1's USB audio input in the DAW.
- [ ] Toggle FX to bypass and confirm clean stereo pass-through.
- [ ] Select each effect and confirm the output changes as expected.
- [ ] Check left/right channels independently and together.
- [ ] Check for clipping, clicks, dropouts, unexpected feedback and excessive
      latency during sustained playback.

## Controls and persistence

- [ ] SEL cycles through all seven effects.
- [ ] FX toggles bypass.
- [ ] K1 changes parameter 1.
- [ ] K2 changes parameter 2 on tremolo, bitcrush, compressor and delay.
- [ ] K3 changes wet/dry mix.
- [ ] SAVE stores the current mode and parameter values across a reboot.

## Recovery

If the device does not enumerate, produces unstable audio, or fails to boot,
stop testing and restore the backed-up original firmware using the supported
FM-1 recovery/update procedure. Do not repeatedly power-cycle during an update.

## Current build limitations

- USB audio processing only; Bluetooth MIDI is disabled in this target.
- The delay is a feedback delay, not a full reverb.
- The firmware has not yet been characterized for long-duration latency,
  worst-case CPU load or physical audio quality.
- Synthesis, granular sample playback and spectral resynthesis are not part of
  this FX build; they are planned for a separate AUDIO CORE Synth target.
