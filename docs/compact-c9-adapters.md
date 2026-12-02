# Explicit Compact adapters

An administrator installs a trusted rc handler named `ext-NAME` under
`/rc/lib/ryz-adapters` in the launcher's namespace. Invoke it as
`ryz app drive ext-NAME FILE [ARGS...]`. The handler receives the image
path and the remaining arguments individually. Its stdout, stderr and rc
exit status propagate to the caller. Built-in resource grant flags are
rejected for extension targets. Auto detection only selects built-in formats.

The handler runs with the launcher's native privileges. Keep the registry
and handler sources under administrator control. A handler must validate
its input and implement any isolation required by its format.

The independently stored example in `tests/fixtures/ext-sum` interprets
a data file beginning with RZSUM1 followed by one to 100 decimal operands.
Each operand has one to three digits. The handler sums them and prints the
result. The native qualification binds a directory containing this handler
over the registry, checks a sum and a rejected file, then unmounts the
directory and retries a valid file to verify deregistration.
