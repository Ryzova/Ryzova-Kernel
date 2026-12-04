# AMD64 application and developer qualification

PR 193 tested checkout 10ba4090975164042baa47e8db3d7b23c141190f. All 33 triggered workflows passed. Merge commit 1825c09e1bc635481246fc63ece2154ed05e773e.

| Profile | Evidence and observed result |
|---|---|
| Windows AMD64 | Native/reference run 47284242478, artifact 15818545098. Pinned jq 1.8.1 valid input returned 0 and invalid input returned 5. The reference checks compare both stream digests for each case. U3 also ran the directory source through the Windows workflow with the native APE target. The linker identified the undeclared implementation of Q5MissingImport. |
| macOS AMD64 | Same run, artifact 15817778867, same jq cases. SQLite run 47284242340, artifact 15816798968 records x86_64 executable 035e09884838dcf79b5f5edc6ee4de6ece2f7553ba8ca4294922d4760599e92f. In-memory SELECT 6*7 returned 42 plus newline with empty stderr and exit zero. |
| Q5 integration | Run scripts/u1_jq.py through the phase3-native-build workflow. In a private namespace hide the native APE SDK headers, require a diagnostic naming stdio.h and execute the previous intact build. Run an installed ARM64 PE fixture, require the AMD64 machine diagnostic, then finish the S8 relaunch of the original pinned Linux package. Require standalone Q5_SDK_MACHINE_OK and S8_CASE_7 in the serial log. |

These profiles cover the recorded inputs, executable hashes, grants and launch configurations. Candidate-wide replay remains due at Q12.
