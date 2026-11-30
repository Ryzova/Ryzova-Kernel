# Compact C3 lifecycle
The AMD64 source-build job tests each native interpreter at the exec boundary. A bounded Plan 9 probe stops its own child on exec, verifies the executable identity through /proc, cancels it and reaps its nonempty wait status. In the same boot the guest then launches a pristine CLI through app drive in the background, waits and verifies byte-exact spaced and empty arguments. The existing jq cases check normal exit and guest exit 5 on all three targets; Windows jq uses its workload-specific API grants.

This qualifies cancellation of the native process at launch. Foreign signal handlers, process-tree cancellation and interrupted writes during active guest execution are separate behaviors.
