# AUDIO CORE roadmap

## Product goal

Turn the M-VAVE FM-1 into a compact, performance-oriented audio processor,
then explore synthesis capabilities without compromising the reliability of
the real-time audio path.

## Phase 1 — USB audio processing

- [x] Establish a dedicated app target separate from the upstream template.
- [x] Route computer playback into the app render callback.
- [x] Implement a stereo low-pass and high-pass filter, drive, tremolo, bitcrush,
      compressor and stereo feedback delay.
- [x] Add host-simulator regression tests for bypass, filtering and each effect mode.
- [x] Build the device package and inspect flash/RAM/pool use.
- [ ] Benchmark worst-case CPU time and sustained USB streaming on physical FM-1.
- [ ] Verify controls, audio level and latency on physical hardware.

## Phase 2 — DSP foundation

- Parameter smoothing and click-free state changes.
- Filter modes (low-pass, high-pass and band-pass), resonance and drive.
- Delay, saturation, modulation and dynamics.
- CPU-budget measurements per block; no allocation, file I/O or blocking calls
  in the audio callback.

## Phase 3 — sample engine

- Sample loading and bounded memory management.
- Playback, looping, pitch and envelopes.
- Resampling and time manipulation, subject to available memory and CPU.

## Phase 4 — synthesis research

- Wavetable and FM synthesis.
- Granular synthesis with strict grain/voice limits.
- Spectral analysis and sample resynthesis as an experimental, separately
  benchmarked feature.
- Decide whether synthesis belongs in this firmware or a separate target only
  after measuring real hardware limits.

## Engineering rules

- Preserve upstream platform code unless a demonstrated platform defect requires a change.
- Keep app code under app/ and DSP modules under app/dsp/.
- Test DSP on the host before flashing hardware.
- Never assume an algorithm is viable on the FM-1 until its CPU, RAM and flash
  costs are measured on the actual target.
