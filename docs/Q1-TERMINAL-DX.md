# Q1 interactive console and Q12 replay

The Windows Terminal + WSL route below is pending hands-on qualification. Use an existing WSL environment with Bash, coreutils and qemu-system-x86_64. Run from the matching source checkout. Use only the standalone private qcow2 and digest supplied together for the approved revision. Keep the original image in a trusted directory. The launcher uses disposable writes, no guest NIC and a dedicated serial stream. Closing the tab discards all guest changes.

    bash scripts/q1-terminal.sh "/path/to/candidate.qcow2" "$EXPECTED_SHA256"

Record the source SHA, published private digest, launcher verification output, Windows Terminal version, WSL distribution, QEMU version and options. Accept the boot default and log in as glenda. Run `ryz shell -i` at the rc prompt. An inactive session starts in native mode. Use `ryz env linux` before trying echo commands. Type `exit` to return to the parent rc session. Plain `ryz shell` and `ryz script FILE` use the existing line reader.

| Input | Expected behavior |
| --- | --- |
| Backspace (08 or 7f), Delete (CSI 3~) | Remove the preceding or next rune |
| Left, Right, Ctrl+Left, Ctrl+Right | Move one rune or one space-delimited word |
| Home / Ctrl+A, End / Ctrl+E | Move to a line boundary |
| Up, Down | Recall up to 32 entries and recover the draft |
| Type a substring, Ctrl+R, repeat | Visit older matching commands |
| Tab | Extend an unquoted command or path by its common safe suffix |
| Ctrl+C, Ctrl+L | Clear the draft or redraw the screen |
| Ctrl+D on empty input | Leave the editor |

The VT frontend must honor bracketed paste mode (CSI ?2004h) and frame clipboard text with CSI 200~ and CSI 201~. Standard rc input and the QEMU graphical console are outside this paste procedure. The guest requests raw console input for each edited line and restores console mode on exit. The editor treats DEL as backward erase and uses the distinct VT Delete sequence for forward erase.

## Independent acceptance run

1. Start a fresh disposable session. Correct `echo abx` with Backspace, insert and delete in the middle, edit a Sinhala rune, try word and boundary motions, and complete `cat /bin/ryzlin` with Tab. Cancel the draft before executing it.
2. Recall a harmless echo command across Linux, Windows and macOS workflow switches. Check `ryz workflow` after each switch. Test reverse search, cancellation and redraw.
3. First paste only `echo PASTE_PROBE` without a newline using Ctrl+Shift+V. Require a preview and cancel with n. Stop clipboard testing if the preview is missing. Record the frontend failure.
4. On an empty line paste two harmless lines, `echo FIRST` and `echo SECOND`. Wait at the guest confirmation. Verify no output lines before approval, cancel and check for zero executions. Repeat and type lowercase y. Require each output exactly once in order. Capture the transcript including prompts and the decision.
5. Exit and verify the original rc directory and workflow. Repeat the scripted and piped regression suite. Attach observations, input bytes where available, failures and retest results to the private report. Count only a hands-on run of the identified beta for independent acceptance.

## Optional private recording for Windows Terminal and WSL

Use a disposable test session in an existing WSL distribution with util-linux
script supporting separate input and output logs. From a clean checkout record
the output of git rev-parse HEAD, qemu-system-x86_64 --version and script --version
alongside the Windows Terminal version and WSL distribution.

    bash scripts/q1-terminal.sh --record-dx "/path/to/candidate.qcow2" "$EXPECTED_SHA256"

Type RECORD only for a test session. Every subsequent keystroke including
hidden input is captured. Keep credentials and personal clipboard data out
of the session. The launcher prints a private directory under the Linux home
directory. Preserve input.raw, output.raw and timing.log locally. Inspect
them before sharing. Repeat the test without recording to check for timing
differences introduced by the extra PTY.

Use od -An -tx1 -v on input.raw to inspect the host bytes. Look for
1b 5b 32 30 30 7e and 1b 5b 32 30 31 7e around each clipboard sample.
Compare with the guest preview and executed output in output.raw. For long
input use a harmless numbered echo payload and compare every byte of the
result. Stop on truncation. After cancelling a draft, run a foreground
sleep 30 and try Ctrl+C. Record whether it terminates early and whether the
next command works. A successful draft cancellation alone covers only the editor.
