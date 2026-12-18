#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Convert ORV2 uncompressed PCM16LE orbit_hello.bin into Opus-compressed ORV3.

ORV3 wraps two framework-identical VOP1 streams (16 kHz mono 60 ms Opus packets
with u16_le length prefixes and 16 kHz pre-skip) matching board_ui_cue.c:
  [0..3]   "ORV3"
  [4..7]   u32_le zh_off (= 16)
  [8..11]  u32_le zh_len
  [12..15] u32_le en_len
  [16..]   zh VOP1 blob + en VOP1 blob
"""

from __future__ import annotations

import argparse
import shutil
import struct
import subprocess
import tempfile
import wave
from pathlib import Path


def read_ogg_packets(data: bytes) -> list[bytes]:
    packets: list[bytes] = []
    packet = bytearray()
    offset = 0
    while offset < len(data):
        if offset + 27 > len(data) or data[offset : offset + 4] != b"OggS":
            raise ValueError(f"invalid Ogg page at byte {offset}")
        seg_count = data[offset + 26]
        table_end = offset + 27 + seg_count
        if table_end > len(data):
            raise ValueError("truncated Ogg segment table")
        lacing = data[offset + 27 : table_end]
        payload_end = table_end + sum(lacing)
        if payload_end > len(data):
            raise ValueError("truncated Ogg page payload")
        cursor = table_end
        for seg in lacing:
            packet.extend(data[cursor : cursor + seg])
            cursor += seg
            if seg < 255:
                packets.append(bytes(packet))
                packet.clear()
        offset = payload_end
    if packet:
        raise ValueError("unterminated Ogg packet")
    return packets


def encode_vop1(pcm: bytes, samples: int, bitrate: str, ffmpeg: str, tmp: Path, tag: str) -> bytes:
    wav_path = tmp / f"{tag}.wav"
    ogg_path = tmp / f"{tag}.ogg"
    with wave.open(str(wav_path), "wb") as wf:
        wf.setnchannels(1)
        wf.setsampwidth(2)
        wf.setframerate(16000)
        wf.writeframes(pcm)
    subprocess.run(
        [
            ffmpeg, "-y", "-hide_banner", "-loglevel", "error",
            "-i", str(wav_path),
            "-c:a", "libopus", "-b:a", bitrate, "-vbr", "on",
            "-compression_level", "10", "-frame_duration", "60",
            "-application", "voip", "-ar", "16000", "-ac", "1",
            str(ogg_path),
        ],
        check=True,
    )
    packets = read_ogg_packets(ogg_path.read_bytes())
    if len(packets) < 3 or not packets[0].startswith(b"OpusHead") or not packets[1].startswith(b"OpusTags"):
        raise ValueError(f"{tag}: missing OpusHead/OpusTags")
    channels = packets[0][9]
    pre_skip_48k = struct.unpack_from("<H", packets[0], 10)[0]
    audio_pkts = packets[2:]
    if channels != 1 or not audio_pkts or len(audio_pkts) > 0xFFFF:
        raise ValueError(f"{tag}: invalid mono Opus stream")
    if any(not p or len(p) > 0xFFFF for p in audio_pkts):
        raise ValueError(f"{tag}: invalid packet length")
    pre_skip_16k = (pre_skip_48k * 16000 + 24000) // 48000
    if len(audio_pkts) * 960 - pre_skip_16k < samples:
        raise ValueError(f"{tag}: Opus packets too short for {samples} samples")
    out = bytearray(struct.pack("<4sHBBIHH", b"VOP1", 16000, 60, 1, samples, pre_skip_16k, len(audio_pkts)))
    for pkt in audio_pkts:
        out += struct.pack("<H", len(pkt)) + pkt
    return bytes(out)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("input", type=Path, help="source ORV2 orbit_hello.bin")
    parser.add_argument("output", type=Path, help="destination ORV3 orbit_hello.bin")
    parser.add_argument("--bitrate", default="24k")
    parser.add_argument("--ffmpeg", default=shutil.which("ffmpeg") or "ffmpeg")
    args = parser.parse_args()

    raw = args.input.read_bytes()
    if len(raw) <= 12 or raw[:4] != b"ORV2":
        raise SystemExit(f"{args.input}: expected ORV2 input")
    zh_n, en_n = struct.unpack_from("<II", raw, 4)
    if 2 * (zh_n + en_n) != len(raw) - 12:
        raise SystemExit(f"{args.input}: ORV2 size mismatch")
    zh_pcm = raw[12 : 12 + 2 * zh_n]
    en_pcm = raw[12 + 2 * zh_n :]

    with tempfile.TemporaryDirectory(prefix="orbit-opus-") as tmpdir:
        tmp = Path(tmpdir)
        zh_vop = encode_vop1(zh_pcm, zh_n, args.bitrate, args.ffmpeg, tmp, "zh")
        en_vop = encode_vop1(en_pcm, en_n, args.bitrate, args.ffmpeg, tmp, "en")

    out = struct.pack("<4sIII", b"ORV3", 16, len(zh_vop), len(en_vop)) + zh_vop + en_vop
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_bytes(out)
    print(f"ORV3: {args.input} {len(raw)} -> {len(out)} B (zh={len(zh_vop)} B, en={len(en_vop)} B, saved {len(raw) - len(out)} B)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
