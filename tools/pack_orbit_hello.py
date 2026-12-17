#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Pack Orbit's Chinese and English greetings for the Pocket mixer."""

import argparse
from pathlib import Path
import struct
import wave


def read_pcm(path: Path) -> bytes:
    with wave.open(str(path), "rb") as src:
        samples = src.getnframes()
        if (src.getnchannels(), src.getsampwidth(), src.getframerate()) != (1, 2, 16000):
            raise ValueError(f"{path} must be mono, 16-bit, 16000 Hz PCM")
        if not 0 < samples <= 80000:
            raise ValueError(f"{path} must be nonempty and at most 5 seconds long")
        pcm = src.readframes(samples)
        if len(pcm) != samples * 2:
            raise ValueError(f"Truncated WAV data in {path}")
        return pcm


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--zh", required=True, type=Path, help="Mandarin WAV")
    parser.add_argument("--en", required=True, type=Path, help="English WAV")
    default = Path(__file__).resolve().parents[1] / "assets" / "orbit_hello.bin"
    parser.add_argument("-o", "--output", type=Path, default=default)
    args = parser.parse_args()
    try:
        zh, en = read_pcm(args.zh), read_pcm(args.en)
    except (ValueError, wave.Error, OSError, EOFError) as exc:
        parser.error(str(exc))
    header = struct.pack("<4sII", b"ORV2", len(zh) // 2, len(en) // 2)
    args.output.write_bytes(header + zh + en)


if __name__ == "__main__":
    main()
