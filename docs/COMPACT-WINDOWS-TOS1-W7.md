# TOS1-W7 · Independent line groups for Windows terminal filters

Use `-batch lines` with `-stream bytes` to run a Windows console filter
once per group of input lines. Each invocation starts from the original
PE with the same arguments, environment and permissions. This is a
Ryzova launcher option. Programs that need state across groups, a header
only once or a complete multiline document should use ordinary
[`-stream`](COMPACT-WINDOWS-TOS1-W5.md).

## Example in rc

Use the [W6 pinned AMD64 Windows jq 1.8.1](COMPACT-WINDOWS-TOS1-W6.md)
as `jq.exe`. In the Ryzova terminal run the following.

```sh
. /rc/lib/ryz-env
ryz env windows
opts=(-stream 4194304 -P trace -b 16777216 -a 0x9fff881b -A 0xfffffffe -g 2:0xffffffff -g 3:0x011fffff)
{ for(i in 1 2 3 4 5) echo $i } | ryz run $opts -batch 2 -argv jq.exe -b -cs .
```

With the five lines in a single pipe, jq emits `[1,2]`, `[3,4]` and
`[5]` on separate lines. A complete group can produce a response while
the upstream writer is open. The launcher waits for input before
starting each invocation, so avoid protocols that require an initial
greeting from the guest.

For 24 ASCII lines of 8,000 characters plus LF each (192,024 bytes),
one hosted `jq.exe -b -Rr length` invocation emitted 19 counts before
hitting the trace instruction limit. With `-batch 12` it emitted all
24 counts in two independent invocations. The instruction limit still
stops a single 393,217-byte raw line in the hosted `-b -Rr .` check.

## Semantics and limits

- Both sizes are positive decimal integers through 4,194,304. The native
  launcher requires `-argv` and rejects `-stdin`, `-G` and directory grants
  in this mode. The existing small-image, prefix and `-sections` limits
  and explicit API grants still apply.
- LF ends a raw line and stays in the input. CR alone is data. Win32
  and CRT share the same cursor. Text conversion follows framing. A
  final unterminated line keeps its original bytes. Empty input starts
  one guest. A trailing LF adds no extra guest.
- The interpreter presents EOF at each group boundary and retains
  read-ahead in the existing 64 KiB input buffer. It reloads the admitted
  image bytes without reopening the path. Writable sections, stack, TLS,
  heap, handles and CRT state start fresh. Output streams concatenate
  bytes in execution order without separators.
- A job runs at most eight guests sequentially. Each gets its own
  instruction budget of at most 262,144 steps or 16,777,216 in the
  explicit trace profile. Total steps are bounded by eight times the
  selected budget. The entire job shares one input allowance and one
  equal, separate allowance for translated stdout and stderr together.
  The W6 16 MiB bulk CRT work allowance also spans all groups.
- A ninth group, a transport error, an interpreter fault, a nonzero exit
  or a successful exit leaving unread group bytes stops the job. There
  is no retry or rollback. Earlier writes remain visible. The transport
  can already have fetched bytes from later lines. A producer must close
  its pipe to finish a partial group and to signal completion.

## Reproduce

Use AMD64 Linux with GCC, GNU ld, Python 3.12 and the
[W1 guest prerequisites](COMPACT-WINDOWS-TOS1-W1.md). From the repository
root run these commands with a fresh guest output directory.

```sh
export PYTHONDONTWRITEBYTECODE=1
python3 -m unittest discover -s tests -p test_compact_windows_w7_tos1_batch.py -v
export CW_JQ_EXE="$(mktemp -d)/jq.exe"
curl -fsSL https://github.com/jqlang/jq/releases/download/jq-1.8.1/jq-windows-amd64.exe -o "$CW_JQ_EXE"
python3 tests/fixtures/windows_w7_tos1_batches.py "$CW_JQ_EXE"
python3 tests/fixtures/windows_w7_tos1_guest.py ../guest/9front.qcow2.gz ../guest/9front.qcow2 ../guest/w7
```

On Windows AMD64, run `python tests/fixtures/windows_w7_tos1_batches.py --pinned`.
The reference runs the same verified binary separately on each explicit
group and stops on failure. The hosted interpreter receives the joined
input in one job. Compare the eight `results` entries for exit codes and
SHA-256 of both streams. The QEMU test checks rc success or failure,
output hashes, a live pipe, rejected requests and recovery after a
native rebuild and reboot. It does not establish physical hardware,
ARM64, GUI or general Windows compatibility.
