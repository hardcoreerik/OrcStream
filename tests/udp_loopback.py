"""Repeatable local IPv4 loopback integration smoke test; no SDR hardware required.

Positive phase: sender transmits HELLO + 48 contiguous CU8 IQ packets;
receiver must verify all 48 with zero missing packets/samples.

Negative (replay) phase: HELLO + IQ seq 0 + IQ seq 1, then a replay of
seq 0 with DISCONTINUITY set and a valid CRC. The receiver enforces the
file consumer's FIRST/OK-only policy, so it must reject the replay and
exit non-zero instead of counting it as verified progress.
"""
import socket
import struct
import subprocess
import sys
import time
import zlib

if len(sys.argv) != 2:
    raise SystemExit("usage: udp_loopback.py <orcstream_udp_demo>")

DATA_COMPLEX_SAMPLES = 256
DATA_BYTES = DATA_COMPLEX_SAMPLES * 2


def fill_iq(sample_index):
    out = bytearray(DATA_BYTES)
    for i in range(DATA_COMPLEX_SAMPLES):
        out[2 * i] = (sample_index + i) & 0xFF
        out[2 * i + 1] = ((sample_index + i) * 3 + 127) & 0xFF
    return bytes(out)


def build_frame(ptype, fmt, flags, stream_id, seq, idx, payload,
                freq=100000000, rate_num=2400000, rate_den=1):
    header = struct.pack(
        ">4sBBHBBHIQQQQIII", b"ORCS", 0, 1, 64, ptype, fmt, flags,
        stream_id, seq, idx, 0, freq, rate_num, rate_den, len(payload))
    crc = zlib.crc32(header + payload) & 0xFFFFFFFF
    return header + struct.pack(">I", crc) + payload


def build_hello():
    payload = struct.pack(">IIII", 1, 1 << 1, 1152, 1)
    return build_frame(1, 0, 0, 0, 0, 0, payload, freq=0, rate_num=0, rate_den=0)


def free_port():
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


def run_receiver(demo, port, expected):
    return subprocess.Popen(
        [demo, "receive", str(port), str(expected)],
        stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)


demo = sys.argv[1]

# --- positive phase: 48 contiguous packets verify cleanly ---
port = free_port()
receiver = run_receiver(demo, port, 48)
try:
    time.sleep(0.20)
    sender = subprocess.run(
        [demo, "send", "127.0.0.1", str(port), "48"],
        check=True, capture_output=True, text=True, timeout=15)
    out, err = receiver.communicate(timeout=7)
    print(sender.stdout.strip())
    print(out.strip())
    if err:
        print(err, file=sys.stderr)
    if receiver.returncode != 0 or "missing_packets=0, missing_samples=0" not in out:
        raise SystemExit("UDP loopback failed")
finally:
    if receiver.poll() is None:
        receiver.kill()
        receiver.communicate()

# --- negative phase: DISCONTINUITY replay must NOT verify ---
port = free_port()
receiver = run_receiver(demo, port, 3)
try:
    time.sleep(0.20)
    frames = [
        build_hello(),
        build_frame(2, 1, 0x0008, 1, 0, 0, fill_iq(0)),
        build_frame(2, 1, 0x0008, 1, 1, 256, fill_iq(256)),
        # Replay of seq 0 with DISCONTINUITY set and a valid CRC.
        build_frame(2, 1, 0x0008 | 0x0002, 1, 0, 0, fill_iq(0)),
    ]
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
        for frame in frames:
            s.sendto(frame, ("127.0.0.1", port))
    out, err = receiver.communicate(timeout=7)
    print(out.strip())
    if err:
        print(err, file=sys.stderr)
    if receiver.returncode == 0:
        raise SystemExit("UDP loopback replay check failed: DISCONTINUITY replay was accepted as verified")
    print("UDP loopback replay check passed: DISCONTINUITY replay rejected")
finally:
    if receiver.poll() is None:
        receiver.kill()
        receiver.communicate()

print("UDP loopback OK")
