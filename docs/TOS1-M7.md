# TOS1-M7 · Darwin descriptors and event probes

Continues [M6](TOS1-M6.md) at `1ff5477f7892ac9a6fe7cdf0b5860ef14203ccb4`.
Supported Mach-O programs can use libSystem descriptors inside the existing
`--stdin` and `--stream` modes. Image and bundle selection, Core shell
routing, display and file grant policy are unchanged.

## Contract

- A private table is allocated on first use and freed after each invocation.
  Slots 0, 1 and 2 are reserved for input, output and diagnostics. Slots
  3–15 hold aliases and pipe ends. Closing a guest descriptor never closes
  a host descriptor. No pathname access, sockets or cross-process sharing.
- `read`, `write`, `close`, `fileno`, `isatty`, `dup`, `dup2`, `pipe` and
  `fcntl` support this profile. Aliases share a cursor, access mode,
  O_NONBLOCK and channel quota. FD_CLOEXEC belongs to a single descriptor.
  Support F_DUPFD, F_GETFD, F_SETFD, F_GETFL and F_SETFL. There is no exec.
  Replacing a reserved slot via dup2 returns ENOTSUP. Closing the original
  leaves aliases usable. Standard FILE streams share the input read-ahead.
- Two independent in-memory pipes per run, each with 4 KiB capacity.
  Writes up to that size are atomic. A larger request may return a short
  count. Total internal pipe writes are bounded to 1 MiB per run. Empty
  reads and full writes that would block return EAGAIN with O_NONBLOCK
  or ENOTSUP without it. Guest code runs on one thread. Drained pipes
  return EOF after the last writer closes. Writing after the last reader
  closes returns EPIPE without signal delivery. Live terminal channels keep synchronous
  I/O. Setting O_NONBLOCK on those channels returns ENOTSUP.
- `poll` and `select` implement immediate readiness checks. Use a zero
  timeout or a zero timeval. Other waits return ENOTSUP. Up to 16 poll
  entries or 16 descriptor bits are supported. poll handles POLLIN,
  POLLRDNORM, POLLOUT, POLLHUP, POLLERR and POLLNVAL. Negative poll
  entries are ignored. select uses the first Darwin fd_set word and has
  no exceptional data source. Invalid descriptors return EBADF without
  publishing partially filtered sets.
- Private pipes and snapshots are sampled without consuming bytes. The
  portable launcher also samples live host channels with poll. The native
  Ryzova runner can report buffered input and known EOF. When live channel
  readiness is unknown it returns ENOTSUP. The optional `mac9_run_events`
  sampler receives only a channel number and trusted caller context.
- Existing execution, output and selected slice limits apply. This covers
  a libSystem subset, without raw kernel syscalls, kqueue or a scheduler.

## Reproduction

Use the [M6](TOS1-M6.md) host compiler and regression commands. For the
M7 suite run the following from the repository root in Bash.

```bash
python3 -B -m unittest discover -s tests -p test_tos1_m7_fd.py -v
```

The tests generate AMD64 Mach-O programs for both modes, including errors,
alias lifetime, ring wrap, full pipes, EOF, readiness, closed handles and
table exhaustion. The M8 workflow additionally compiles
`scripts/compact_macos_m8_fd.c` with Apple Clang on Intel and ARM64. It
runs each original binary on its reference host before uploading it.
The probe checks a nonblocking empty read, duplicate handles, zero-timeout
poll and select, payload transfer and EOF.

Extract the two M8 reference artifacts for the tested revision under
`../m7refs/macos-m8-jq-{x86_64,arm64}/`. Build the M6 host runner and
loader as `../m7-run` and `../m7-loader.so`. Then run

```bash
set -eo pipefail
python3 -B scripts/compact_macos_m8_loader_check.py ../m7-loader.so ../m7refs ../m7-loader.json
for cpu in x86_64 arm64; do
  for mode in --stdin --stream; do
    printf 'Ryzova7\n' | ../m7-run "$mode" "../m7refs/macos-m8-jq-$cpu/fd-probe" -- fd-probe
  done
done
```

Each successful probe prints `Ryzova7` and exits 0. In the M8 evidence
compare `fd_probe` in each reference receipt with `descriptors` in
`loader.json` and `tos1_m7` in the native `qualification.json`. The
guest proof checks both executable digests, the input and all eight
stdout/stderr digests after reboot. Look for four `TOS1_M7_OK_` lines in
`fresh-serial.log`. Older jq-only reference archives can replay M6 but
cannot establish M7 descriptor parity.
