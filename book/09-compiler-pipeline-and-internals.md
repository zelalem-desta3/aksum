# Chapter 9 — Inside the AKSUM C11 Compiler

This chapter follows the 3.0.1 C11 compiler through its real implementation. It is not a generic compiler diagram pasted into an AKSUM manual. The stages below are based on the call sequence in c-compiler/src/main.c and the frontend, IR, optimizer, verifier, backend, and linker modules.

A compiler can reject a program at several different stages. Knowing which stage failed prevents wasted debugging. A lexer error is not a type error. A type-check success is not proof that the IR is valid. A successful code-generation step is not proof that the resulting executable behaves correctly.

## 9.1 The command-line program is the orchestrator

The compiler's main C11 entry point defines the version string and command usage. It parses command-line arguments into a CompileFlags structure, selects a target architecture and backend, then calls command-specific routines.

The source advertises commands including:

- new and init for project creation.
- build and run for compilation and execution.
- check for frontend and semantic validation.
- fmt and lint for source maintenance.
- test for test discovery/execution.
- target for target information.
- link and ar for native linking and archives.
- doc for documentation generation.
- debug, dap, prof, and lsp for developer tools.
- doctor, setup, update, and uninstall for installation/environment tasks.
- os for AKSUM OS workflows.

Do not treat the command list as a guarantee that every subcommand is equally mature on every platform. The implementation, target checks, release tests, and current CLI help are the evidence for a particular release.

## 9.2 Stage 1: load source bytes

The source loader reads the input file into an AksumSource object. The source object preserves the bytes and their length. UTF-8 validation occurs before normal tokenization.

The file extension is used by the CLI to recognize source files. The implementation accepts .ኣክ, .ak, .aks, .aksum, and .አክ. The official examples in this book use .ኣክ.

## 9.3 Stage 2: validate and tokenize UTF-8

The lexer validates the complete source buffer using the strict UTF-8 decoder, normalizes the accepted buffer through the compiler's normalization routine, and emits tokens.

The scanner tracks line, column, byte position, and token lexeme. The token stream contains an explicit EOF token. If the user asks for --dump-tokens, the CLI prints token locations, token category names, and lexemes.

A token dump is a frontend diagnostic tool. It is not a complete compilation result.

## 9.4 Stage 3: resolve and load modules

Before semantic analysis, compile_frontend_to_ir configures the module search paths and calls module_load_program. That loader recursively resolves imports, parses imported files, detects active import cycles, avoids reloading an already-loaded canonical path, and merges declarations into a combined program AST.

This means a source file with imports is not compiled as an isolated token stream. The frontend works with the program assembled from the entry file and its dependency graph.

## 9.5 Stage 4: parse tokens into an abstract syntax tree

The parser transforms tokens into AST nodes. The AST separates declarations, statements, and expressions into typed node kinds. Examples include AST_FUNCTION, AST_VAR_DECL, AST_ASSIGN, AST_IF, AST_WHILE, AST_FOR, AST_SWITCH, AST_CALL, AST_BINARY_OP, AST_INTEGER, AST_STRING, and AST_STRUCT_DECL.

The AST preserves source locations so that later diagnostics can refer back to the original program.

The --dump-ast option asks the CLI to print this representation. Use it when tokenization looks correct but the compiler appears to group expressions or declarations unexpectedly.

## 9.6 Stage 5: semantic analysis

The compiler creates a SemanticContext and SemanticOpts, then calls semantic_analyze_with_opts. The options include freestanding, no-standard-library, and bare-metal state derived from the target and build flags.

Semantic analysis checks the program beyond grammar. Depending on the construct, it resolves names, tracks declarations and scopes, checks types, validates function calls and returns, checks mutability and references, and enforces target-sensitive rules.

The key distinction:

- A parser success means the source can be represented by the grammar.
- A semantic success means the analyzed program passes the checks implemented for that construct.
- Neither result proves that backend code generation or runtime execution will succeed.

If the command is aksum check, compile_frontend_to_ir is called with no output IR pointer. The function still loads modules, parses the program, and runs semantic analysis. It then frees the semantic context and AST and returns. Therefore, check is a frontend/semantic gate; it does not perform IR lowering, optimization, IR verification, code generation, linking, or execution.

## 9.7 Stage 6: lower the AST into intermediate representation

For a build path, the frontend calls ir_lower with the AST and SemanticContext. The lowerer creates an IRModule containing functions, globals, instructions, and basic blocks.

The IR is a compiler-internal representation. It removes much of the surface syntax while preserving the operations and control flow needed by the backend.

The IR implementation creates basic blocks and control-flow edges. A block can have predecessor and successor blocks. Branch and jump instructions add edges; return instructions terminate a block. This structure makes control flow explicit for optimization and validation.

The lowerer also handles program-level data such as globals and static initializers. The implementation contains separate passes for registering global data and serializing constant initializers/relocations for static data.

## 9.8 Stage 7: optimize the IR

The compiler reads the requested optimization level and size-optimization setting from CompileFlags. When optimization is enabled, or when the LLVM backend requires SSA form to be retained, it calls ir_optimize_ssa.

The CLI documents levels O0, O1, O2, O3, Os, and Oz. The default in the compile frontend is level 2 when no flags object overrides it.

Optimization is not a substitute for correctness. A program should first pass the compiler's semantic and IR validation. For debugging, use a low optimization level where supported; for release builds, measure representative workloads rather than assuming a higher level always produces a faster executable.

## 9.9 Stage 8: verify the IR

After lowering and optional optimization, compile_frontend_to_ir calls ir_verify. If verification fails, the compiler frees the intermediate module and reports failure before backend compilation.

This is a critical compiler invariant. The verifier checks the internal representation rather than the original source grammar. Its job is to catch malformed IR structures before a backend interprets them as instructions.

When a source file passes aksum check but fails during build, the failure may be in lowering, optimization, IR verification, or backend work. Record the exact compiler version and use the compiler's diagnostics rather than assuming the original source is syntactically invalid.

## 9.10 Stage 9: select a backend and target

The build/run orchestrator constructs a backend compile request containing:

- The IR module.
- The selected target architecture.
- The backend kind (native or LLVM).
- The output path.
- LLVM/assembly emission flags.
- Whether the output will be executed immediately.
- Optimization level.
- Additional build/link options.

It then calls the backend dispatcher. The dispatcher selects a concrete code-generation path based on the requested target and backend.

The compiler source advertises targets such as x86_64 Linux, x86_64 Windows GNU, x86_64 none-ELF, x86_64 AKSUM OS, AArch64 Linux, wasm32-wasi, and wasm32. The ability to parse a target name is not proof that every language feature is implemented or tested on that target. Consult release tests and the current target information.

## 9.11 Native code, object files, and linking

The repository contains independent native code-generation and ELF/object/linker components. The C11 Makefile compiles modules for x86-64 code generation, ELF64 writing, relocatable objects, linking, runtime support, PE64 output, AArch64, and WebAssembly.

The build orchestrator can also compile additional AKSUM source files to temporary object files, assemble .s/.S inputs, and pass object/archive inputs to the backend build options.

The exact output depends on the flags and target. The CLI usage documents output selection for object files, ELF executables, shared libraries, static archives, LLVM IR, and assembly. Inspect the actual artifact with platform tools; a filename suffix is not proof of its internal file format.

## 9.12 Build versus run

The build and run commands share the same compile orchestration path. The run path creates a temporary directory and temporary executable path, asks the backend to build with run_after_build enabled, then executes the result and cleans up temporary artifacts.

The practical distinction is:

- build produces a persistent output artifact (or the selected intermediate form).
- run compiles to a temporary executable and launches it.
- check validates the frontend and semantics without lowering to IR.

For a beginner, the safest progression is:

~~~sh
aksum version
aksum check hello.ኣክ
aksum build hello.ኣክ -o hello
./hello
aksum run hello.ኣክ
~~~

On Windows, use the executable name and shell conventions appropriate to the installed compiler. Do not copy a Linux invocation unchanged into PowerShell.

## 9.13 How to isolate a compiler failure

Use the following diagnostic ladder:

| Observation | Likely stage to inspect | Useful action |
|---|---|---|
| Invalid UTF-8 or unknown symbol | UTF-8 validation / lexer | Check encoding and --dump-tokens |
| Expected token or malformed construct | Parser | Check token order and --dump-ast |
| Unknown name or incompatible type | Semantic analysis | Check declarations, scope, and types |
| Check succeeds but build fails | IR lowering, optimization, IR verifier, backend | Reproduce with exact build flags and target |
| Object/executable cannot be produced | Backend, object writer, linker | Inspect diagnostics and output mode |
| Executable builds but behaves incorrectly | Runtime or generated code | Reduce program and test output/exit status |
| Only one target fails | Target-specific backend/runtime | Record host, target triple, and artifact format |

A useful bug report includes the exact source, compiler version, host OS/architecture, target, command, complete output, expected result, and actual result. Remove private keys, credentials, and confidential source before publishing a report.

## 9.14 Reproducible source-to-binary records

For serious systems work, retain a small record for each release build:

- Git commit of the AKSUM compiler.
- Compiler version string.
- Source file hashes.
- Build command and target triple.
- Optimization/profile flags.
- Build host and operating-system version.
- Test suite result.
- Output artifact hash.
- Runtime test result and exit status.

The repository Makefile includes a reproducibility check that builds the native compiler twice in separate temporary directories and compares the resulting compiler and runtime-library hashes. This tests reproducibility of those build outputs under that procedure; it does not prove every AKSUM application build is bit-for-bit reproducible.

### Implementation files for this chapter

- c-compiler/src/main.c — CLI, frontend orchestration, check/build/run behavior.
- c-compiler/src/source.c — source loading.
- c-compiler/src/utf8.c and lexer.c — UTF-8 and tokenization.
- c-compiler/src/module.c — import resolution and AST aggregation.
- c-compiler/src/parser.c and ast.c — AST construction and representation.
- c-compiler/src/semantic.c — semantic analysis.
- c-compiler/src/ir.c, ir_opt.c, and ir_verify.c — lowering, optimization, and verification.
- c-compiler/src/codegen_*.c — target code generation.
- c-compiler/src/elf64.c, elf_obj.c, and linker.c — native object/executable machinery.
- c-compiler/Makefile — actual source list, build targets, tests, sanitizer tests, and reproducibility check.
