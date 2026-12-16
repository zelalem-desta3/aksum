# AKSUM 2.1 Native Profiler (`aksum prof`)

`c-compiler/src/debugger.c` (`prof_cmd`) implements a native statistical PC-sampling + `getrusage` profiler on `x86_64-linux`.

## CLI Usage
```sh
aksum prof <executable|file.ኣክ> [--freq <hz>] [--out <file.prof>] [-- <args...>]
aksum prof --freq 200 --out out.prof <executable|file.ኣክ> -- <args...>
```
- Flags (`--freq`, `--out` / `-o`) may appear either before or after `<executable|file.ኣክ>` prior to `--`.
- Frequency is clamped to `50..10000` Hz (default `1000` Hz).
- Source inputs (`.ኣክ`, `.ak`, `.aks`, `.aksum`, `.አክ`) are automatically compiled at `-O2` into a temporary directory, profiled, and cleaned up afterward.

## Measurement Mechanism
1. Spawns target via `fork()` + `ptrace(PTRACE_TRACEME)` + `execv()`, forwarding `-- <args...>`.
2. Samples instruction pointer (`RIP`) periodically using `nanosleep()` + `SIGSTOP` + `PTRACE_GETREGS`, attributing addresses against `.symtab` function ranges `[st_value, st_value + st_size)`.
3. Captures monotonic wall time (`CLOCK_MONOTONIC`), CPU `user` + `sys` time, peak RSS (`ru_maxrss` KB), and minor page faults (`ru_minflt`) via `getrusage(RUSAGE_CHILDREN)`.
4. Prints sorted per-function sample histograms (`%Time`, `Samples`, `Function`) to stdout or `--out`.
