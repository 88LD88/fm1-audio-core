# AUDIO CORE Synth

A separate instrument target for the M-VAVE FM-1. It shares the fm1-base platform with AUDIO CORE FX but has its own app identity, settings, DSP and build package. The FX target is not modified.

## Current engine

- Eight-voice polyphony with oldest-voice stealing.
- Four interpolated single-cycle wavetable shapes: sine, triangle, saw and pulse.
- Four-operator FM voice path with adjustable ratio and modulation index.
- Per-voice ADSR amplitude envelope.
- LFO pitch modulation.
- Resonant low-pass tone shaping.
- USB/TRS MIDI note input and USB MIDI output from the FM-1 keys.
- Patch settings persistence.

## Controls

- **SEL / PRESET:** next oscillator waveform.
- **FX:** toggle FM.
- **K1:** filter cutoff.
- **K2:** FM modulation index.
- **K3:** attack.
- **K4:** release.
- **OCT- / OCT+:** keyboard octave.
- **SAVE:** save patch.
- **MASTER:** output level.

## Build

The host compile runs before the device toolchain setup so C/DSP integration failures surface quickly; its console output is retained as a CI artifact.

    python3 tools/build.py synth
    python3 tools/build.py synth --host

The DSP is compiled as an optimized translation unit. This first instrument milestone is a playable polyphonic oscillator/FM engine. Sample loading, granular playback, wavetable-bank import and spectral resynthesis are separate stages; they are not claimed as implemented by this build.
