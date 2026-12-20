# TOS1-T2 · Workspace commands in plain English

This follow-up to T1 at `18242128bfdfc7c2da577170215f74e720408e54`
uses the terminal [dispatch and error handling goal](terminal/T0.md)
and adds a small workspace vocabulary on the same development branch.
The phrases work one line at a time in `ryz shell`, `ryz cmd LINE`
and `ryz script FILE`. From rc, try `ryz cmd 'help workspaces'`.

| In ryz shell | Result |
| --- | --- |
| `help workspaces` | Show syntax and an example. |
| `where am I?` | Print the live directory, workflow and build target. |
| `save workspace David` | Save a new record. Existing records are never replaced. |
| `list workspaces` | Print the same names as `ryz work list`. |
| `show workspace David` | Print the saved workflow, target and directory. |
| `switch to David using windows for linux` | Use the saved directory with Windows commands and a Linux build target. |

The rc form is `ryz work use NAME [using WORKFLOW] [for TARGET]`.
Omit either option to inherit that field. Omit both to restore the original
record, including for a name such as `list`. Profiles are native, windows,
linux and macos with macintosh as an alias. English keywords and profile
names ignore case in phrases. Workspace names keep their case.

Only these fixed phrases are recognized. Pipes and redirections within a
phrase are rejected. The translator quotes data arguments. The helper validates
the record before rc changes directory or updates either selector. Errors go
to stderr. The reader uses rc's success test so a successful pipeline can
be followed by another script command. Scripts still stop on failure and run
in a child shell. No change to RW1, grants, boot, graphics or application routing.

## Linux AMD64 host evidence

Use Python 3, make, byacc or yacc, awk and a C11 compiler from the repository root.

```sh
python3 -m unittest discover -s tests -p test_phase9_work.py -v
python3 -m unittest discover -s tests -p test_tos1_t1_work.py -v
python3 -m unittest discover -s tests -p test_tos1_t2_work.py -v
```

The three suites passed 13, 7 and 14 tests respectively with zero failures
or skips. With only the test changes applied to T1, 12 of the 14 T2 methods
failed. The harness builds this tree's Unix rc and host ryzwork. It sources
the actual dispatcher, runs the translator with host awk and uses a one-line
host reader for the guest read command. The following excerpt came from
a host pseudo-terminal with those same bindings.

```text
ryz[macos->windows]> ryz shell
ryz[macos->windows]> save workspace david
ryz[macos->windows]> list workspaces
david
ryz[macos->windows]> switch to david using windows for linux
ryz[windows->linux]> type notes.txt
project notes
ryz[windows->linux]> switch to absent
ryzwork: absent: cannot open workspace, check ryz work list and permissions
ryz[windows->linux]> where am I?
directory /tmp/t2-15w1cjdx/David files
workflow windows
target linux
ryz[windows->linux]> switch to david
ryz[macos->windows]> cat notes.txt
project notes
```

T2 native 9front build, guest execution and hardware testing were not run
locally. QEMU was unavailable and the pinned image download timed out.
Host checks cover command selection, not foreign OS compatibility, the
native isolation probe or execution of cross-compiled applications.

The Ryzova terminal changes, tests and evidence note were AI-assisted.
