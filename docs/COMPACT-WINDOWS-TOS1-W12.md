# TOS1-W12 · Named inputs for Windows terminal filters

A Windows program can now use a filter script, its modules and lookup
tables while reading a live pipe. Each `-input-file NAME SOURCE` exposes one
read-only copy under the chosen guest name. No directory is shared.

## Run the example in Ryzova

The W12 guest fixture provides the unmodified AMD64 Windows jq 1.8.1,
four source files `s0` through `s3` and `module.in`. Run in rc from their directory.

```sh
. /rc/lib/ryz-env
ryz env windows
opts=(-stream 4194304 -P trace -b 16777216 -a 0x9fff881b -A 0xfffffffe -g 2:0xffffffff -g 3:0x811fffff -g 4:0xf)
files=(-input-file app.jq s0 -input-file lib/rates.jq s1 -input-file names.json s2 -input-file tag.txt s3)
ryz run --memory 6 $opts $files -argv jq.exe -b -M -r --unbuffered -L lib --slurpfile names names.json --rawfile tag tag.txt -f app.jq <module.in
```

The script imports the rates module, multiplies each quantity by three,
looks up a name in the JSON table and adds the text tag. Its two CSV rows are

```csv
1,"Ryzova","සිංහල",12
2,"Ryzova","東京",27
```

The masks match this executable. W11 large records also work with named
inputs. The fixture uses `--memory 18 -large-records -console` and `-g 3:0xcd1fffff`
for a separate byte-exact 4 MiB copy through a script file.

## File and execution limits

- Use the Windows launcher through `ryz run` or `compact-windows`. This
  option requires `-stream` and `-argv`. It cannot be combined with a directory
  grant, `-stdin`, `-batch` or GUI mode. `ryz open` has no new routing rule.
- Provide up to eight relative guest names on C. The Windows path validator
  folds ASCII case, normalizes separators, and rejects traversal, device
  names, invalid components and non-ASCII names. Aliases must be unique and
  one file cannot be another file's parent. Contents may include UTF-8.
- Each grant reserves 65,536 bytes against the memory limit, even for an
  empty source. The launcher checks PE grants and memory before copying the
  files. It checks all names before opening any source. Each source is
  measured, read and closed on one descriptor before guest execution.
  Supply stable ordinary files. A length mismatch fails admission. There is
  no atomic snapshot across separate files or concurrent same-size updates.
  Host metadata and the runtime's bookkeeping are outside guest accounting.
- A guest can read only the copies. The provider denies writes, creation
  and truncation. Win32 and CRT calls share a 4 MiB allowance for bytes
  obtained from the copies, including CRT read-ahead. Reopening or seeking
  does not reset it. These bytes cannot renew an instruction slice. The
  separate stream limits on stdin and combined stdout/stderr still apply.
- The read-only CRT subset covers `_open`, `_read`, `_close`, `_fdopen`,
  `_stat64` and `_fstat64`. File descriptors 3 through 15 share the existing
  stream table. `_fdopen` transfers ownership to a fresh `FILE` token.
  Use `fclose` after that transfer. Text mode translates CRLF and treats
  Ctrl-Z as EOF. Binary mode preserves bytes. Stat reports a regular
  read-only file with one link and its length. Times and identifiers are
  synthetic zeros. The six new calls are limited to the named input provider.
- Strict images require all static import grants. Trace launches bind these
  additional imports only with named inputs. Existing API numbers are stable.
  The Windows interpreter also implements the register and eight-byte
  memory forms of MOVDDUP used by jq when loading a module.

## Reproduce

Follow the [W1 QEMU setup](COMPACT-WINDOWS-TOS1-W1.md). Use Bash from the
repository root on AMD64 Linux with GCC, GNU ld, Python 3.12 and fresh
output directories.

```sh
export PYTHONDONTWRITEBYTECODE=1
python3 -m unittest discover -s tests -p test_compact_windows_w12_tos1_inputs.py -v
export CW_JQ_EXE="$(mktemp -d)/jq.exe"
curl -fsSL https://github.com/jqlang/jq/releases/download/jq-1.8.1/jq-windows-amd64.exe -o "$CW_JQ_EXE"
python3 tests/fixtures/windows_w12_tos1_inputs.py "$CW_JQ_EXE"
python3 tests/fixtures/windows_w12_tos1_guest.py ../guest/9front.qcow2.gz ../guest/9front.qcow2 ../guest/w12
```

On Windows AMD64 use `python tests/fixtures/windows_w12_tos1_inputs.py --pinned`.
The comparison checks the PE digest, two replies before EOF and six
workloads with exact stdout, stderr and exit codes. The guest also checks
a file changed by the producer after the first reply, refused launches,
and a freestanding Win64 client. This scope covers redirected terminal I/O.
It does not qualify physical hardware, interactive Windows Console Host,
ARM64, GUI applications or arbitrary Windows programs.
