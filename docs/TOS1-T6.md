# TOS1-T6 · Find, count and rank files in the current project

Start in the directory to search. Type `help search` in `ryz shell` or
`ryz shell -i`. The same phrases work in `ryz cmd LINE` and `ryz script FILE`.
The interactive reader completes search keywords with Tab. Try `cou` then Tab
for `count` or type `find fo` then Tab for `find folders`. The shorter
`co` and `find f` shortcuts still give `copy` and `find file`.

| Input | Result |
| --- | --- |
| `find files ending with .txt` | Relative paths of matching files, one per line. |
| `find folders named "Project A"` | Directories with that exact name. |
| `count folders starting with Lab` | Number of matching directories, including zero. |
| `count files ending with .log and larger than 1 MiB` | Number of matching files over 1,048,576 bytes. |
| `show 3 largest files starting with report` | Up to three rows of byte count, a tab and the relative path. |
| `explain find files smaller than 1 KB` | Describe the search without visiting the directory. |
| `how do I find large files?` | Suggest a command without running it. |

## Rules and limits

- Use `find` or `count` with `files` or `folders`, or `show [N] largest files`.
  N defaults to 5 and ranges from 1 to 20. Largest files come first, with
  ties ordered by path bytes. Ordinary listings follow directory order.
- Match a basename with `named`, `starting with` or `ending with`. The match
  is literal and case-sensitive. Quote spaces. Hidden names are included.
  The existing singular `find file NAME` keeps its original exact lookup.
- File queries can use `larger than` or `smaller than`. Join a name filter
  and a size filter with `and` in that order. Equal sizes are excluded.
  Use up to 15 decimal digits for bytes or up to 6 digits with KB, MB, GB
  (powers of 1000) or KiB, MiB, GiB (powers of 1024). Units ignore case.
- The helper reads directory metadata in the current namespace and never
  opens a matched file to read its contents. The Linux host skips links
  and special files. The 9front path uses non-directory entries, detects
  ancestor binds by server, device and qid, and can cross other mounts.
  Results reflect the tree during traversal. Changing files can affect results.
- Direct children are level 1. The search includes level 16, up to 100,000
  entries and a 4096-byte path buffer including the leading `./` and space
  for a separator and terminator. No workspace store is created. The ranking
  keeps at most N results. A count keeps only a counter.
- A failed read, an over-limit traversal or an unsupported name such as one
  containing a newline gives an error. No incomplete total or ranking is
  printed. A streaming `find` can have printed earlier paths. No matches
  gives a failed search for lists and rankings. Counts succeed with zero.
  A failed command stops a script. The interactive shell can continue.

## Linux AMD64 evidence

Parent `4c83a55056d21ebbfb6c2b656f0c33671e555262`. Use Python 3, a C11
compiler, make, byacc or yacc, awk and GNU find from the checkout root.

```sh
cc -std=c11 -O1 -Wall -Wextra -Werror tests/ryzline_edit.c -o /tmp/ryzline-edit
/tmp/ryzline-edit
python3 -m unittest discover -s tests -p test_phase9_work.py -v
python3 -m unittest discover -s tests -p 'test_tos1_t*.py' -v
```

With only the T6 tests on T5, 16 of 17 methods failed. The invalid-input
test already passed. The new tests build Unix rc and the workspace helper
from this tree, with host awk, a line reader and Linux bindings for the
editor. This excerpt pairs input with prompts and output from a real host
reader session. Both 1600-byte files fit in the ranking.

```text
ryz[native]> find folders named Reports
Reports
ryz[native]> count files ending with .txt
2
ryz[native]> find files ending with .txt and larger than 1 KB
Reports/weekly.txt
ryz[native]> show 3 largest files
2700	Reports/sales.csv
1600	Reports/weekly.txt
1600	main.c
ryz[native]> use windows commands
ryz[windows->native]> count files smaller than 1 KiB
1
```

## Guest check

With the rebuilt helper and editor and matching rc files installed, source
the smoke script from the checkout in guest rc with a writable /tmp.

```sh
. /rc/lib/ryz-env && . ./tests/tos1_t6_guest.rc
```

Expect `TOS1_T6_SEARCH_OK`. This script passed with host bindings. The new
scenarios still need native guest and physical hardware qualification.
The terminal search, help, tests and notes were AI-assisted. Boot, grants,
application routing, graphics, Compact runtimes and shared CI are unchanged.
