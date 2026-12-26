# One-minute terminal demo

Start the recording at an rc prompt in a booted Ryzova AMD64 guest containing /rc/lib/ryz-env and /rc/lib/ryz-translate.awk. QEMU on the host provides the virtual machine. Enter these commands in the guest. Allow about a minute after boot. The clip demonstrates command translation, independent target selection and session restoration.

### Before recording

Source the dispatcher and create an empty scratch directory. Use a fresh rc shell or choose a fresh directory if this name already exists.

```rc
. /rc/lib/ryz-env
mkdir /tmp/demo.$pid && cd /tmp/demo.$pid
```

### Record

| Time | Action | What to show |
| --- | --- | --- |
| 0–15 s | Start Ryzova and select Windows commands | The prompt changes within the same terminal. |
| 15–30 s | Create and read a file | The Windows-style variable expands and type reads the file. |
| 30–50 s | Select Macintosh commands targeting Windows | cat reads the same bytes. Status shows workflow macos and target windows. |
| 50–60 s | Return to native rc | The original prompt and directory are restored. |

```text
ryz start
ryz env windows
ryz shell
set NAME=Ryzova
echo %NAME% >hello.txt
type hello.txt
ryz env trans macintosh windows
cat hello.txt
ryz status
exit
ryz stop
pwd
```

Both reads should print `Ryzova`. An unconfigured compiler in the status output is expected on a guest without a cross-build adapter. The commands in the clip only require the installed terminal components. [Translated command qualification](https://github.com/RyzovaTech/Ryzova-Kernel/actions/runs/46247012468)

### Demonstrating a real Windows build

The build demonstration additionally needs a portable C project with main.c and test.rc, a working Windows cross-build adapter and an installed Compact Windows launcher. In that prepared project run `ryz start`, `ryz env trans macintosh windows`, `ryz build`, `ryz run`, `ryz test` and `ryz stop`. The CI adapter accepts the generated test fixture and lives for the duration of the run. Label any footage from that run accordingly.

| Qualified behavior | Reproduction and evidence |
| --- | --- |
| Two guest-requested Windows builds with different output, project tests and rc restoration | [Guest build exercise](../../scripts/terminal_devloop.py) · [T8A run](https://github.com/RyzovaTech/Ryzova-Kernel/actions/runs/46346182198) |
| Native compiler failure and recovery, wrong executable rejection and explicit read grants | [Guest recovery exercise](../../scripts/u1_jq.py) · [T8B run](https://github.com/RyzovaTech/Ryzova-Kernel/actions/runs/46347867972) |
| Supported AMD64 ELF, PE and Mach-O execution profiles | [Runtime scope](T5.md) · [Application drive run](https://github.com/RyzovaTech/Ryzova-Kernel/actions/runs/46272601324) |

The qualification covers the tested CLI workloads and operations. GUI applications, arbitrary platform APIs and full foreign shell grammars remain outside that evidence.
