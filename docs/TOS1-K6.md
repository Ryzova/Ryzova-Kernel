# TOS V1 Core K6 · Parallel terminal applications

Run independent Compact applications from one AMD64 Ryzova terminal.
For example, if the three files support these arguments, run

```rc
ryz proc parallel ./report today :: ./convert.exe version :: ./count summary
```

The command waits for all three. Each receives a private argument vector
and null stdin. Its output appears in the order you typed the applications,
even when the last program finishes first. There is no implicit pipe
between applications. Use an ordinary pipeline for data dependencies.

To run up to two applications on distinct guest CPUs with a combined
32 MiB guest budget, try

```rc
ryz proc parallel --jobs 2 --budget 32 --pin --stats --memory 16 ./report :: --memory 16 ./convert.exe :: --memory 9 ./count
```

## Scheduling rules

- Give 2–16 applications separated by a standalone `::` word. The separator
  is reserved even when quoted. Put queue options first and ordinary
  [launch options](TOS1-CORE.md) before each image. Arguments after each
  image are literal. No command strings are evaluated.
- K6 preflights the complete list through the [K4](TOS1-K4.md) background
  launch policy. A missing application, invalid grant, interactive mode or
  single reservation larger than the budget rejects the whole list. Each
  interpreter still opens and validates its files at execution time.
- `--jobs N` limits active interpreters to 1–16, capped by the detected
  active CPUs. The default is up to four. Missing CPU information gives
  a single slot. The first waiting application has priority. If it needs
  more budget than is free, the queue waits. A slot can be reused as soon
  as the worker and both of its stream readers exit.
- By default, 9front schedules the native processes. With `--pin`, K6
  assigns each active slot a distinct guest CPU using the kernel's
  `wired` control before opening its start gate. Unavailable CPU information
  or a failed control write fails the launch. A guest CPU can itself be a
  virtual CPU. Pinning can constrain nested worker threads.
- `--budget MIB` sets the group reservation limit from 1 to 4112 MiB
  (default 4112). Each item reserves its [K3](TOS1-K3.md) page or frame
  ceiling, or its [K2](TOS1-K2.md) interpreter ceiling. Ordinary Linux
  reserves up to 144 MiB, Windows 64 MiB and macOS 9 MiB. Use `--memory`
  to tighten the normal ceiling. The queue does not reserve system RAM or
  account for native processes, pipe buffers, captures and runtime metadata.
- `--stats` writes an indexed receipt to stderr. `cpu=-1` leaves placement
  to the kernel. `peak` and `peak_mib` count simultaneous admissions and
  their reserved MiB. They do not measure speedup or resident memory.

## Output, errors and lifetime

The queue runs in the foreground. Each worker has a private descriptor
group, environment and namespace. The parent collects the first 65,536
bytes of each stream per item and drains the rest. Captures appear after
the group finishes. Truncation, capture failure or a failed application
causes a nonzero command status. An application failure still allows
other items to run. A setup failure stops further admissions, closes
unreleased gates and waits for workers already launched. Completed
side effects are not rolled back. No job records remain in `ryz proc list`.
For manual pause, stop or later inspection use `ryz proc start`.

## Verification

```sh
python3 -m unittest discover -s tests -p test_core_process.py -v
python3 -m unittest discover -s tests -p 'test_tos1_t*.py' -v
```

The host harness exercises out-of-order worker and reader exits,
reservation accounting, argument ownership, queue limits and rejection.
The Phase 3 QEMU session runs `tests/tos1_k6_guest.rc` on two vCPUs.
It requires Linux, Windows and macOS launches, two wired slots, one-slot
memory pressure, ordered byte comparisons with separate launches, bounded
capture, failure propagation and a fresh successful launch.
