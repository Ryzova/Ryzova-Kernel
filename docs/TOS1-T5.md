# TOS1-T5 · Ask for an example or explain a command

In `ryz shell` or `ryz shell -i`, enter `help questions` to see 13 topics.
Use `how do I` or `how can I` before a topic. Capitalization, repeated
spaces and the final question mark are optional. In the interactive editor,
Tab completes one word at a time. From rc, use `ryz cmd 'how do I read a file?'`.

| Question or command | What happens |
| --- | --- |
| `how do I read a file?` | Suggests `type notes.txt` for Windows, `cat notes.txt` for Linux or macOS, and `read file notes.txt` for native. The workflow controls this choice. |
| `read file "Project A/notes.txt"` | Reads the relative path in every workflow and writes the bytes to standard output. |
| `how can I switch workspaces?` | Prints the example `switch to David`. Substitute an existing name. |
| `explain switch to David using windows for linux` | Describes the restore and both overrides without opening a workspace record. |
| `explain copy a to b` | Describes the new-file requirement. |
| `explain cp a b` | Warns that the destination may be overwritten in the Linux or macOS workflow. |
| `explain cat a \| cat >>b` | Describes both stages, the pipe and the append operation in the Linux or macOS workflow. |
| `explain last error` | Retains the existing explanation of the last failure category. |

## What the preview checks

The translator parses the complete line using the selected workflow. It
describes recognized operations using fixed messages, with a 1024-character
limit on the combined descriptions. It emits only a quoted message for a
successful preview. It never includes file names or variable values in that
message. The editor still displays the draft and keeps its usual session
history. A syntax error produces no partial preview.

The preview covers English file and workspace phrases, translated dialect
commands, pipes and redirections, and selected `ryz work`, `ryz workflow`
and `ryz target` forms. Launchers, `work run`, `work probe` and arbitrary
rc programs are outside its scope. A preview checks syntax only. File access,
record validity and program availability are checked when the real command
runs. Questions accept a fixed vocabulary. Scripts retain stop-on-error
behavior. Boot, grants, app routing and shared CI are unchanged.

## Reproduce on Linux

T5 starts at `7afb59fce5ee6a0e92d92eceb3a3fb88be9ad8bb`. From the repository
root with Python 3, a C11 compiler, make, byacc or yacc, awk and GNU find, run

```sh
cc -std=c11 -O1 -Wall -Wextra -Werror tests/ryzline_edit.c -o /tmp/ryzline-edit
/tmp/ryzline-edit
python3 -m unittest discover -s tests -p test_phase9_work.py -v
python3 -m unittest discover -s tests -p 'test_tos1_t*.py' -v
```

The tests use the repository's Unix rc and translator, host awk, a read
adapter and Linux console bindings for the real ryzline loop. Of 15 T5
methods, 14 failed on T4 with only the tests added. The remaining method
checks rejection of invalid input. With T5, all 80 Python tests passed
with zero failures or skips. The existing C editor assertions passed.
The following excerpt pairs input and prompts with output from a host run.

```text
ryz[native]> how do I copy a file?
Try copy notes.txt to backup.txt
ryz[native]> explain copy notes.txt to backup.txt
Preview only. Copy to a new file without replacing an existing file.
ryz[native]> how do I read a file?
Try read file notes.txt
ryz[native]> read file notes.txt
project notes
ryz[native]> use windows commands
ryz[windows->native]> how do I read a file?
Try type notes.txt
ryz[windows->native]> explain copy notes.txt backup.txt
Preview only. Copy a file. This may overwrite an existing file.
```

## Guest check

In guest rc with the matching installed terminal files, a writable /tmp and
the source checkout as the current directory, run

```sh
. /rc/lib/ryz-env && . ./tests/tos1_t5_guest.rc
```

Expect `TOS1_T5_GUIDE_OK`. In `ryz shell -i`, type `how do I cop`, press Tab,
then type ` a f` and press Tab again. Check the draft reads `how do I copy a file`.
Press Enter to see the example. The smoke script ran with host bindings.
The new guest scenarios and physical keyboard interaction remain unverified.

The Ryzova translator, help, editor changes, tests and note were AI-assisted.
