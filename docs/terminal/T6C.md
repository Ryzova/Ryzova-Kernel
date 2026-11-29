# Testing and debugging projects

Run `ryz test` from the project directory. It sources the project's `./test.rc` in a child rc context with the current workflow and target. The script can invoke `ryz build` or `ryz run`. Its final rc status is the suite result. Use `|| exit $status` on intermediate checks that must stop the suite. Running project tests executes project-supplied code with the caller's permissions.

For native projects, select `ryz env native`, build with `ryz build`, then use `ryz debug` to open the native application in Acid. For Windows, Linux and Macintosh targets, `ryz debug` reports that interactive debugging is unavailable. Use `ryz run` to execute the built application and receive its Compact runtime diagnostics.
