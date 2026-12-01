#!/usr/bin/python3
# SPDX-License-Identifier: GPL-2.0-only
"""Physical loopback tests for the US-122MKII. Use external cables."""
import argparse
import math
import subprocess
import sys
import tempfile
from pathlib import Path

FREQUENCIES = (750, 1200)


def make_stereo(rate):
    """Two seconds at -30 dBFS, with short fades to avoid clicks."""
    result = bytearray()
    for n in range(2 * rate):
        fade = min(1, n / (rate * 0.02), (2 * rate - 1 - n) / (rate * 0.02))
        for freq in FREQUENCIES:
            value = round(265270 * fade * math.sin(2 * math.pi * freq * n / rate))
            result.extend(value.to_bytes(3, "little", signed=True))
    return bytes(result)


def has_stereo(data, rate):
    """Find three consecutive 100 ms blocks containing the correct L/R tones."""
    frames = rate // 10
    reference = [[complex(math.cos(2 * math.pi * freq * n / rate),
                          math.sin(2 * math.pi * freq * n / rate)) for n in range(frames)]
                 for freq in FREQUENCIES]
    streak = 0
    for base in range(0, len(data) - frames * 6 + 1, frames * 6):
        good = True
        for channel in range(2):
            offsets = range(base + 3 * channel, base + frames * 6, 6)
            samples = [int.from_bytes(data[i:i+3], "little", signed=True) for i in offsets]
            energy = sum(s * s for s in samples)
            power = abs(sum(s * ref for s, ref in zip(samples, reference[channel]))) ** 2
            # Require an audible level and a majority of energy at the expected frequency.
            if energy < frames * 800**2 or 2 * power < 0.55 * frames * energy:
                good = False
        streak = streak + 1 if good else 0
        if streak == 3:
            return True
    return False


def audio(port, rate, directory):
    output = directory / "input.raw"
    tone = directory / "output.raw"
    tone.write_bytes(make_stereo(rate))
    common = ["-M", "-D", port, "-t", "raw", "-f", "S24_3LE", "-r", str(rate),
              "-c", "2", "--period-size=256", "--buffer-size=512", "--fatal-errors"]
    with subprocess.Popen(["arecord", *common, "-d", "4", str(output)]) as recording:
        try:
            # Wait for actual captured frames before starting playback.
            import time
            end = time.monotonic() + 5
            while not output.exists() or output.stat().st_size < 1536:
                if recording.poll() is not None or time.monotonic() >= end:
                    raise RuntimeError("La captura no entregó el primer periodo.")
                time.sleep(0.015)
            subprocess.run(["aplay", *common, str(tone)], check=True, timeout=6)
            if recording.wait(timeout=6):
                raise RuntimeError("arecord terminó con error.")
        finally:
            if recording.poll() is None:
                recording.kill()
    if not has_stereo(output.read_bytes(), rate):
        raise RuntimeError("No se recuperaron ambos tonos en sus respectivos canales.")


def midi(port, directory):
    # A complete short note with explicit Note Off. Disconnect synthesizers for this test.
    sent = bytes.fromhex("90 3c 20 80 3c 00")
    result = directory / "midi.raw"
    subprocess.run(["amidi", "-p", port, "-S", sent.hex(), "-r", str(result), "-t", "2"],
                   check=True, timeout=8)
    if sent not in result.read_bytes():
        raise RuntimeError("Los bytes enviados no regresaron por MIDI IN.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("test", choices=("audio", "midi"))
    parser.add_argument("--rate", type=int, choices=(44100, 48000, 88200, 96000), default=48000)
    parser.add_argument("--device")
    args = parser.parse_args()
    selector = ["--device", args.device] if args.device else []
    kind = "pcm" if args.test == "audio" else "midi"
    port = subprocess.check_output(["us122mkii", kind, *selector], text=True).strip()
    with tempfile.TemporaryDirectory() as tmp:
        if args.test == "audio":
            audio(port, args.rate, Path(tmp))
        else:
            midi(port, Path(tmp))
    print(f"Loopback {args.test} correcto en {port}.")


if __name__ == "__main__":
    try:
        main()
    except (OSError, RuntimeError, subprocess.SubprocessError) as error:
        sys.exit(f"us122mkii-test: {error}")
