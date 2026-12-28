# wish

A Unix shell written from scratch in C. It uses POSIX process-management syscalls (`fork`, `execvp`, `pipe`, `dup2`, `waitpid`, `setpgid`, `tcsetpgrp`) and implements a deliberately small command language, not the full POSIX shell grammar.

I built it to understand how a shell sits on top of the operating system, and as the basis for a planned measurement study of what each interactive shell feature costs (see [Research direction](#research-direction)).

## Features

- **Command execution:** runs any program found on `$PATH` via `fork` + `execvp` + `waitpid`
- **Built-ins:** `cd`, `pwd`, `exit`, `jobs`, `fg`, `bg`, `history`, `export`
- **I/O redirection:** `>`, `>>`, `<`
- **Pipelines:** multi-stage pipes, e.g. `ls | grep main | wc -l`
- **Job control:** background jobs with `&`, Ctrl+C and Ctrl+Z handling, `fg` / `bg`, a job table, one process group per pipeline
- **Variables:** `export NAME=value`, `$VAR` expansion, `$?` for the last exit status
- **Script mode:** `./wish script.sh` runs commands from a file, without prompts

## Build and run

Requires a C compiler (tested with Clang on macOS).

```bash
gcc -Wall -Wextra -g main.c -o wish
./wish              # interactive
./wish script.sh    # run a script
```

## Examples

```
wish> ls -la > files.txt
wish> cat < files.txt | sort | wc -l
wish> sleep 30 &
[1] 12345
wish> jobs
[1] 12345 Running    sleep 30
wish> sleep 60
^Z
[2]+  Stopped    sleep 60
wish> bg
wish> fg 2
wish> export GREETING=hello
wish> echo $GREETING
hello
```

## How it works

Each loop iteration:

1. Reads a line from `stdin` or the script file.
2. Strips a trailing `&` (background) and saves a copy of the line for the job table.
3. Splits the line on `|` into pipeline stages, then tokenizes each stage and extracts redirections.
4. Runs a built-in directly if the line is a single built-in command.
5. Otherwise creates the pipes, forks one child per stage into a shared process group, and wires each child's stdin and stdout with `dup2`.
6. Waits for foreground jobs (handing them the terminal) or records background jobs in the job table.

A few design points worth noting:

- **Built-ins run in the shell's own process.** A child cannot change its parent's working directory or environment, so `cd` and `export` must be built-ins.
- **Pipe hygiene.** A reader only sees EOF when every write end is closed, so each child and the parent close every pipe fd they do not need.
- **Process groups and the terminal.** Each pipeline runs in its own process group, and `tcsetpgrp` gives the foreground group the terminal, so Ctrl+C and Ctrl+Z reach the job instead of the shell.
- **Signal dispositions.** The shell ignores `SIGINT`, `SIGTSTP`, `SIGTTOU` and `SIGTTIN`. Because `SIG_IGN` and the signal mask both survive `exec`, each child restores default handling before running its program.
- **`SIGCHLD` handling.** A handler reaps finished children with `waitpid(-1, WNOHANG)`. `SIGCHLD` is blocked between forking and waiting so the handler cannot reap a foreground child before the shell does.

## Limitations

These are scoping decisions, not oversights:

- No quote handling, so `echo "a b"` splits into two arguments
- No `;` command sequencing, `&&`, `||`, or scripting constructs (`if`, `for`, functions)
- Built-ins work only as a single command, not inside a pipeline, and only `pwd` supports output redirection
- `exit` ignores its argument
- Variable expansion works on whole tokens only (`$HOME` expands, `$HOME/bin` does not)
- History is in memory only, with no up-arrow recall
- Ctrl+Z on a multi-stage pipeline records only the last stage's pid in the job table

## Development history

The project was built in phases, each tagged so any stage can be checked out and built on its own:

| Tag | Adds |
|---|---|
| `phase1-core-exec` | read loop, tokenizer, fork/exec/wait, `cd` / `pwd` / `exit` |
| `phase2-redirection` | `>`, `>>`, `<`, including for built-ins |
| `phase3-pipes` | multi-stage pipelines |
| `phase4-jobcontrol` | `&`, job table, process groups, Ctrl+C / Ctrl+Z, `fg` / `bg` |

```bash
git checkout phase3-pipes
gcc -Wall -Wextra -g main.c -o wish
```

## Research direction

I plan to measure what each interactive feature costs by benchmarking the tagged builds above (for example with [`hyperfine`](https://github.com/sharkdp/hyperfine)) on a fixed set of operations, and explaining differences with syscall traces. This is preliminary, and the methodology is still being worked out.

## Author

Jinil Desai
