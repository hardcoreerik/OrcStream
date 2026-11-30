# OrcStream v0.1 — ESP32-P4 smoke test

On-device codec roundtrip: all six IQ formats x 16 / 1152 / 4096-byte
payloads, split-feed reader framing, byte-flip CRC rejection, and a HELLO
encode/decode roundtrip. Prints `ORCSTREAM P4: PASS` / `FAIL` (with
per-stage FAIL lines) on UART0 at 115200, repeated every 5 s.

## Build

```powershell
C:\Espressif\v6.1.1\esp-idf\export.ps1
cd examples/esp32-p4
idf.py set-target esp32p4
idf.py build
```

ESP-IDF **v6.1.1** (at `C:\Espressif\v6.1.1\esp-idf`) is required: v6.1.0
has known ESP32-P4 boot faults fixed in v6.1.1 (PSRAM-XIP boot failure and
stale L1 cache after bootloader remap). Do not flash a v6.1.0 build and
debug the codec if the board resets before the bootloader banner.

## Chip revision (pre-flash check)

The image is built for ESP32-P4 silicon revision **v3.01 or later**
(`CONFIG_ESP32P4_REV_MIN_301=y` in `sdkconfig`). Pre-v3 and v3 silicon are
not binary-compatible. Before the first flash, confirm the target board's
silicon revision (`esptool.py chip_id`, the boot log's revision line, or
the module marking). The board revision used for the first flash has not
been recorded yet — record it here when it is known. If the board is
pre-v3, rebuild with `CONFIG_ESP32P4_REV_MIN_300=y` instead; do not lower
the floor without that evidence.

## Status

Build-tested only: the `.bin` builds clean under IDF v6.1.1 but has not
been flashed or run on hardware yet, so the on-device `ORCSTREAM P4:
PASS` print has not been observed. That is the next step, on Erik's
bench. Debug build (`CONFIG_COMPILER_OPTIMIZATION_DEBUG=y`); timing from
this binary is not representative of a release build.
