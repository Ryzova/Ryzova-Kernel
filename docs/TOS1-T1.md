# TOS1-T1 · Switch workspaces in the current terminal

Base `origin/main` at `02ef9ea8fdffe221488d6424b884feff3ee1862b`,
branch `team/universal-terminal/tos1-t1-work`. W11 #223 and Core #225 were
reviewed for overlap. No unmerged changes are required.

Bare `ryz work` streams the normal list and adds one hint after success,
including how to save the first workspace. Scripts can keep using
`ryz work list`. The short form calls `ryz work use NAME` in the same shell.
For a reserved name, use the long form, for example `ryz work use list`.
The existing helper validates RW1 records. rc splits only on newlines,
checks success and changes directory before updating workflow, target and
prompt. No saved text runs as code. Permissions and the record format are unchanged.

## Linux AMD64 host

From the repository root with Python 3.12, GCC 14, GNU make, byacc
(20241231) and awk on Debian 13, run

```sh
python3 -m unittest discover -s tests -p test_phase9_work.py -v
python3 -m unittest discover -s tests -p test_tos1_t1_work.py -v
```

The existing suite passed 13/13 and T1 passed 7/7, with zero failures
or skips. Against the base, five of the seven T1 test methods failed.
The T1 suite builds the repository's Unix rc and host ryzwork in a temporary
directory, then sources the actual dispatcher. It redirects guest tool paths
to host builds, including the existing Linux jobs interpreter for a small ELF.
Install byacc if the rc suite reports a missing parser generator.

An interactive host rc session after saving two workspaces produced

```text
ryz[macos->linux]> ryz work david
ryz[linux->windows]> pwd
/tmp/t1-s9aw2in0/David files
ryz[linux->windows]> ryz work nowhere
cannot load workspace nowhere (missing, invalid or inaccessible)
ryz[linux->windows]> pwd
/tmp/t1-s9aw2in0/David files
ryz[linux->windows]> ryz work studio
ryz[macos->linux]> pwd
/tmp/t1-s9aw2in0/Studio
```

## Native and hardware coverage

No native build or Ryzova guest boot ran. QEMU was unavailable and the
pinned 9front image download timed out. Host coverage for `probe` verifies
dispatch only. Native rfork isolation and physical hardware remain untested.

The Ryzova dispatcher change and new tests were AI-assisted and reviewed
against the W9 helper and rc execution paths. No runtime or boot files changed.
