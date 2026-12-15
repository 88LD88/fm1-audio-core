#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""Play a note through AUDIO CORE Synth in the fm1-base host simulator."""
import math
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from host_usb_audio_test import run, wav_read  # noqa: E402


def rms(frames):
    values = [sample for frame in frames for sample in frame]
    return math.sqrt(sum(value * value for value in values) / max(1, len(values)))


def main():
    exe, out = Path(sys.argv[1]), Path(sys.argv[2])
    out.mkdir(parents=True, exist_ok=True)
    run(exe, out, "master 4096\nwait 100\nwav synth-note.wav\n"
                  "key 0 down 110\nwait 600\nkey 0 up\nwait 3200\nwavstop\n")
    channels, bits, frames = wav_read(out / "synth-note.wav")
    assert channels == 2 and bits == 16, (channels, bits)
    assert len(frames) >= 160000, len(frames)
    active = rms(frames[9000:24000])
    tail = rms(frames[-9000:])
    assert active > 300.0, ("no audible oscillator output", active)
    assert tail < active * 0.15, ("release envelope did not close", active, tail)
    print(f"  ok AUDIO CORE Synth note render: active RMS {active:.1f}, release-tail RMS {tail:.1f}")


if __name__ == "__main__":
    main()
