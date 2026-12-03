# Integrated terminal services and recovery storage

## Local resources and services (S4, S5)

From one login run `ryz service start managed-ramfs`. A second login under the same Plan 9 identity can run `ryz service status managed-ramfs` and `ryz resource mount local DIRECTORY` on an existing directory. The server has its own process and note group. Its posted channels have owner-only access and close when the server exits. `ryz service stop managed-ramfs` stops that generation and waits up to two seconds for its endpoint to disappear. After a crash, unmount a stale client mount, start a new generation once and remount. Restart gives fresh volatile storage. The older session-scoped T7 ramfs commands retain their existing behavior.

## Authenticated remote resources (S4, S6)

An operator provisions `/adm/ryz/peers/PROFILE/` with an address, host, trust file and public client certificate. The address and host are single-line settings. The trust file carries the pinned server thumbprint. The private client key belongs in factotum. The operator controls the profiles and the namespace used to access them. `ryz resource mount peer PROFILE DIRECTORY` uses native tlsclient to reach the registered TLS ingress. The CI profile exercises a pinned client and server over TLS 1.2 and a separate authenticated TLS 1.3 hop to the read-only 9P export. A guest identity is authenticated at the ingress. The peer authenticates its gateway. The ingress enforces a session limit and a per-session frame limit. Operator-side revocation shuts down live guest sessions and rejects subsequent admissions. Link loss requires an explicit remount. No cloud backend is part of this profile.

## Local control protocol and application execution (S7, S8)

`ryz control start` posts an owner-only local 9P service under `/srv/ryz-control-USER`. A client mounts the endpoint, opens `rpc` read/write, writes one ASCII request at offset zero and reads the reply from offset zero on that fid. Mounting and authorization use the local Plan 9 identity. The server and cooperating clients run under the same trusted account. A new fid can look up a running request after the submitting client disconnects.

| Request | Reply or effect |
|---|---|
| `v1 launch ID PACKAGE_PIN GRANT [HEX_ARG ...]` | Starts a verified S3 package through the existing automatic Compact launcher. Grants are `none`, `dir` for a read-only package directory, or `file` for its declared file named `message`. Existing launcher restrictions apply per target. |
| `v1 status ID` | Returns version, ID, lifecycle state and a suggested action. |
| `v1 output ID` | Returns up to 4096 application stdout bytes. |
| `v1 cancel ID` | Requests termination of a running launch group. The worker waits for the launcher before reporting the terminal state. |
| `v1 probe ID service` or `v1 probe ID mount` | Checks the managed service or attempts a local mount in a disposable namespace. |

The terminal client accepts these same fields after `ryz control request`. IDs are increasing positive decimals of up to nine digits per server lifetime. A repeat of the identical admitted request returns its recorded status. Reusing the ID for a different operation fails. Each argument is lowercase hex, or a single hyphen for the empty argument. A request allows eight arguments, at most 127 decoded bytes per argument, and fewer than 768 bytes in total. NUL, tabs, embedded line breaks, malformed encodings and unknown operations are rejected. The worker passes decoded arguments directly as argv. A supported workload that writes more than 65536 bytes is stopped. Terminal output is available only to clients authorized to use the local endpoint.

## Diagnostics (S9)

The server keeps sixteen job or probe slots. A slot in use by a running job cannot be replaced. Query its ID to distinguish a failed launch, unavailable service, unavailable mount or cancelled job and retrieve a fixed recovery action. Run a fresh probe after correcting the fault. Status replies contain no user arguments, payloads, credentials, raw command strings or application output. The separate output operation explicitly retrieves application stdout. Service restart begins a new request-ID lifetime.

## Protected recovery storage (S10)

An operator provisions a dedicated owner-only `/adm/ryz/vault` directory, mode 0700, and the trusted RSA certificate in `signer.der` through an independent administrative channel. Run ordinary workloads under a distinct unprivileged identity. A process with the operator's own authority can change its store and trust policy. Namespace separation alone does not establish a separate identity.

A snapshot uses the bounded S3 manifest format. Its first item is named `system`; further entries are explicit system components. Supply the detached binary RSA signature in `manifest.sig`. The signed message consists of the ASCII line `ryzova-system-snapshot-v1`, a newline, the lowercase SHA-256 of the exact manifest bytes, and a final newline. The signing input is hashed with SHA-256. Keep the signing private key outside the system being recovered.

`ryz vault accept DIRECTORY SHA256` verifies the signature, hashes every declared component during staging and publishes a complete generation by rename. `ryz vault check SHA256` revalidates the stored signature and component bytes. An interrupted update leaves the previous verified generation addressable by its pin. The guest qualification uses the actual source-built kernel and a terminal component, verifies a separate user-data canary and checks write denial under the native `none` principal. Keep user data outside the system-input manifest. Independent recovery boot, restoring the root filesystem and rollback authorization belong to S11.
