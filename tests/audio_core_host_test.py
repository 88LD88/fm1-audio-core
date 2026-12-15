#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""Exercise AUDIO CORE's USB insert and each DSP mode in the fm1-base host simulator."""
import math
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from host_usb_audio_test import run, wav_read, wav_write  # noqa: E402


def rms(frames):
    vals = [sample for frame in frames for sample in frame]
    return math.sqrt(sum(x * x for x in vals) / max(1, len(vals)))


def launch(exe, out, signal, script, filename, post_script=""):
    out.mkdir(parents=True, exist_ok=True)
    wav_write(out / "audio_core_in.wav", signal)
    run(exe, out, "master 4096\nwait 100\n" + script +
        "\nwav " + filename + "\nusb_play audio_core_in.wav\nwait 1200\n"
        f"expect usb_play_frames {len(signal)}\nexpect app_renders_in >0\n" + post_script + "wavstop\n")
    nch, bits, frames = wav_read(out / filename)
    assert nch == 2 and bits == 16, (filename, nch, bits)
    return frames


def main():
    exe, out = Path(sys.argv[1]), Path(sys.argv[2])
    out.mkdir(parents=True, exist_ok=True)
    count = 44100

    # Bypass must be a transparent stereo insert; settings must save.
    signal = [(round(14000 * math.sin(2 * math.pi * 15000 * i / 44100)),) * 2 for i in range(count)]
    bypass = launch(exe, out / "bypass", signal,
                    "expect mode 0\npress FX\nwait 40\nrelease FX\nexpect enabled 0\n"
                    "expect dirty 1\ntap SAVE\nwait 30\nexpect dirty 0",
                    "bypass.wav")
    start = next(i for i, frame in enumerate(bypass) if frame != (0, 0))
    bypass_ratio = rms(bypass[start:start + count]) / rms(signal)
    assert 0.90 <= bypass_ratio <= 1.05, ("bypass level", bypass_ratio)

    # LPF: 15 kHz should be attenuated at the default ~11.9 kHz cutoff.
    lpf = launch(exe, out / "lpf", signal, "expect mode 0\nexpect enabled 1", "lpf.wav")
    start = next(i for i, frame in enumerate(lpf) if frame != (0, 0))
    lpf_ratio = rms(lpf[start:start + count]) / rms(signal)
    assert 0.30 <= lpf_ratio <= 0.75, ("low-pass attenuation", lpf_ratio)

    # HPF: low-frequency material should be rejected.
    low = [(round(14000 * math.sin(2 * math.pi * 100 * i / 44100)),) * 2 for i in range(count)]
    hpf = launch(exe, out / "hpf", low, "tap SEL\nwait 30\nexpect mode 1", "hpf.wav")
    start = next(i for i, frame in enumerate(hpf) if frame != (0, 0))
    hpf_ratio = rms(hpf[start:start + count]) / rms(low)
    assert hpf_ratio < 0.25, ("high-pass low-frequency rejection", hpf_ratio)

    # Drive should add harmonics and raise the RMS of a moderate-level sine.
    mid = [(round(20000 * math.sin(2 * math.pi * 440 * i / 44100)),) * 2 for i in range(count)]
    drive = launch(exe, out / "drive", mid, "tap SEL\nwait 20\ntap SEL\nwait 30\nexpect mode 2", "drive.wav")
    start = next(i for i, frame in enumerate(drive) if frame != (0, 0))
    drive_ratio = rms(drive[start:start + count]) / rms(mid)
    assert drive_ratio > 1.10, ("drive gain", drive_ratio)

    # Tremolo: a nonzero depth must reduce average RMS.
    trem = launch(exe, out / "tremolo", mid,
                  "tap SEL\nwait 20\ntap SEL\nwait 20\ntap SEL\nwait 30\nexpect mode 3",
                  "tremolo.wav")
    start = next(i for i, frame in enumerate(trem) if frame != (0, 0))
    trem_ratio = rms(trem[start:start + count]) / rms(mid)
    assert 0.65 <= trem_ratio <= 0.98, ("tremolo depth", trem_ratio)

    # Bitcrush: the sample-and-hold plus quantizer should reduce the number of unique levels.
    crush = launch(exe, out / "bitcrush", signal,
                   "tap SEL\nwait 20\ntap SEL\nwait 20\ntap SEL\nwait 20\ntap SEL\nwait 30\nexpect mode 4",
                   "bitcrush.wav")
    start = next(i for i, frame in enumerate(crush) if frame != (0, 0))
    unique_levels = len({frame[0] for frame in crush[start:start + count]})
    assert unique_levels < 700, ("bitcrush level count", unique_levels)

    # Compressor: a hot signal should be reduced after the envelope detector settles.
    hot = [(round(28000 * math.sin(2 * math.pi * 440 * i / 44100)),) * 2 for i in range(count)]
    comp = launch(exe, out / "compressor", hot,
                  "tap SEL\nwait 20\ntap SEL\nwait 20\ntap SEL\nwait 20\ntap SEL\nwait 20\ntap SEL\nwait 30\nexpect mode 5",
                  "compressor.wav")
    start = next(i for i, frame in enumerate(comp) if frame != (0, 0))
    comp_ratio = rms(comp[start + 5000:start + count]) / rms(hot[5000:])
    assert 0.55 <= comp_ratio <= 0.95, ("compressor gain reduction", comp_ratio)

    # Delay: default time is about 234 ms; a single impulse must return in the wet path.
    impulse = [(12000, 12000)] + [(0, 0)] * (count - 1)
    delay = launch(exe, out / "delay", impulse,
                   "tap SEL\nwait 20\ntap SEL\nwait 20\ntap SEL\nwait 20\ntap SEL\nwait 20\n"
                   "tap SEL\nwait 20\ntap SEL\nwait 30\nexpect mode 6",
                   "delay.wav")
    peak = max(max(abs(l), abs(r)) for l, r in delay[9500:11500])
    assert peak > 5000, ("delay echo missing", peak)


    # Wavefold and ring modulation must substantially transform incoming material.
    def mode_script(taps, mode):
        return "".join("tap SEL\nwait 20\n" for _ in range(taps)) + f"expect mode {mode}"

    wave = launch(exe, out / "wavefold", mid, mode_script(7, 7), "wavefold.wav")
    start = next(i for i, frame in enumerate(wave) if frame != (0, 0))
    wave_diff = rms([(wave[start + i][0] - mid[i][0], wave[start + i][1] - mid[i][1])
                     for i in range(count)])
    assert wave_diff > rms(mid) * 0.20, ("wavefold did not reshape audio", wave_diff)

    ring = launch(exe, out / "ringmod", mid, mode_script(8, 8), "ringmod.wav")
    start = next(i for i, frame in enumerate(ring) if frame != (0, 0))
    ring_diff = rms([(ring[start + i][0] - mid[i][0], ring[start + i][1] - mid[i][1])
                     for i in range(count)])
    assert ring_diff > rms(mid) * 0.05, ("ring mod did not alter audio", ring_diff)

    # Stutter must produce a held/repeating captured loop; granular must emit
    # non-silent transformed material after its bounded capture history fills.
    stutter = launch(exe, out / "stutter", mid, mode_script(9, 9), "stutter.wav")
    start = next(i for i, frame in enumerate(stutter) if frame != (0, 0))
    assert rms(stutter[start + 3500:start + count]) > 1000, "stutter output missing"

    grain = launch(exe, out / "grain", mid, mode_script(10, 10), "grain.wav")
    start = next(i for i, frame in enumerate(grain) if frame != (0, 0))
    grain_diff = rms([(grain[start + i][0] - mid[i][0], grain[start + i][1] - mid[i][1])
                      for i in range(count)])
    assert grain_diff > rms(mid) * 0.10, ("granular mode did not transform audio", grain_diff)


    # Shatter must jump through recent audio slices, including reverse slices.
    shatter = launch(exe, out / "shatter", mid, mode_script(12, 12), "shatter.wav")
    start = next(i for i, frame in enumerate(shatter) if frame != (0, 0))
    shatter_segment = shatter[start + 3000:start + count]
    assert rms(shatter_segment) > 500, "shatter output missing"
    shatter_diff = rms([(shatter[start + 3000 + i][0] - mid[3000 + i][0],
                         shatter[start + 3000 + i][1] - mid[3000 + i][1])
                        for i in range(count - 3000)])
    assert shatter_diff > rms(mid[3000:]) * 0.20, ("shatter did not scramble slices", shatter_diff)

    # Spectral freeze must capture a frame, shift/smear bins, and sustain the result.
    spectral = launch(exe, out / "spectral", mid, mode_script(11, 11), "spectral.wav",
                      "expect spectral_frozen 1\nexpect spectral_peak >0\n")
    start = next(i for i, frame in enumerate(spectral) if frame != (0, 0))
    spectral_segment = spectral[start + 512:start + count]
    assert rms(spectral_segment) > 500, "spectral freeze output missing"
    spectral_diff = rms([(spectral[start + 512 + i][0] - mid[512 + i][0],
                          spectral[start + 512 + i][1] - mid[512 + i][1])
                         for i in range(count - 512)])
    assert spectral_diff > rms(mid[512:]) * 0.10, ("spectral shift did not transform audio", spectral_diff)

    # Freeze and reverse must capture recent stereo history and sustain it.
    freeze = launch(exe, out / "freeze", mid, mode_script(13, 13), "freeze.wav",
                    "expect buffer_frozen 1\\nexpect buffer_peak >0\\n")
    start = next(i for i, frame in enumerate(freeze) if frame != (0, 0))
    freeze_tail = freeze[start + 6000:start + count]
    assert rms(freeze_tail) > 500, "freeze failed to hold captured audio"
    freeze_diff = rms([(freeze[start + 6000 + i][0] - mid[6000 + i][0],
                        freeze[start + 6000 + i][1] - mid[6000 + i][1])
                       for i in range(count - 6000)])
    assert freeze_diff > rms(mid[6000:]) * 0.10, ("freeze did not hold its captured window", freeze_diff)

    reverse = launch(exe, out / "reverse", mid, mode_script(14, 14), "reverse.wav")
    start = next(i for i, frame in enumerate(reverse) if frame != (0, 0))
    reverse_tail = reverse[start + 6000:start + count]
    assert rms(reverse_tail) > 500, "reverse playback missing"
    reverse_diff = rms([(reverse[start + 6000 + i][0] - mid[6000 + i][0],
                         reverse[start + 6000 + i][1] - mid[6000 + i][1])
                        for i in range(count - 6000)])
    assert reverse_diff > rms(mid[6000:]) * 0.10, ("reverse did not reverse captured audio", reverse_diff)

    # Micro-loop must sustain a short repeated capture; pitch grains must resample it.
    micro = launch(exe, out / "microloop", mid, mode_script(15, 15), "microloop.wav")
    start = next(i for i, frame in enumerate(micro) if frame != (0, 0))
    assert rms(micro[start + 3000:start + count]) > 500, "micro-loop output missing"
    micro_diff = rms([(micro[start + 3000 + i][0] - mid[3000 + i][0],
                       micro[start + 3000 + i][1] - mid[3000 + i][1])
                      for i in range(count - 3000)])
    assert micro_diff > rms(mid[3000:]) * 0.10, ("micro-loop did not repeat captured material", micro_diff)

    pitch = launch(exe, out / "pitchgrain", mid, mode_script(16, 16), "pitchgrain.wav")
    start = next(i for i, frame in enumerate(pitch) if frame != (0, 0))
    pitch_tail = pitch[start + 5000:start + count]
    assert rms(pitch_tail) > 500, "pitch-grain output missing"
    pitch_diff = rms([(pitch[start + 5000 + i][0] - mid[5000 + i][0],
                       pitch[start + 5000 + i][1] - mid[5000 + i][1])
                      for i in range(count - 5000)])
    assert pitch_diff > rms(mid[5000:]) * 0.05, ("pitch-grain did not resample audio", pitch_diff)

    print("  ok AUDIO CORE modes: bypass, low-pass, high-pass, drive, tremolo, bitcrush, compressor, delay, wavefold, ringmod, stutter, grain, spectral, shatter, freeze, reverse, microloop, pitch grain")
    print(f"     measured ratios: bypass {bypass_ratio:.3f}, LPF {lpf_ratio:.3f}, HPF {hpf_ratio:.3f}, "
          f"drive {drive_ratio:.3f}, tremolo {trem_ratio:.3f}, compressor {comp_ratio:.3f}; "
          f"bitcrush levels {unique_levels}, delay peak {peak}")


if __name__ == "__main__":
    main()
