# T6B toolchain reporting

Run `ryz status` after selecting a workflow and a build target. Native builds report the guest CPU, pcc and APE. Cross builds report the configured adapter. An optional rc command in `ryzcrossinfo` takes one argument, the selected target OS, and prints the toolchain description. Configure it alongside the matching `ryzcrosscc`. Its architecture, triple, compiler version and SDK information describes the adapter's configuration. Existing adapters without this command report unknown architecture and SDK.

The portable C qualification uses the fixture-scoped Zig adapter. Its description uses the same target triple as its compiler invocation. The Linux, Windows and macOS reference jobs check the digest of each exported executable and run it on its intended operating system. SDK descriptions identify the ABI used for this portable C project. GUI frameworks and platform-specific SDK APIs require separate qualification.
