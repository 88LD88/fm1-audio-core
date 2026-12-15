# AUDIO CORE

AUDIO CORE is a performance-oriented USB multi-effects processor for the
M-VAVE FM-1, built on the fm1-base platform.

## Audio path

The FM-1 routes computer playback into the app's real-time render callback.
The processed stereo signal is returned to the computer as USB recording
input. Audio is 44.1 kHz stereo; the platform's samples are 24-bit.

## Effects

The current effect bank contains seven selectable algorithms:

1. Low-pass filter
2. High-pass filter
3. Soft-clipping drive
4. Tremolo
5. Bitcrush with sample-rate reduction
6. Compressor
7. Stereo feedback delay (up to about 372 ms)

The delay uses a fixed-size ring buffer in the FM-1 pool RAM. The firmware
build checks the actual pool budget rather than assuming memory is available.

## Hardware controls

- **SEL:** select the next effect.
- **FX:** effect bypass.
- **K1:** parameter 1.
- **K2:** parameter 2 on tremolo, bitcrush, compressor and delay; unused on the filters and drive.
- **K3:** wet/dry mix.

| Effect | K1 | K2 |
|---|---|---|
| Low-pass / high-pass | Cutoff, 100–18,000 Hz | — |
| Drive | Drive amount | — |
| Tremolo | Rate, 0.1–12 Hz | Depth |
| Bitcrush | Bit depth, 4–16 bits | Sample hold, 1–32 |
| Compressor | Threshold | Ratio |
| Delay | Time, 10–350 ms | Feedback, up to 85% |
- **SAVE:** store the current effect and parameter settings.
- **MASTER:** final output level, applied by the platform after the app render.

## Build and test

From the repository root:

    python3 tools/build.py app
    python3 tools/build.py app --host

The device build requires the pinned JieLi toolchain and AC79 SDK. The
GitHub Actions workflow builds both the device package and host simulator,
then exercises bypass, filtering, drive, modulation, bitcrush, compression
and delay with generated stereo audio.

## Hardware validation

Before installing a development build, follow [`docs/HARDWARE-VALIDATION.md`](../docs/HARDWARE-VALIDATION.md). Keep the original firmware and a recovery method available.

## Current scope and next work

This is the AUDIO CORE FX target. The current firmware is an experimental
development build, not yet validated on a physical FM-1.

Next engineering work:
- Add resonant/state-variable filter modes and parameter smoothing.
- Improve the delay with tempo sync and a denser room/reverb algorithm.
- Add chorus/flanger and more modulation choices.
- Benchmark worst-case CPU time and test sustained USB streaming on hardware.
- Build a separate AUDIO CORE Synth target for wavetable, FM, granular and
  resynthesis experiments, sharing the DSP foundation where practical.

Spectral resynthesis and larger granular engines are gated on real hardware
benchmarks and the FM-1's memory budget.
