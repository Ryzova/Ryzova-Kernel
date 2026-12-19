# TOS1-T4 · Tab completion in the interactive terminal

Start `ryz shell -i` on the ANSI console. Press Tab at the end of a word.
The editor extends the common prefix, shows up to six matching names and
waits for more input. Type a space to start the next word. Enter submits
the line. Ctrl+C clears the draft.

| Draft before Tab | Result |
| --- | --- |
| `swit` | `switch` |
| `show a` | Offers `all` and `available` and leaves the draft unchanged. |
| `go to Pro` | `go to Projects/` if Projects is the only matching directory. |
| `switch to Da` | `switch to David` if David is the only matching workspace. |
| `ryz work us` | `ryz work use` |
| `set build target to lin` | `set build target to linux` |
| `typ` | `type` in the Windows workflow. |
| `ryz wor` | Preserves the existing `ryz workflow` shortcut. Type `ryz work ` with a space for workspace choices. |

Every matching entry contributes to the common suffix, including entries
outside the preview. Suggestions go to stderr. The submission on stdout
keeps the existing RYZ_LINE marker. The editor never runs a suggestion.
It reads workspace names from the directory under home without creating
a store or evaluating records. Record validity is checked when used.
Use `ryz work use NAME` to select a name reserved for a subcommand.

Completion covers unquoted words, selected English phrases, profile
selectors, dialect commands and paths. It stops at quotes and backslashes
or inside a word. For names with spaces, type the quoted name manually.
The menu omits names longer than 48 bytes and names outside its plain
ASCII character set. The edit buffer still holds 1024 runes. Plain
`ryz shell` and `ryz script` retain their existing line reader.

## Reproduce on a Linux host

The branch starts T4 at `e3f6b9305aa6c8a33987a21f7f5984768a346eb0`.
Use a C11 compiler, Python 3, make, awk, GNU find and byacc or yacc.

```sh
cc -std=c11 -O1 -Wall -Wextra -Werror tests/ryzline_edit.c -o /tmp/ryzline-edit
/tmp/ryzline-edit
python3 -m unittest discover -s tests -p test_phase9_work.py -v
python3 -m unittest discover -s tests -p 'test_tos1_t*.py' -v
```

The existing editor assertions passed. The Python suites passed 65 tests
with zero failures and zero skips, including 13 T4 methods. All 13 T4
methods failed with only the new tests applied to T3. The Linux harness
compiles the real ryzline main loop with bindings for 9front console,
UTF and directory calls. One test sends keystrokes through that loop,
the repository's Unix rc, the translated reader and the real host
workspace helper. It saves and restores a Windows workflow with a Linux
target, reads a project file with `type` and checks the parent shell.

## Guest check

In an empty test directory, start `ryz shell -i`. Enter `save workspace David`
under a fresh home. Type `swit`, Tab, space, `t`, Tab, space, `Da`, Tab.
Verify the draft reads `switch to David`. Press Ctrl+C and verify the
line clears. Type `show a` and press Tab to check the choice list.
Press Ctrl+C, then enter `exit`. Follow the [Q1 console checks](Q1-TERMINAL-DX.md)
for paste review and keyboard handling.

The new cases ran on the host. The host bindings do not qualify native
console timing, guest directory I/O or physical keyboards. The T4 editor,
tests and note were AI-assisted. Runtime routing and shared CI are unchanged.
