# TOS V1 Core K7 · Adaptive application scheduling

Use `ryz proc capacity` for a single reading of the terminal's CPU load and
user memory. To let the terminal choose when to start independent Compact
applications, add `--adaptive` before the first application.

```rc
ryz proc capacity
ryz proc parallel --adaptive --stats ./report :: ./convert.exe :: ./count
```

The [K6](TOS1-K6.md) rules for supported images, literal arguments,
private grants, null stdin, bounded capture and status still apply. Without
`--adaptive`, the queue keeps its original first-in, first-out policy.

## How the queue makes a decision

The queue reads the system before starting any interpreter and again after
each worker and both of its stream readers have exited if more work remains.

- **CPU.** The first 16 contiguous CPU records in `#c/sysstat` are usable.
  CPU zero reports the decaying system load in thousandths of a CPU.
  For each full 1000 units the queue removes one lane from that CPU count,
  keeping at least one. It honors the original `--jobs` ceiling (default
  four) and recovers at most one lane per refill. Missing or malformed CPU
  data gives one lane, or a failure with `--pin`. In a capacity report,
  `cpus=0` signals this fallback. The reported `lanes` precedes queue limits.
- **Memory.** From `/dev/swap`, multiply unused user pages by page size and
  round down to MiB. Reserve one eighth of total user memory rounded up to
  MiB, with a minimum of 16 MiB. The remaining `usable_mib` and `--budget`
  (default 4112 MiB) both limit the sum of active guest reservations.
  K7 adds no disk swap or extra cache allowance. A worker's full reservation
  stays charged even if some of its pages already affect the sample.
- **Order.** If an active job leaves room for a smaller waiting application,
  K7 can start the first one that fits. Each waiting application can be
  passed only once. For example, with two available lanes, a 17 MiB budget
  and reservations of 16, 16 and 1 MiB, applications 1 and 3 can start
  together. Application 2 gets priority at the next opportunity. Captured
  output still appears in the order 1, 2, 3. File writes and other side
  effects can occur in any order. Use separate commands for dependent jobs.

If a single reservation exceeds the initial headroom, the entire batch is
rejected before launch. A later drop can delay refills. If the oldest
reservation still cannot fit once all workers have finished, the queue
returns an error. Missing or malformed memory data stops new launches.
In each case, running jobs drain and prior side effects remain.

`--stats` adds each submitted task's dispatch `order` and `bypassed` flag
to stderr. The K7 summary counts valid samples, samples that reduced either
limit, CPU fallbacks and out-of-order admissions. Its `lanes` and
`budget_mib` describe the last sample. K6 retains the original width,
peak admission count, peak reserved MiB and application failure count.

This is an admission policy for one foreground batch. The native kernel
continues to schedule processes. Measurements can change immediately and
are shared with other applications. Neither reservations nor `capacity`
guarantee physical memory, resident set size, completion time or speedup.

## Verification

```sh
python3 -m unittest discover -s tests -p test_core_process.py -v
python3 -m unittest discover -s tests -p 'test_tos1_t*.py' -v
```

The host tests exercise malformed counters, pressure changes, drain
ordering, bounded bypass and unchanged K6 behavior. Phase 3 runs
`tests/tos1_k7_guest.rc` in AMD64 QEMU with two vCPUs and 2048 MiB RAM.
It checks native readings, Linux, Windows and macOS refills, byte order,
preflight rejection and recovery. Live load may select either one or two
lanes. The host harness forces the two-lane bypass case independently.
