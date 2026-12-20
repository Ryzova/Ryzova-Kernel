# TOS1-W6 · Large Windows records and compiler jump tables

W5 could copy a large pipe in small calls, but the pinned Windows jq
stopped at `fwrite` on a single 70,700-character line. Longer strings
could stop earlier in `memcpy`. W6 handles both paths on the existing
[explicit live connection](COMPACT-WINDOWS-TOS1-W5.md).

## Use in Ryzova

Use the [Windows AMD64 jq 1.8.1 release](https://github.com/jqlang/jq/releases/download/jq-1.8.1/jq-windows-amd64.exe)
as `jq.exe` in the current directory. The test verifies its SHA-256
`23cb60a1354eed6bcc8d9b9735e8c7b388cd1fdcb75726b93bc299ef22dd9334`.

```sh
. /rc/lib/ryz-env
ryz env windows
opts=(-stream 4194304 -P trace -b 16777216 -a 0x9fff881b -A 0xfffffffe -g 2:0xffffffff -g 3:0x011fffff -argv jq.exe -b)
ryz run $opts --unbuffered -Rr . <line.in >line.out
ryz run $opts -r .key <utf8.in >utf8.out
```

The W6 fixture generates both inputs. The first command copies a
70,701-byte ASCII line. The second extracts a long Sinhala and emoji
value from JSON. These launches need no directory grant. No shared
launcher or GUI option is changed.

## Boundaries

- On live standard streams the guest can request up to 4 MiB in one
  `ReadFile`, `WriteFile`, `fread`, `fgets`, `fwrite` or `_write` call.
  `puts` and `fputs` scan at most 4 MiB including the NUL. File providers
  and snapshot mode retain their previous limits.
- The runtime validates the whole guest span before a transfer. It
  checks element multiplication before narrowing the count. `ReadFile`
  can return short, including when a request exceeds the 64 KiB input
  buffer. The CRT counts complete elements. The same 64 KiB output
  buffers stage successive chunks. No request-sized scratch allocation
  is needed.
- The existing input allowance and combined stdout/stderr allowance
  still apply separately. The runtime counts all translated CRLF bytes
  and the newline from `puts` before sending any part of that call.
  A quota rejection emits none of the rejected write. A transport fault
  can leave a prefix. Earlier output remains visible in both cases.
- Live mode supports `memcpy`, `memmove`, `memset` and `memcmp` up to
  4 MiB each. Calls larger than 64 KiB debit the full span against a
  separate 16 MiB total per process, including early comparisons. This
  bounds the extra work delegated by one guest instruction. No new heap
  capacity, import grants or instruction budget are provided. An
  overlapping `memcpy` still stops execution.
- The AMD64 Windows run loop now accepts `3e [REX] ff /2` and
  `3e [REX] ff /4` for indirect calls and jumps, including a GCC switch
  table in the freestanding fixture. The existing decoder, memory checks,
  call stack and instruction counter apply. The shared single-step path
  still rejects this prefix. The interpreter does not implement CET.

## Reproduce

Use the [W1 guest prerequisites](COMPACT-WINDOWS-TOS1-W1.md) and a fresh
output directory. From the repository root on AMD64 Linux with GCC,
GNU ld and Python 3.12, run the following in Bash.

```sh
export PYTHONDONTWRITEBYTECODE=1
python3 -m unittest discover -s tests -p test_compact_windows_w6_tos1_bulk.py -v
export CW_JQ_EXE="$(mktemp -d)/jq.exe"
curl -fsSL https://github.com/jqlang/jq/releases/download/jq-1.8.1/jq-windows-amd64.exe -o "$CW_JQ_EXE"
python3 tests/fixtures/windows_w6_tos1_records.py "$CW_JQ_EXE"
python3 tests/fixtures/windows_w6_tos1_guest.py ../guest/9front.qcow2.gz ../guest/9front.qcow2 ../guest/w6final
```

Run `python tests/fixtures/windows_w6_tos1_records.py --pinned` on Windows
AMD64 for the native reference. Both host paths check two large replies
before EOF and eight finite inputs with exact byte streams and exit codes.
The rebooted Ryzova guest verifies SHA-256 of both output streams and
success or failure in rc. It also checks two 4 MiB binary transfers,
CRLF expansion and denial, memory movement, the work limit and recovery.

## Observed limits

The hosted jq run copied a 262,145-byte raw line. A 393,217-byte line
hit the existing trace instruction ceiling. The W5 workload that counts
characters across 192,024 bytes still stops after 95 output bytes.
The diagnostic trace profile is required for jq. Arbitrary filters and
applications are unverified.

The raw UTF-8 fixture deliberately covers split multibyte characters.
The hosted executable produces 34 replacement characters on that input,
consistent with decoding 4,095-byte fragments separately. JSON extraction
preserves the original UTF-8. Use the binary fixture to test transparent
byte transport. No physical hardware, ARM64 or interactive terminal
qualification is implied.
