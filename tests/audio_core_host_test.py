#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""Exercise AUDIO CORE's USB route and filter in the fm1-base host simulator."""
import math
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from host_usb_audio_test import run, wav_read, wav_write  # noqa: E402


def rms(frames):
    vals = [sample for frame in frames for sample in frame]
    return math.sqrt(sum(x * x for x in vals) / max(1, len(vals)))


def main():
    exe, out = Path(sys.argv[1]), Path(sys.argv[2])
    out.mkdir(parents=True, exist_ok=True)
    count = 44100
    signal = [(round(14000 * math.sin(2 * math.pi * 15000 * i / 44100)),) * 2 for i in range(count)]
    wav_write(out / "audio_core_in.wav", signal)

    # The first run bypasses the filter: it must behave as a clean stereo USB insert.
    run(exe, out, "master 4096\nwait 100\nexpect cutoff_hz 12000\npress FX\nwait 40\nrelease FX\n"
                  "expect filter_enabled 0\nexpect dirty 1\ntap SAVE\nwait 30\nexpect dirty 0\n"
                  "wav bypass.wav\nusb_play audio_core_in.wav\nwait 1200\n"
                  f"expect usb_play_frames {count}\nexpect app_renders_in >0\nwavstop\n")
    nch, bits, bypass = wav_read(out / "bypass.wav")
    assert nch == 2 and bits == 16, (nch, bits)
    start = next(i for i, frame in enumerate(bypass) if frame != (0, 0))
    assert start + count <= len(bypass), (start, len(bypass))
    measured = bypass[start:start + count]
    bypass_ratio = rms(measured) / rms(signal)
    assert 0.90 <= bypass_ratio <= 1.05, ("bypass level", bypass_ratio)

    # A fresh simulator boots with defaults: the enabled low-pass must attenuate 15 kHz.
    run(exe, out, "master 4096\nwait 100\nexpect filter_enabled 1\n"
                  "wav filtered.wav\nusb_play audio_core_in.wav\nwait 1200\n"
                  f"expect usb_play_frames {count}\nexpect app_renders_in >0\nwavstop\n")
    nch, bits, filtered = wav_read(out / "filtered.wav")
    assert nch == 2 and bits == 16, (nch, bits)
    start = next(i for i, frame in enumerate(filtered) if frame != (0, 0))
    assert start + count <= len(filtered), (start, len(filtered))
    filtered_ratio = rms(filtered[start:start + count]) / rms(signal)
    assert 0.30 <= filtered_ratio <= 0.75, ("filter attenuation", filtered_ratio)
    print(f"  ok AUDIO CORE USB routing, bypass level {bypass_ratio:.3f}, 15 kHz low-pass ratio {filtered_ratio:.3f}")


if __name__ == "__main__":
    main()
