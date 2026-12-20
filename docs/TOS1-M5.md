# TOS1-M5 · Redirected stdin in Compact macOS

Continues [M4](TOS1-M4.md) at `7b8019996e327a53fb76731babb63710a57ed50e`.
Use the raw M8 terminal runner with a direct Mach-O or a supported .app.
For the pinned jq 1.8.1 inputs this pipeline prints `10`.

```rc
echo '{"items":[2,3,5]}' | compact-macos-m8 --stdin 'Filter Test.app' -- jq -c .items | compact-macos-m8 --stdin ./jq-macos-arm64 -- jq -c add
```

## Contract

- `--stdin` is an explicit alternative to `--run`. The runner reads
  descriptor zero up to EOF before starting the interpreter. Short reads
  are accumulated. An empty stream is valid. A read error or byte 65,537
  stops the launch without executing a prefix. Close the writer to supply EOF.
- `mac9_run_stdin` takes immutable bytes. No host descriptor passes to the
  guest. The snapshot has no guest pathname. The mode is exclusive of
  named read, database, journal and display grants. Existing `--run` and
  library entry points retain their behavior. Core owns shared shell routing.
- Guest libSystem support covers bounded `fgets`, `fread`, `feof`,
  `ferror`, `clearerr` and `fclose` on stdin. Clearing flags never rewinds
  the cursor. A nonempty `fwrite` to stdin fails with EBADF within the
  original write bound. No interactive TTY, live streaming, general file
  descriptor API or unbounded output. Each stdout/stderr capture is still
  limited to 256 bytes. The 4 MiB image/slice and instruction limits stand.

## Reproduction

Use [M1](TOS1-M1.md) for the compiler flags, references, regression commands
and loader audit. Run the [M2](TOS1-M2.md), [M3](TOS1-M3.md) and [M4](TOS1-M4.md)
suites as well. From the repository root run

```bash
MAC_M8_REFERENCES="$PWD/../refs" python3 -B -m unittest discover -s tests -p test_tos1_m5_stdin.py -v
printf '%s\n' '{"items":[2,3,5]}' | ../m1-run --stdin ../refs/macos-m8-jq-x86_64/jq-macos-amd64 -- jq -c .items | ../m1-run --stdin ../refs/macos-m8-jq-arm64/jq-macos-arm64 -- jq -c add
```

Rebuild `../m1-run` from this revision first. Linux AMD64 passed 120
tests with 0 failures and 0 skips, including 12 M5 tests. Four M5 tests
skip without the jq references. A generated AMD64 PIE exercises binary
block reads, partial elements, stream flags and limits. Pinned jq covers
thin Intel and ARM64, ARM64-first FAT32/FAT64, Unicode bundles, actual
pipes, invalid JSON and no named input. The M8 loader audit reuses one
arena across eight stdin cases per CPU and checks zero named-file counters.

For native proof use the Compact macOS M8 workflow at the same revision.
Its two macOS reference jobs capture six stdin cases. After the source-built
AMD64 guest reboots, `tos1_m5_check.rc` compares each bundle layout to the
direct file query, pipes Intel jq into ARM64 jq and checks empty input,
denial, a malformed document, oversize input and multiline recovery.
Inspect `tos1_m5` in `qualification.json` and the `TOS1_M5_` lines in
`fresh-serial.log`. This is a terminal profile. No physical hardware,
Cocoa or arbitrary application compatibility claim.
