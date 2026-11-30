"""Regression test for P1-1: a rewind replay must NOT verify as progress.

Builds CRC-correct OrcStream frames in pure Python (struct + zlib.crc32, no C
library) and sends them to the UDP receiver. Two cases, each on a fresh port
with a fresh receiver expecting 3 IQ packets:

  1. DISCONTINUITY rewind: HELLO, IQ seq=0, IQ seq=1, IQ seq=0 + DISCONTINUITY
  2. plain replay:        HELLO, IQ seq=0, IQ seq=1, IQ seq=0 (no flag)

Both must fail (receiver exit != 0, no "verified" line). Before the P1-1 fix
case 1 exited 0 with "verified 3 IQ packets, missing_packets=0".
"""
import socket
import struct
import subprocess
import sys
import time
import zlib

FLAG_FREQUENCY_VALID = 0x0008
FLAG_DISCONTINUITY = 0x0002
DATA_COMPLEX_SAMPLES = 256
DATA_BYTES = DATA_COMPLEX_SAMPLES * 2


def fill_iq(sample_index):
    return bytes(
        b
        for i in range(DATA_COMPLEX_SAMPLES)
        for b in (
            (sample_index + i) & 0xFF,
            ((sample_index + i) * 3 + 127) & 0xFF,
        )
    )


def frame(ptype, fmt, flags, seq, idx, payload, stream_id=1, freq_hz=100000000):
    header60 = struct.pack(
        ">4sBBHBBHIQQQQIII",
        b"ORCS", 0, 1, 64, ptype, fmt, flags, stream_id,
        seq, idx, 0, freq_hz, 2400000, 1, len(payload),
    )
    crc = zlib.crc32(header60 + payload) & 0xFFFFFFFF
    return header60 + struct.pack(">I", crc) + payload


def hello_frame():
    payload = struct.pack(">IIII", 1, 1 << 1, 1152, 1)
    return frame(1, 0, 0, 0, 0, payload, stream_id=0, freq_hz=0)


def iq_frame(seq, idx, flags=FLAG_FREQUENCY_VALID):
    return frame(2, 1, flags, seq, idx, fill_iq(idx))


def run_case(demo, name, frames):
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
        s.bind(("127.0.0.1", 0))
        port = s.getsockname()[1]
    receiver = subprocess.Popen(
        [demo, "receive", str(port), "3"],
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        text=True,
    )
    try:
        time.sleep(0.20)
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
            for f in frames:
                s.sendto(f, ("127.0.0.1", port))
        out, err = receiver.communicate(timeout=7)
    finally:
        if receiver.poll() is None:
            receiver.kill()
            receiver.communicate()
    print(f"[{name}] exit={receiver.returncode} out={out.strip()!r} err={err.strip()!r}")
    if receiver.returncode == 0 or "verified" in out.lower():
        raise SystemExit(f"replay case {name!r} was accepted as verified progress")


if len(sys.argv) != 2:
    raise SystemExit("usage: udp_loopback_replay.py <orcstream_udp_demo>")

demo = sys.argv[1]
run_case(demo, "discontinuity-rewind", [
    hello_frame(),
    iq_frame(0, 0),
    iq_frame(1, 256),
    iq_frame(0, 0, FLAG_FREQUENCY_VALID | FLAG_DISCONTINUITY),
])
run_case(demo, "plain-replay", [
    hello_frame(),
    iq_frame(0, 0),
    iq_frame(1, 256),
    iq_frame(0, 0),
])
print("UDP loopback replay: both rewind cases correctly rejected")
