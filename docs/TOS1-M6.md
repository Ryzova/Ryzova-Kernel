# TOS1-M6 · Live terminal streams for Compact macOS

Continues [M5](TOS1-M5.md) at `5d64feca48e733c5d751ff818066833e30ee3814`.
Use `compact-macos-m8 --stream IMAGE|BUNDLE.app -- ARGV0 [ARG ...]`.
With the pinned jq 1.8.1 images, this prints `10` then `33`.

```rc
@{echo '{"items":[2,3,5]}'; echo '{"items":[11,22]}'} | compact-macos-m8 --stream 'Live Filter.app' -- jq --unbuffered -c .items | compact-macos-m8 --stream ./jq-macos-arm64 -- jq --unbuffered -c add
```

## Contract

- `--stream` reads on demand, returns lines before EOF and sends guest
  output immediately. A blocked reader or writer can block execution.
  Supply a newline or EOF to finish a line. Use a concurrent consumer for
  each output pipe. Check exit status even if a prefix was received.
- Each launch has a private 4 KiB input window. The runtime can read ahead
  within this window. Each of stdin, stdout and stderr has a separate
  1 MiB total limit. After exactly 1 MiB of input a further read probes one
  byte for EOF. Unrequested input is never scanned for overflow. An over-limit
  write is refused before delivery. Bytes already sent, including a partial
  transfer before an I/O fault, cannot be recalled.
- `mac9_run_stream` accepts trusted synchronous callbacks. A short transfer
  advances by its actual size. A failed read or write, invalid count or
  stalled write stops execution. See `Mac9Stream` in `m8_start.h` for the
  callback contract and byte counts. The legacy `Mac8Stop` output buffers
  stay empty in this mode. Only the launcher accesses descriptors 0, 1 and 2.
- Supports the M5 stream operations plus `fgetc`, `getc` and `getchar`.
  `fread` waits for the requested block or EOF. A final partial element is
  consumed and excluded from the element count. Block and string writes can
  exceed 256 bytes. The existing formatted-output subset still limits a
  single formatting operation to 256 bytes.
- The mode excludes display, named-file and database grants. No change to
  `--run`, the bounded M5 `--stdin` snapshot, shared shell routing,
  4 MiB image/slice limit or 16,777,216-step budget. A workload can hit
  its execution limit before an I/O limit. No asynchronous scheduler,
  wall-clock timeout, TTY control, arbitrary POSIX descriptors or general
  macOS application compatibility.

## Reproduce

From the repository root in Bash, use the [M1](TOS1-M1.md) compiler and
reference setup. Put the two Compact macOS M8 jq artifact contents under
`../m5refs/macos-m8-jq-{x86_64,arm64}/` and the older Compact M5 reference
under `../refs/m5/`. The four jq tests in M6 skip without the M8 references.

```bash
set -eo pipefail
cc -std=c11 -Wall -Wextra -Werror -pedantic -O2 -fsanitize=undefined -fno-sanitize-recover=all \
  ryzova/compat/macos/{bundle,bundle_runner,m8_image,m8_heap,m8_fma,m8_start}.c \
  ryzova/compat/windows/{cpu,loader,api,crt,sync_objects,files}.c -lexpat -o ../m6-run
printf '%s\n' '{"items":[2,3,5]}' '{"items":[11,22]}' |
  ../m6-run --stream ../m5refs/macos-m8-jq-x86_64/jq-macos-amd64 -- jq --unbuffered -c .items |
  ../m6-run --stream ../m5refs/macos-m8-jq-arm64/jq-macos-arm64 -- jq --unbuffered -c add

MAC_M8_REFERENCES="$PWD/../m5refs" python3 -B -m unittest discover -s tests -p test_tos1_m1_bundles.py -v
MAC_M8_REFERENCES="$PWD/../m5refs" python3 -B -m unittest discover -s tests -p test_tos1_m2_bundles.py -v
MAC_M8_REFERENCES="$PWD/../m5refs" python3 -B -m unittest discover -s tests -p test_tos1_m3_bundles.py -v
MAC_M8_REFERENCES="$PWD/../m5refs" python3 -B -m unittest discover -s tests -p test_tos1_m4_bundles.py -v
MAC_M8_REFERENCES="$PWD/../m5refs" python3 -B -m unittest discover -s tests -p test_tos1_m5_stdin.py -v
MAC_M8_REFERENCES="$PWD/../m5refs" python3 -B -m unittest discover -s tests -p test_tos1_m6_stream.py -v
MAC_M5_REFERENCE="$PWD/../refs/m5/m5" python3 -B -m unittest discover -s tests -p test_compact_macos_m2.py -v
python3 -B -m unittest discover -s tests -p test_phase5_7_macho.py -v
python3 -B -m unittest discover -s tests -p test_phase9_work.py -v
cc -std=c11 -Wall -Wextra -Werror -pedantic -O2 -fPIC -shared -fsanitize=undefined -fno-sanitize-recover=all \
  ryzova/compat/macos/{m8_image,m8_heap,m8_fma,m8_start}.c \
  ryzova/compat/windows/{cpu,loader,api,crt,sync_objects,files}.c -o ../m6-loader.so
python3 -B scripts/compact_macos_m8_loader_check.py ../m6-loader.so ../m5refs ../m6-loader.json
```

The Linux suite checks a generated AMD64 Mach-O block pump and both jq
images. It waits for replies while the input pipe stays open, including a
two-process Intel-to-ARM64 pipeline. The Unicode bundle test covers thin
Intel, thin ARM64 and ARM64-first FAT32/FAT64. The loader audit separately
forces short transfers and invalid callbacks and reuses the same arena.

For native evidence inspect the Compact macOS M8 job on the same PR
revision. Both macOS reference jobs capture `stream_cases`. In the rebooted
AMD64 Ryzova guest, `tos1_m6_check.rc` withholds the second line and EOF
until the first output is visible. It checks both thin images inside
Unicode bundles, a valid prefix followed by invalid JSON, and recovery
with 70,147 input bytes and 515 output bytes. Check `tos1_m6` in
`qualification.json` and the `TOS1_M6_` lines in `fresh-serial.log`.
