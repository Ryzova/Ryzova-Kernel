<!-- SPDX-License-Identifier: GPL-3.0-only -->
# H4 driver packages and capability registry

H4 installs a small data record selecting one of the trusted [H3](../h3/README.md)
HID decoders. It automatically finds the most specific installed candidate
for each observed interface. Installing and scanning start no workers.
Only the paired test command with both current approvals requests a session.
The registry is private to this experiment. The terminal, system package
manager, kernel, driver registry and production input service are unchanged.

## Try a package

In a trusted, disposable Ryzova AMD64 checkout use the native toolchain.
Start with an empty working directory for registry state. The h2 source
directory in a fresh checkout meets this condition.

```sh
cd examples/driver-sandbox/h2
mk h4pkg
./h4pkg init
./h4pkg inspect ../h4/packages/motion.rzdrv
./h4pkg install ../h4/packages/motion.rzdrv motion.1.pointer.any
./h4pkg match pointer 0627-0001
./h4pkg list
./h4pkg remove motion.1.pointer.any
```

Review the capability and approval token from inspect before installing.
The token identifies the package name, version, profile and match selector.
It is a public confirmation string, not a secret or a publisher signature.
The versioned format fixes every other field. Each command reopens the
registry. The match command uses a caller-supplied HID identity and never
opens a USB endpoint.

## Package format

This is the complete [motion.rzdrv](packages/motion.rzdrv) package.

```text
rzdrv 1
sdk 1
name motion
version 1
profile pointer
match any
capability pointer-events
```

Use these seven ordered ASCII lines and one final LF. The parser rejects
extra fields, embedded NULs, CRLF, trailing whitespace and inputs over
256 bytes. Names begin with a lowercase letter, use lowercase letters,
digits or hyphens and have at most 20 characters. Versions are decimal
1 through 65535 without leading zeroes. The match field accepts either
`any` or an exact lowercase hex VID-PID such as `0627-0001`.

| Profile | Required capability | Boot interface | Returned fields |
| --- | --- | --- | --- |
| keyboard | key-counts | USB 03/01/01 | Key and modifier counts |
| pointer | pointer-events | USB 03/01/02 | Buttons and relative axes |

The registry accepts at most eight packages. Names and profile-selector
pairs must be unique. Matching filters by bus and interface first, then
uses the existing M0 matcher to prefer an exact ID over a class-wide
entry. A keyboard and pointer can share the same VID-PID. The QEMU broker
also checks the endpoint shape with H3. A stale approval fails when the
winning candidate changes. To replace a package, explicitly remove its
current token, inspect the new record and approve the new installation.

## Dedicated QEMU exercise

From the host checkout run the following with the prerequisites in
[H2](../h2/README.md). The output directory must be new.

```sh
sh examples/driver-sandbox/h4/run.sh
ASAN_OPTIONS=detect_leaks=0 SANITIZE=1 sh examples/driver-sandbox/h4/run.sh
curl -fL https://build.9front.org/release/9front-11952.amd64.qcow2.gz -o 9front.qcow2.gz
python3 examples/driver-sandbox/h2/qemu_guest.py --h4 9front.qcow2.gz /tmp/h4-evidence
```

The Linux tests use a temporary directory per case. The second run disables
leak detection. The guest runner checks the image digest, builds pc64, and
includes all H2 and H3 guest tests. It verifies refusal on normal boot.
In the separate emulated USB guest it runs `mk h4pkg h4usb`, initializes
the registry and checks empty discovery, wrong approvals, missing profiles,
duplicate and malformed records, class fallback and exact selection. With
all three example packages installed the two H4 USB commands are

```sh
./h4usb scan
./h4usb pair keys.1.keyboard.any qmouse.1.pointer.0627-0001
```

The runner generates a Shift press, release and relative movement through
QEMU. It checks the returned counts and axes, removes the exact package,
rejects its stale approval, simulates a partial installation and checks
both endpoints are idle. No real keyboard data is required. Do not run
the USB experiment on physical machines or with host USB passthrough.

## Storage and trust boundary

- The trusted current directory contains a private owner-only
  `h4-registry` directory. Installed files are revalidated against their
  filenames, contents, owner and mode. Every operation takes a nonblocking
  exclusive lock. The USB broker retains it until the H3 session closes.
  Linux uses a directory flock and native Ryzova uses an exclusive,
  remove-on-close lock file.
- Installation validates one bounded read, writes those bytes to a new
  staging file and publishes by same-directory rename. Failures do not
  replace existing entries. An unexpected file or leftover stage prevents
  normal use. Inspect the lab directory and restore it from reviewed
  packages before retrying. No crash durability guarantee is made.
- Only trusted users and filesystems are in scope. The registry owner can
  rewrite approvals. This experiment has no signature service, executable
  plug-in loader, production auto-binding, DMA or physical qualification.
  Both supported decoders are built into the existing trusted worker. The
  H2 and H3 test commands remain independent of this opt-in registry.
  Production integration needs Core review.

All H4 work, including the three example package data records, is original
AI-assisted Ryzova work under GPL-3.0-only. Review covers parser limits,
class selection, approval checks, registry consistency and worker lifecycle.
