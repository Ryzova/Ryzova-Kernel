# TOS1-L1 · Paged Linux writev

Base `02ef9ea8fdffe221488d6424b884feff3ee1862b` rejected syscall 20 with
VM status 5. The static AMD64 paged interpreter now accepts up to 16
little-endian iovecs on stdout and stderr, matching the ordinary vector
count limit. Zero count skips the table. Empty entries skip their base.

Both `write` and `writev` stage up to 4096 bytes through checked reads before
one callback. An empty request returns zero without output. A short result
is returned without retry. Only positive bytes actually written count toward
the shared 1 MiB job limit. Negative callback results pass through. A bad
mapping stops the job with status 2. Unsupported descriptors, excessive
counts or sizes, budget overruns and invalid callback overcounts stop it
with status 5. Rejected guest input emits no prefix. Frame and instruction
limits, grants and the ordinary interpreter are unchanged.

## Linux AMD64 host

From the repository root in Bash with GCC 14.2 and Python 3.12, both suites
passed under UBSan (13 Work V1 and 7 L1, zero failures or skips).

```sh
python3 -m unittest discover -s tests -p test_phase9_work.py -v
python3 -m unittest discover -s tests -p test_phase9_tos1_l1.py -v
cc -nostdlib -static -no-pie -Wl,--build-id=none tests/fixtures/tos1_l1_writev.S -o /tmp/tos1-l1
cc -O2 -std=c11 -Wall -Wextra -Werror ryzova/compat/linux/{elf64,namespace,syscall,subset_vm,memory,process,cpu,jobs,jobs_probe}.c -o /tmp/work-runner
/tmp/tos1-l1
/tmp/work-runner --paged 1 /tmp/tos1-l1
```

The 13,208-byte ELF checks returns of 12, 4 and 0. Native Linux and Compact
both exited 0 with stdout `TOS1-L1 OK!\n` and stderr `OK!\n` before runner
diagnostics. The first table word and both four-byte buffers cross pages.
The buffers at `0x404ffe` and `0x40404ffe` are 1 GiB apart. Peak residency
was eight frames. This demonstrates sparse address reach only.

## Ryzova AMD64 guest

Using the pinned 9front 11952 image under QEMU 10.0.13 (TCG, 2 vCPUs,
2048 MiB), I ran native `mk install` for compact-linux and ryzwork and
`mk` in /sys/src/9/pc64. The installed 9pc64 matched the build by `cmp`.
After reboot, `cat '#Z/version'` printed `Ryzova Kernel 0.1.0-dev`.
The host and guest ELF SHA-256 matched
`c0540c76a97b4f6e089573f8e414e49b5e516838db162fb09d0f4032069d012c`.

For the rejection case, rebuild the same fixture with `.quad last, 4`
changed to `.quad 0, 4`. Copy both ELFs into the guest and run in rc.

```sh
. /rc/lib/ryz-env
! ryz open --paged 1 /tmp/l1-bad >/tmp/rejected && ! test -s /tmp/rejected && echo REJECT_OK
ryz open --paged 1 /tmp/tos1-l1 && echo L1_GUEST_OK
echo 'TOS1-L1 OK!' >/tmp/expected
ryz open --paged 1 /tmp/tos1-l1 >/tmp/stdout >[2]/tmp/stderr && cmp /tmp/expected /tmp/stdout && echo L1_CMP_OK
cat /tmp/stderr
```

All three checks passed. Serial output from the rejection and next launch included

```text
WORK_PAGED status=2 peak_pages=8 faults=8 evictions=0 steps=7
REJECT_OK
TOS1-L1 OK!
OK!
WORK_PAGED status=0 peak_pages=8 faults=8 evictions=0 steps=26
L1_GUEST_OK
```

Physical hardware and the full release qualification suite were not run.
