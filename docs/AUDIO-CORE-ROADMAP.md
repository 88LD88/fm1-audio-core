# AUDIO CORE roadmap

## Product definition

AUDIO CORE turns the M-VAVE FM-1 into a real-time stereo audio manipulation
processor for Ableton Live and other USB audio hosts.

Signal path: host stereo playback -> FM-1 USB audio input -> AUDIO CORE DSP ->
FM-1 USB audio return -> host recording/input. The firmware transforms incoming
audio. It is not a standalone synthesizer, playable instrument, MIDI note
generator or oscillator voice engine.

## Phase 1 — USB audio insert foundation

- [x] Dedicated app target and USB stereo routing.
- [x] Stereo low-pass, high-pass, drive, tremolo, bitcrush, compressor and delay.
- [x] Host-simulator regression tests and device package build.
- [ ] Physical latency, control and sustained-stream validation (intentionally deferred).

## Phase 2 — destructive audio manipulation

- [x] Wavefold distortion driven by incoming audio.
- [x] Audio-rate ring modulation of incoming audio.
- [x] Rolling-buffer stutter/repeat processor.
- [x] Two-overlap granular playback of a rolling stereo capture buffer.
- [x] Add freeze/hold capture, reverse playback, variable speed and micro-loop retriggering.
- [x] Add pitch-shifted overlapping grain playback with bounded stereo history.
- [ ] Add feedback routing and effect ordering / serial or parallel chains.

## Phase 3 — deeper time and spectral processing

- [ ] Multi-grain engine with density, size, position, pitch and spray controls.
- [ ] Buffer freeze, loop slicing, tape-stop, micro-loop and beat-repeat tools.
- [x] 256-point stereo FFT spectral freeze with bin shifting and blur/smear.
- [x] Shatter mode: bounded, chaotic forward/reverse slice-jumping through recent stereo audio.
- [x] Freeze/reverse capture modes, micro-loop retrigger and pitch-grain resampling.
- [x] Smoothed parameter controls and mode-entry wet fade to reduce zipper noise and switching clicks.
- [ ] Expand to live spectral resynthesis, spectral feedback and richer phase manipulation.
- [ ] Convolution/reverb and richer modulation effects where CPU permits.

## Engineering rules

- Every DSP mode operates on the live incoming stereo audio stream.
- Preserve stereo unless an effect deliberately changes the stereo image.
- No allocation, file I/O, blocking calls or unbounded work in the audio callback.
- Bound all sample buffers and grain counts; measure RAM, pool, flash and CPU costs.
- Test algorithms in the host simulator before firmware packaging.
- Keep platform code unchanged unless a demonstrated platform defect requires it.
- Do not add standalone note-generation or synth-voice features to AUDIO CORE.
