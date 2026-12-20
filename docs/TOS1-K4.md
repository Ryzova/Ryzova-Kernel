# TOS V1 Core K4 · Universal Process Manager

Use `ryz proc` in the AMD64 terminal to run supported Compact Linux ELF,
Windows PE and macOS Mach-O applications in the background. A job covers
one interpreter invocation and its guest tasks. Its numeric ID is valid
on this boot, in the same service namespace, for the launching user.

## Run and inspect a job

Source `/rc/lib/ryz-env` in a rebuilt guest if the shell has not loaded it.
Use a supported executable in the current directory. A successful start
prints just the ID. Use `wait` to check whether the application succeeded.

```rc
ryz plan --memory 16 ./echo hello
id=`{ryz proc start --memory 16 ./echo hello}
ryz proc list
ryz proc status $id
ryz proc wait $id
ryz proc out $id
ryz proc err $id
ryz proc forget $id
```

For a [K3](TOS1-K3.md) demand-paged program, a held job lets you
inspect the chosen target and mode before it runs.

```rc
id=`{ryz proc hold --demand 48 ./app}
ryz proc status $id
ryz proc resume $id
```

| Command following `ryz proc` | Effect |
| --- | --- |
| `start [OPTIONS] IMAGE [ARGS...]` | Validate the launch and release the worker. |
| `hold [OPTIONS] IMAGE [ARGS...]` | Keep the worker behind a gate before it executes the interpreter. |
| `list` or no verb | Show this user's active and completed jobs. |
| `status ID` | Print the target, state, mode, retained byte counts, truncation flags and elapsed time. |
| `pause ID` | Suspend a running interpreter. |
| `resume ID` | Release a held job or continue a paused one. |
| `stop ID` | Cancel a held job or terminate a running or paused interpreter. Repeating stop leaves a completed result intact. |
| `wait ID` | Wait for both streams to drain. Print the final status and return shell success only for `exited`. A held or paused job needs resume or stop from another shell. |
| `out ID`, `err ID` | Read an independent binary snapshot of stdout or stderr. Runtime diagnostics also use stderr. |
| `forget ID` | Remove a completed record, release its buffers and free the slot. |

A job may briefly show `stopping` or `draining`. Final states are `exited`
(success), `failed` (including nonzero exit, interpreter or capture error)
and `stopped` (cancelled). Native wait time appears in `elapsed_ms` after
the worker exits and includes time spent held or paused. The status line
omits paths, arguments and environment values. Application output may
contain sensitive data or terminal control bytes. Redirect it to a file
when inspecting untrusted output.

## Bounds and ownership

- Up to 16 slots per user per service namespace include retained results.
  Use `forget` after reading the streams. No automatic eviction or disk
  log is provided. Completed jobs keep a small service process until
  forgotten. Restarting the guest clears the table.
- Each stream keeps its first 65,536 bytes in memory. Readers continue
  draining larger writes. `out_cut=1` or `err_cut=1` identifies truncation.
  [K2](TOS1-K2.md) memory limits remain per interpreter. They do not
  cover the manager's memory or enforce a total across jobs.
- Launch uses the [same argument builder and grants](TOS1-CORE.md) as
  `ryz open`. The worker gets private descriptor, environment and namespace
  groups, null stdin and separate stdout and stderr pipes. Files are
  resolved again by the interpreter when released. Holding a job does
  not snapshot its executable or grants. Use foreground launch for
  interactive input, redirected stdin, streams and graphics.
- Each record has an owner-only 9P endpoint under `/srv`. The service
  generation supplies the job ID. A control request accepts a fixed verb
  and uses a handle opened on the worker before execution. Slot reuse
  cannot redirect a stale job ID. Arbitrary native PIDs, guest subtask
  control and restoring jobs from saved workspaces are outside K4.

## Verification

Run `python3 -m unittest discover -s tests -p test_core_process.py -v`
for argument parity, state transitions, stream bounds and the AMD64
fixture. The terminal suites also check rc dispatch and completion.
The Phase 3 native build runs `tests/tos1_k4_guest.rc` in the existing
QEMU integration session. It requires three held targets, demand-page
restores, independent output, pause and resume, stale-ID rejection,
cancellation before execution, nonzero exit, bounded capture with a
byte-for-byte digest, cleanup and a fresh foreground launch.
