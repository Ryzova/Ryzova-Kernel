# TOS1-T7 · Run English commands in order

In `ryz shell` or `ryz shell -i`, start in a writable directory with no
`Project` folder. Type the preview first, then run the second line.

```text
explain create folder Project and go there
create folder Project and go to Project
```

The second line creates the directory and enters it. If creation fails,
the shell stays where it was. Use `go there` immediately after `create
folder PATH` to avoid repeating a name. It refers only to that step.

| Try in the terminal | What happens |
| --- | --- |
| `create folder "Work and Play" and go there and save workspace Demo` | Create a folder, enter it and save that directory with the current workflow and target. |
| `switch to Demo using linux for windows and where am I` | Restore Demo with overrides and display the result. |
| `count files ending with .txt and larger than 1 KB and count folders` | Run one filtered file count followed by a folder count. |
| `copy draft to backup and read file backup` | Create a new copy and display it only on success. An existing backup is preserved. |
| `help chains` or `how do I chain commands?` | Print guidance without performing the example. |

## Rules

- Join two to eight supported English commands with a separate, unquoted
  `and`. Verbs and the connector ignore case. Quoting or expanding a variable
  cannot turn data into a separator. Quote spaces in names.
- The starting workflow determines quoting, variable expansion and path
  syntax for the whole line. Each step uses the current directory and state
  left by earlier steps. The usual `ryz cmd LINE`, interactive reader and
  script shell boundaries still apply.
- The translator checks every step before execution. A syntax error prevents
  the entire chain from running. A runtime failure stops the remaining steps
  and preserves earlier effects. There is no rollback. Use `explain last error`
  for the failure category. A zero count succeeds. A failed search stops the chain.
- Prefix the whole line with `explain` for a description without running it.
  Preview checks syntax only. The editor can still display and remember input.
- Chain English file, directory, search, workspace, profile and help phrases.
  Use `where am I` without a question mark. Keep dialect commands, `ryz`
  commands, pipes, redirection, questions and `exit` on separate lines.
- In the interactive reader, try `create folder Project an` then Tab, followed
  by ` go th` then Tab. The editor skips path suggestions after navigation or
  a workspace switch. The existing quote and backslash restriction on Tab
  still applies. Type the full connector after a filtered folder search.

## Host evidence

Parent `6482921c3d0280dd8f2415b210820c928cabca48`. From the checkout root
on Linux AMD64 with Python 3, a C11 compiler, make, byacc or yacc, awk and GNU find, run

```sh
cc -std=c11 -O1 -Wall -Wextra -Werror tests/ryzline_edit.c -o /tmp/ryzline-edit
/tmp/ryzline-edit
python3 -m unittest discover -s tests -p test_phase9_work.py -v
python3 -m unittest discover -s tests -p 'test_tos1_t*.py' -v
```

On T6 with just the new tests, 16 of 20 T7 methods failed. With T7, all
13 workspace and 104 terminal tests passed. The host runs this tree's Unix
rc, editor and helper with host awk and console bindings. When Core's K1
fixture is present, the T1 launch test checks its actual argument vector
and runs the ELF with the host jobs tool. Guest execution remains separate.

This excerpt pairs input with prompts and output from one host reader session.

```text
ryz[native]> how do I chain commands?
Try create folder Project and go to Project
ryz[native]> create folder Project and go there and save workspace Demo
ryz[native]> create folder Notes and count folders
1
ryz[native]> go to .. and switch to Demo and where am I
directory /tmp/tmpb_gwwxhv/Project
workflow native
target native
```

## Guest check

From the checkout in a rebuilt guest with a writable /tmp, run

```sh
. /rc/lib/ryz-env && . ./tests/tos1_t7_guest.rc
```

Expect `TOS1_T7_CHAINS_OK`. This script passed with host bindings. Native
guest and physical keyboard qualification for these new scenarios remain open.
The terminal changes, tests and notes were AI-assisted. Boot, graphics,
launch policy, grants, application runtimes and shared CI are unchanged.
