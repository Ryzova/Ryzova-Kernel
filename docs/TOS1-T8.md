# TOS1-T8 · Manage files and folders in English

In `ryz shell` or `ryz shell -i`, try `help files`. The same phrases work in
`ryz cmd LINE` and `ryz script FILE`. Start in a writable project directory.
Quote names and text containing spaces.

| Command | Effect |
| --- | --- |
| `create file empty.txt` | Create a new zero-byte file. |
| `create file notes.txt with text "Hello"` | Create a new file containing Hello and one newline. |
| `rename file notes.txt to "My Draft.txt"` | Change the name within its current folder. |
| `create folder Reports and copy file "My Draft.txt" to Reports` | Make the folder and copy the file into it. |
| `rename folder Reports to Archive` | Rename the folder with its contents intact. |
| `show details for "Archive/My Draft.txt"` | Print the type and byte length without reading the contents. A folder reports its type only. |
| `explain rename file "My Draft.txt" to final.txt` | Describe the operation without changing a file or disclosing the operands in the response. |
| `how do I rename a folder?` | Print an example. |

## Rules and limits

- Use a new name for create, copy and rename. A collision fails the step.
  A failed chain keeps previous changes and stops later steps. Type
  `explain last error` for guidance. Preview checks syntax only.
- A text value is one argument. Empty quotes produce a blank line. The
  starting workflow controls variable expansion and path separators.
  Input may appear in the editor's history or process arguments. Avoid secrets.
- Creation, metadata and rename take paths relative to the working directory.
  A leading `./` is optional. Empty components and internal `.` or `..`
  are rejected. The helper limits the normalized path including `./` to
  1,023 bytes and text to 8,192 bytes. The existing input limits also apply.
  Use a single new basename, as in `rename file docs/a to b` for `docs/b`.
  Renaming a folder does not rewrite paths in existing workspace records.
- `copy file SOURCE to DESTINATION` uses the existing create-only copy
  helper, including its directory destination behavior. `copy file to backup`
  still copies a source named `file`. The Windows dialect's separate
  `copy SOURCE DESTINATION` syntax retains its overwrite behavior.
- Tab offers keywords, source paths and folders. It avoids suggesting
  existing entries for create, rename destinations and text. The reader
  skips completion after quotes or backslashes. After a pending directory
  change it skips local path suggestions.
- The helper uses the caller's namespace. Parent links or mounts can be
  traversed. The Linux host rejects final links and special files for
  rename and metadata. Linux rename uses `renameat2` with `RENAME_NOREPLACE`.
  Other host platforms without this binding refuse rename. On 9front,
  non-directory entries are treated as files. The helper checks for an
  existing name and relies on the 9P server's collision rules for wstat.
- Create uses an exclusive open with mode 0600. Readers may see a write in
  progress. Cleanup checks file identity before removing a failed write.
  The check and removal are separate operations. Concurrent changes to
  the namespace can race metadata checks. No multi-step rollback, deletion
  command or cross-directory move is provided.

## Reproduce on Linux AMD64

Parent `519302be07e0b9005ceb115a60d77f52b505ed37`. Use Python 3, a C11
compiler, make, byacc or yacc, awk, GNU find and a filesystem with Linux
non-replacing rename and sparse file support. Run from the checkout root.

```sh
cc -std=c11 -O1 -Wall -Wextra -Werror tests/ryzline_edit.c -o /tmp/ryzline-edit
/tmp/ryzline-edit
python3 -m unittest discover -s tests -p test_phase9_work.py -v
python3 -m unittest discover -s tests -p 'test_tos1_t*.py' -v
```

Of the 21 initial T8 methods, 17 failed on T7. A separate test for the
native rename branch first reproduced a false failure on a positive wstat
return. All 13 workspace and 126 terminal tests passed on the T8 host tree.
The 22 T8 methods include short writes, a replaced pathname, two
sets of competing writers, a sparse file larger than 4 GiB, UTF-8, input
through the editor, and a simulated 9P metadata server. The Unix rc,
translator and helper use host utilities and console bindings.

This excerpt pairs the actual reader prompts and output with the supplied input.

```text
ryz[native]> create file notes.txt with text "Hello" and rename file notes.txt to draft.txt
ryz[native]> create folder Reports and copy file draft.txt to Reports
ryz[native]> rename folder Reports to Archive and show details for Archive/draft.txt
type file
bytes 6
ryz[native]> read file Archive/draft.txt
Hello
```

## Guest check

With the rebuilt editor, helper and matching rc files installed, run from
the checkout in a guest with writable /tmp.

```sh
. /rc/lib/ryz-env && . ./tests/tos1_t8_guest.rc
```

Expect `TOS1_T8_FILES_OK`. This smoke script passed with host bindings.
The new commands still need a direct guest run and physical hardware testing.
The terminal changes, tests and notes were AI-assisted. Boot, app routing,
grants, graphics, Compact runtimes and shared CI are unchanged.
