# AUDIO CORE roadmap

## Product goal

Turn the M-VAVE FM-1 into a compact, performance-oriented audio processor,
then explore synthesis capabilities without compromising the reliability of
the real-time audio path.

## Phase 1 — USB audio processing

- [x] Establish a dedicated app target separate from the upstream template.
- [x] Route computer playback into the app render callback.
- [x] Implement a stereo one-pole low-pass with hardware bypass and cutoff control.
- [ ] Add host-simulator regression tests for pass-through, filtering, bypass,
      MASTER gain and silence when the host is not streaming.
- [ ] Build the device package and inspect flash/RAM/CPU use.
- [ ] Test on physical FM-1 hardware only after host tests pass.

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
