# T4 command language

Source `. /rc/lib/ryz-env`, run `ryz start`, select a workflow with `ryz env windows`, then enter `ryz shell`. Type one command per line. Type `exit` to return to rc. Use `ryz stop` to restore the original session. The same parser handles `ryz cmd LINE` and `ryz script FILE`. Quote LINE for the surrounding rc shell.

| Operation | Windows workflow | Linux and Macintosh workflows |
| --- | --- | --- |
| Read, list, copy | type, dir, copy | cat, ls, cp |
| Change or create directory | cd, mkdir | cd, mkdir |
| Print words | echo | echo |
| Working directory | ryz status | pwd |
| Assign a variable | set NAME=value | export NAME=value |
| Expand a variable | %NAME% | $NAME |

Use relative paths and quote spaces. Windows paths accept backslashes. Variables use a separate prefix in the guest environment. Redirections support input, overwrite and append. Pipes connect native commands. Files and directories use the caller's Plan 9 namespace and permissions. Scripts run in a child rc context and stop on a failing command. The interactive reader continues after errors.

For example, enter the following lines inside `ryz shell`:

```
ryz env windows
set NAME=example
echo %NAME% >result.txt
ryz env trans macintosh windows
cat <result.txt | cat >copy.txt
ryz status
exit
```

The workflow controls command syntax. The target controls build and runtime selection. This bounded language omits full Bash, Zsh and CMD scripting, wildcard expansion, drive-letter mapping and foreign permission models. Native rc remains available outside the translated reader.
