# TOS1-T3 · Everyday terminal commands

T3 extends the T2 translator at `e6fdf1f0f4bd341efcec24e9055c45eb5ed92f01`
on `team/universal-terminal/tos1-t1-work`. In `ryz shell`, type `help commands`.
From rc, try `ryz cmd 'show my current workspace'`. The same phrases work in
`ryz script FILE` in a child shell.

| Phrase | Behavior |
| --- | --- |
| `create folder "Project A"` | Create a directory relative to the current location. |
| `go to "Project A"` | Change the current shell's directory. |
| `show all files` | List immediate files and directories, including dot names. |
| `find file notes.txt` | Match the exact, case-sensitive basename up to 16 levels below the current directory. |
| `copy notes.txt to backup` | Copy to a new file or into an existing directory. |
| `use windows commands` | Change only the command workflow. |
| `set build target to linux` | Change only the build target. |
| `show my current workspace` | Show the live directory, workflow and target, including unsaved changes. |
| `show available tools` | Check a fixed list of common executables under /bin without launching them. |
| `explain last error` | Explain the most recent translated failure in this shell using its category. |

These phrases occupy one complete line. The existing tokenizer handles quotes,
variables and Windows backslashes. Only fixed operations and quoted data go to
rc. A single insertion, deletion, substitution or adjacent swap in selected
verbs can produce a suggestion. The user must enter the corrected command.
The error explanation retains only a category. It cannot reconstruct arbitrary
program failures. Scripts still stop on failure.

The new copy form streams bytes to an exclusively created file with mode 0600.
It leaves existing files intact and attempts to remove partial output on I/O
failure. It does not copy file metadata. Windows `copy SOURCE DEST` and Unix
`cp SOURCE DEST` retain their ordinary overwrite semantics. An incomplete
`copy SOURCE to` is rejected. Spell a literal Windows destination named
`to` as `./to`. Paths use the caller's namespace and permissions. Search
uses the line-oriented output of 9front walk and assumes no embedded newlines
in names. Unreadable directories can limit results.

## Host reproduction

Run in a clean checkout with a C11 compiler, make, byacc or yacc, Python 3,
awk and GNU find. The host tests build the repository's Unix rc and ryzwork,
source the real dispatcher and run the translator with host awk. A one-line
reader and GNU find adapt the missing 9front read and walk commands.

```sh
python3 -m unittest discover -s tests -p test_phase9_work.py -v
python3 -m unittest discover -s tests -p test_tos1_t1_work.py -v
python3 -m unittest discover -s tests -p test_tos1_t2_work.py -v
python3 -m unittest discover -s tests -p test_tos1_t3_commands.py -v
```

On Linux AMD64 the suites passed 13, 7, 14 and 18 tests respectively,
with zero failures or skips. With only the new tests on T2, 17 of the 18
T3 methods failed. Checks include conflicting writers, a forced partial
write, error recovery, scripts and legacy command translation.

An excerpt from a host pseudo-terminal with the same bindings follows.

```text
ryz[native]> ryz shell
ryz[native]> create folder "Project A"
ryz[native]> copy notes.txt to "Project A"
ryz[native]> find file notes.txt
Project A/notes.txt
notes.txt
ryz[native]> go to "Project A"
ryz[native]> show all files
notes.txt
ryz[native]> use windows commands
ryz[windows->native]> set build target to linux
ryz[windows->linux]> save workspace david
ryz[windows->linux]> swich to david
Did you mean "switch to david"?
ryz[windows->linux]> explain last error
Check the words and quotes. Type help commands for examples.
ryz[windows->linux]> switch to david
ryz[windows->linux]> show my current workspace
directory /tmp/t3-be863oxq/Project A
workflow windows
target linux
ryz[windows->linux]> type notes.txt
project notes
```

## Guest reproduction and limits

With the matching rc files and rebuilt ryzwork installed, run from the
repository root in guest rc with a writable /tmp.

```sh
. /rc/lib/ryz-env && . ./tests/tos1_t3_guest.rc
```

Expect `TOS1_T3_COMMANDS_OK`. The script uses a new scratch directory and
a child shell. The host suite ran this script with the bindings above.
Local QEMU and physical hardware were unavailable. A separate native CI build
does not establish that the new guest script ran.

The terminal changes, tests and note were AI-assisted. No boot, application
routing, grant, GUI, runtime or shared CI files changed.
