# OrcStream ESP32-P4 smoke-test example

Builds the v0.1 C99 codec (`components/orcstream/`) as an ESP-IDF component
and runs an encode/decode + reader + tracker smoke test on boot, printing
`ORCSTREAM P4: PASS` or `ORCSTREAM P4: FAIL` over the serial console.

## Toolchain (P1-8)

- **ESP-IDF v6.1.1** at `C:\Espressif\v6.1.1\esp-idf`
  (git describe `v6.1.1`, commit `051e4c4e`, EIM-selected).
  v6.1.0 is NOT acceptable for flashing: it has known ESP32-P4 boot faults
  (PSRAM-XIP boot failure; stale L1 cache after bootloader remap) fixed in
  v6.1.1 (released 2026-11-16). If a v6.1.0 binary is flashed and the board
  resets before the IDF banner, suspect the framework, not the codec.
- Build on NEWCOREPC via `export.ps1` (EIM `run` fails from an SSH session)
  with `PYTHONUTF8=1`, `PYTHONIOENCODING=utf-8`, code page 65001.

```powershell
chcp 65001 | Out-Null
$env:PYTHONUTF8 = "1"; $env:PYTHONIOENCODING = "utf-8"
. C:\Espressif\v6.1.1\esp-idf\export.ps1
cd examples\esp32-p4
idf.py set-target esp32p4
idf.py build
```

## Chip-revision floor (P1-9) — read before flashing

- `sdkconfig` sets `CONFIG_ESP32P4_REV_MIN_301=y`
  (`CONFIG_ESP32P4_REV_MIN_FULL=301`, `CONFIG_ESP32P4_REV_MAX_FULL=399`).
- **The target board must be ESP32-P4 silicon revision 3.01 or newer.**
  Confirm the board's revision before flashing — e.g. `espefuse.py summary`
  or the IDF boot log (`chip revision: v3.0` style line). The board revision
  used for the v0.1 build was not recorded; do not assume it.
- If the board is pre-v3 silicon, rebuild with `CONFIG_ESP32P4_REV_MIN_300=y`
  (do not just flash the v3.01 binary and hope). Do not lower the floor
  without evidence that the older revision boots this image.

## Status

- Build-tested only: the binary builds under IDF v6.1.1 but has **not been
  flashed or run on hardware** — the on-device `ORCSTREAM P4: PASS` print
  has not been observed. That is a bench step, not a build step.
- The smoke test covers all six IQ formats x sizes (16/64/128/256/1024/4096 B, plus CU8 at the 65,536 B max payload), split-feed delivery in 1/7/13/64/1024/4096-byte chunks, a HELLO roundtrip, byte-flip CRC rejection with reader recovery, and tracker GAP detection; the verdict re-prints every 5 s. It is a smoke test, not a qualification suite.
