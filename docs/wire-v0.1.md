# OrcStream Wire Draft 0.1 (experimental, changeable)

**Status:** implementation experiment, not a published interoperable standard. Frame layout and semantics may change. No VITA-49 conformance claim. Source-grounded priorities come from the SDR++ RSA/REA research, but no upstream SDR++ code is copied here.

**MVP boundary:** IQ data plane, one-way sender HELLO announcement, bounded parser, UDP and file examples. No listening/discovery, subscriptions, remote control, authentication, encryption, reliable delivery, device timestamp synchronization, compression, or multi-subscriber server. Those are future features, not implied by header fields.

## Frame encoding

Each frame is a fixed 64-byte header followed by exactly `payload_length` bytes. Wire integers are **big-endian unsigned**. Raw IQ bytes are in the explicitly declared I/Q sample format (which may be little-endian). Header has no alignment or padding; host C structs are never copied into the wire. A byte stream may concatenate frames directly, while one datagram should carry **exactly one frame**. The current maximum payload is 65536 bytes; UDP implementations should use a substantially smaller payload (e.g. 1152 bytes) to avoid IP fragmentation.

| Offset | Size | Field | Meaning |
| ---: | ---: | --- | --- |
| 0 | 4 | magic | ASCII `ORCS` |
| 4 | 1 | major | 0 |
| 5 | 1 | minor | 1 |
| 6 | 2 | header_size | 64 |
| 8 | 1 | packet_type | 1 = HELLO, 2 = IQ |
| 9 | 1 | sample_format | 0 for HELLO, 1..6 for IQ |
| 10 | 2 | flags | See below |
| 12 | 4 | stream_id | Nonzero for IQ; zero for HELLO |
| 16 | 8 | sequence | IQ packet sequence within stream, per-stream |
| 24 | 8 | sample_index | Complex-sample index of first I/Q pair |
| 32 | 8 | timestamp_ns | First sample time, valid only when flagged |
| 40 | 8 | center_frequency_hz | RF center in integer Hz, valid only when flagged |
| 48 | 4 | sample_rate_num | Numerator of complex samples/second |
| 52 | 4 | sample_rate_den | Denominator, nonzero for IQ |
| 56 | 4 | payload_length | Payload bytes, 0..65536 |
| 60 | 4 | crc32 | CRC of header bytes 0..59 followed by payload |
| 64 | N | payload | Format-specific samples or HELLO |

CRC uses IEEE CRC-32 (reflected polynomial `0xEDB88320`, initialization `0xFFFFFFFF`, final XOR `0xFFFFFFFF`), transmitted as a big-endian 32-bit integer. CRC is only accidental corruption detection, **not** authentication, encryption, anti-replay or an integrity guarantee against an attacker. An invalid frame is rejected and the caller decides whether to reconnect or discard; the byte-stream reader does not scan for magic to resynchronize.

### Packet types

- `HELLO` (type 1): exactly 16 bytes, format 0 and all other metadata fields zero. It advertises supported formats and a proposed capacity. It is **not a negotiated session** in this draft. The examples send it first; API parsing does not require it to appear first.
- `IQ` (type 2): nonzero stream ID, sample-rate numerator and denominator. Payload is zero length only when END_OF_STREAM is set. Payload size must be a multiple of the complex sample size. Sample index must not overflow 64-bit when adding payload sample count.

### HELLO payload (16 bytes, big-endian)

| Offset | Size | Name |
| ---: | ---: | --- |
| 0 | 4 | capabilities: bit 0 = IQ RX only |
| 4 | 4 | format_mask: bit N = format N supported |
| 8 | 4 | max_payload (1..65536) |
| 12 | 4 | max_streams (positive) |

Unsupported capability bits are rejected. For now `HELLO` has no control-plane or security negotiation semantics and must not be used to claim such capability.

### IQ sample formats

| ID | Format | Bytes per complex sample | Values / byte order |
| ---: | --- | ---: | --- |
| 1 | CU8 | 2 | unsigned I, unsigned Q; nominal midpoint 128 |
| 2 | CS8 | 2 | signed two's-complement I, Q |
| 3 | CS16_LE | 4 | signed 16-bit I, Q, little-endian |
| 4 | CS16_BE | 4 | signed 16-bit I, Q, big-endian |
| 5 | CF32_LE | 8 | I, Q as IEEE 754 binary32, little-endian |
| 6 | CF32_BE | 8 | I, Q as IEEE 754 binary32, big-endian |

**No conversion is performed** by this SDK. Encoder and decoder transport the exact supplied payload bytes. Sample scaling, resampling, quantization or an RF frontend's effective numeric range are responsibilities of explicit adapters and must be measured, not assumed. Signed CU8 versus CS8 must never be implicitly mixed. Byte order is the caller's responsibility: a format suffix `_LE`/`_BE` names the byte order of the samples *as encoded in the payload*. A big-endian producer feeding native int16/float values tagged `CS16_LE`/`CF32_LE` silently emits mislabelled bytes; the codec transports them exactly and cannot detect the mistake. Convert native values to the declared order before encoding, and back after decoding.

### Flags (bits not listed are invalid)

| Bit mask | Name | Semantics |
| --- | --- | --- |
| 0x0001 | TIMESTAMP_VALID | `timestamp_ns` describes first sample |
| 0x0002 | DISCONTINUITY | Source declares stream sample epoch/reset or discontinuity |
| 0x0004 | END_OF_STREAM | End marker; may include final IQ payload or zero samples |
| 0x0008 | FREQUENCY_VALID | `center_frequency_hz` is known; zero without this flag |
| 0x0010 | CLOCK_MONOTONIC | Timestamp is local monotonic nanoseconds; NOT comparable across devices |
| 0x0020 | CLOCK_UTC | Timestamp is Unix UTC nanoseconds, if device has a trustworthy clock |
| 0x0040 | CLOCK_DEVICE | Timestamp is nanoseconds on device clock domain, origin unspecified |

Timestamp VALID requires **exactly one** clock domain. If not VALID, both clock domain bits and timestamp value must be zero. Values are not synthesized if the source hardware cannot timestamp. In particular, clock domain DEVICE does not indicate GPS discipline or a globally synchronized epoch. Frequency zero may be a real value when FREQUENCY_VALID is set; without it zero means unknown.

### Continuity / sequence

Every IQ frame increments the per-stream `sequence` by one and advances `sample_index` by the number of complex samples in its payload. A new stream ID or explicit DISCONTINUITY is needed when a source loses continuity or resets numbering. The tracker can count sequence gaps, sample-index gaps, and late-or-duplicate packets; it cannot distinguish a true late arrival from a duplicate without additional state. **A CRC-passing frame is not a proof that all prior samples arrived.** Verifiers must accept only FIRST/OK continuity as forward progress; a DECLARED_DISCONTINUITY resets the tracker's expectations but does not prove earlier samples arrived, so it must never satisfy a "verified N packets" check. Sequence state is external for separate stream IDs. Packet sequence exhaustion at 2^64-1 requires starting a fresh stream ID before wrap; a stable production epoch scheme remains to be specified.

## Example byte layout

A HELLO frame is 80 bytes: `ORCS` + version `(00 01)` + header size `(00 40)` + type `(01)` + format `(00)` + all-zero metadata, followed by a 16-byte HELLO payload; header bytes 60..63 contain a CRC over bytes 0..59 concatenated with the 16 payload bytes. Tests enforce field offsets and validate CRC in both directions.

## Protocol layering

```
        [OrcSDR / other capture device / file replay]
                       |
             [OrcStream C99 packet core]
                       |
               [Transport adapter]
           file | UDP | TCP | future link
                       |
             [OrcStream packet consumer]
                       |
          [app / browser bridge / decoder]
```

The packet core does **not** depend on TCP, POSIX, ESP-IDF, Windows, allocations, threads, libusb, or a particular SDR tuner. The UDP example is separate. In constrained links, radio bandwidth/MTU limitations may make full-rate IQ physically impossible. 2.4 MS/s CU8 is 4,800,000 payload bytes/s (38.4 Mbit/s) **before frame and link overhead**.

## Security and deployment

This draft has no authentication, encryption or access control, and must only be used on a trusted local link or with trusted files. It is not suitable for exposure on public networks, and loopback binding is not authentication: any local process can write to `127.0.0.1`.

Threat model â€” what anyone who can write bytes can do: CRC32 is accidental-corruption detection only. Anyone who can write bytes can recompute it, so it is not authenticity, not integrity against attack, and not anti-replay. A HELLO can be forged with any capabilities, format mask or max_payload; IQ frames can be forged with arbitrary sequence and sample_index; a stream can be terminated with a forged END_OF_STREAM; and sequence/sample indices can be rewound at will with a DISCONTINUITY flag, which is an unauthenticated producer assertion, not a signed epoch. Verifiers therefore must not count a declared discontinuity as forward progress: the file consumer and the UDP receiver accept only FIRST/OK continuity and require the first IQ packet to start at sequence/sample 0 with no DISCONTINUITY. A discontinuity that resets indices is legitimate for a real producer that re-tunes or resets, but it proves nothing about what arrived before it.

Before any network-facing or multi-tenant use, the format needs a message authentication code (e.g. HMAC over header+payload) and a signed, epoch-bound discontinuity, plus the authenticated control plane already required for remote device control. Until then, treat every peer as trusted and every stream as unverified provenance.

### Threat model: what CRC32 does and does not guarantee

- CRC32 (IEEE, over header bytes 0..59 followed by the payload) detects
  *accidental* corruption: bit flips, truncation, and similar transport
  noise. It is not a checksum with a secret, and anyone who can read this
  document can compute a valid CRC for any forged frame. CRC32 therefore
  provides **no authenticity, no integrity against an attacker, and no
  anti-replay protection**. A frame with a valid CRC proves only that its
  bytes were self-consistent when the CRC was computed.
- Everything is spoofable: HELLO (capabilities, format mask, capacity),
  IQ (stream ID, sequence, sample index, timestamps, frequency), EOS, and
  DISCONTINUITY can all be forged by anyone able to send bytes to a
  receiver. There is no key, no signature, and no MAC anywhere in v0.1.
  Do not present CRC, HELLO, or the tracker as authentication in any doc,
  UI, or log message.
- Replay: a recorded CRC-correct stream can be replayed. Without
  DISCONTINUITY the tracker rejects replays as LATE_OR_DUPLICATE, but a
  replayed packet with DISCONTINUITY set is accepted by the tracker as a
  declared discontinuity GÇö the tracker treats DISCONTINUITY as an
  unauthenticated producer assertion, by design (it has no signed epoch to
  check against). That is why receivers must never count a discontinuity
  as forward progress (see below).
- Receiver policy (normative for the bundled examples): accept only
  FIRST / OK continuity. GAP, LATE_OR_DUPLICATE, and
  DECLARED_DISCONTINUITY all fail verification. Both the offline file
  consumer (`examples/iq_consumer.c`) and the UDP loopback receiver
  (`examples/udp_loopback.c`) enforce this; a receiver that counted
  discontinuities as verified packets could be satisfied by replaying the
  first packets with DISCONTINUITY set, without ever delivering later
  sequences.
- Deployment gate: until an authenticated transport or message
  authentication scheme is specified (a future version, not v0.1), use
  v0.1 only on loopback, on a trusted local network, or on trusted files.
  No authentication scheme is designed here; do not invent one ad hoc.

## Compatibility scope

This draft is **not** VITA-49, rtl_tcp, SpyServer, SDR++ Server or SoapyRemote on the wire. Supporting them requires explicit separately licensed adapters, with their own conformance tests. No published benchmark comparing those implementations has been run as part of this milestone.

## Versioning rule for v0.1

Reject unknown major/minor or header size, flags, packet types and formats; this prevents silent misinterpretation. Later experimental versions may add an extension mechanism before a v1.0 freeze. No backward compatibility is guaranteed for v0.x.

## Streaming reader contract

`orcstream_reader_feed` advances one stage per call: each call copies at most
enough bytes to complete the current stage (the 64-byte header, then the
payload). Feeding a complete frame with payload in a single call therefore
returns `ORCSTREAM_NEED_MORE` after consuming exactly the 64 header bytes;
callers must keep feeding the remaining bytes, accumulating `consumed`, until
`ORCSTREAM_OK`. `NEED_MORE` is normal flow, not an error. A zero-payload
frame (for example end-of-stream) completes in a single call. On any other
failure the reader stays failed until an explicit reset.

## P1 strictness errata (experimental; no wire freeze)

The P1 codec rejects IQ sequence `UINT64_MAX` before counter wrap; new stream identity is needed. The reader now stays failed after a bad header or CRC until explicit reset, so it will not silently scan arbitrary IQ bytes for new magic. The continuity tracker rejects format/rate/frequency changes and clock-domain changes (when a timestamp is supplied) without `DISCONTINUITY` and rejects packets after `END_OF_STREAM`. The offline consumer requires HELLO, a single stream beginning with sequence/index zero, strict contiguous IQ, and explicit EOS. A discontinuity remains an unauthenticated source assertion, not a secure epoch/replay guarantee. The wire remains draft 0.1, with stricter C API semantics and no stable ABI promise.
