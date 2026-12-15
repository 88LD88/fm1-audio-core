# AUDIO CORE

AUDIO CORE is custom audio-processing firmware for the M-VAVE FM-1, built on
fm1-base.

## First milestone: USB audio processor

The first app routes the computer's USB playback into the FM-1 audio render
callback and sends the processed signal back to the computer as USB recording
input. The initial DSP is a stereo one-pole low-pass filter.

- **FX button:** toggle the filter.
- **K1 encoder:** adjust cutoff from 100 Hz to 18 kHz in 250 Hz steps.
- **MASTER:** output level.
- **Audio rate:** 44.1 kHz, stereo, 24-bit platform samples.

The input route is enabled with plat_usb_audio_route(1) at startup. The
computer's signal is read only inside app_render() using plat_usb_audio_in().

## Build and test

From the repository root:

    python3 tools/build.py app --host

The physical FM-1 build requires the JieLi toolchain and AC79 SDK as described
in the root README.

## Roadmap

1. Verify transparent USB audio routing and the first filter in the host simulator.
2. Add filter modes and resonance with measured CPU headroom.
3. Add delay, distortion, modulation and dynamics.
4. Add sample playback and granular processing.
5. Explore wavetable, FM and sample resynthesis as separate, resource-budgeted
   synthesis features or a dedicated firmware target.
