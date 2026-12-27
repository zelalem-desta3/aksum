# The AKSUM Programming Language
## A Source-Verified Book for the AKSUM Language

**Edition:** Working first edition, aligned to the AKSUM 3.0.1 repository baseline  
**Project:** AKSUM (ኣክሱም)  
**Canonical source extension:** `.ኣክ`  
**Compiler implementation:** Standalone C11 compiler  
**Primary repository:** https://github.com/zelalem-desta3/aksum

> This book is the user-facing guide to writing, compiling, testing, debugging, and distributing AKSUM programs. It is maintained with the compiler source. The repository's current release and executable behavior take precedence over an older paragraph in this book.

## Executable examples and verification

The book currently ships six complete .ኣክ programs under examples/:

- hello_geez — Ge'ez output through std/io.
- fibonacci_geez — function, condition, mutable bindings, and loop.
- string_utf8_geez — UTF-8 byte length versus character length.
- vector_geez — dynamic vector allocation, push, read, and free.
- return_geez — Ge'ez-keyword arithmetic and process return.
- return_english — English-keyword equivalent.

**Verified result:** GitHub Actions run [52181275276](https://github.com/zelalem-desta3/aksum/actions/runs/52181275276) completed successfully at commit 9c15b207828f4521c87aa59c6d9fb223da3d47df. That run built the actual C11 compiler, passed the compiler's own C test suite, then checked, built, executed all six book programs, and compared expected stdout for the four output-producing examples. The later commits in this editing pass changed book text/navigation, not those six source examples.

**Extended verification:** GitHub Actions run [52181649093](https://github.com/zelalem-desta3/aksum/actions/runs/52181649093) also passed at commit efa9c0f68db3b03a8d412c2493ce47e1cecb0be1. In addition to the compiler build, compiler tests, and all six book examples, it passed AddressSanitizer/UndefinedBehaviorSanitizer tests and the compiler/runtime reproducible-build check.

## Read the book

**Publication status:** This is an actively authored technical book, not yet the finished 150+ page edition. Chapters are being expanded from the compiler source and tests. Only examples in the automated fixture directory are eligible to be called executable-verified; a passing CI run is required for that claim. The current editorial target is at least 150 print pages, with the complete character/token reference, worked programs, compiler internals, standard-library guide, and project chapters. The repository also now contains an mdBook navigation file and a GitHub Pages deployment workflow; the website is not called live until the deployment job succeeds. GitHub's connected automation token cannot create the Pages site because repository administration permission is not granted. The repository owner must enable it once in Settings → Pages → Build and deployment → Source: GitHub Actions. After that, the workflow will deploy the generated site on book changes.

1. [Getting Started](01-getting-started.md) — install, verify, create a project, write, check, build, and run.
2. [The Language Guide](02-language-guide.md) — source files, Unicode, syntax, types, functions, control flow, data structures, modules, ownership, and examples.
3. [Compiler and Toolchain](03-compiler-and-toolchain.md) — compiler pipeline, native output, linking, targets, standard library, debugging, packages, and AKSUM OS.
4. [Exercises and Reference](04-exercises-and-reference.md) — test-driven learning, practical projects, troubleshooting, command reference, and release maintenance.
5. [Source Alphabet and Lexical Grammar](05-source-alphabet-and-lexical-grammar.md) — the compiler's actual Unicode scanner, complete 3.0.1 keyword inventory, Ge'ez punctuation, literals, operators, and token inspection.
6. [Bindings, Types, and Functions](06-bindings-types-and-functions.md) — declarations, type aliases, compound type syntax, references, pointers, function signatures, and AST structure from the C11 parser.
7. [Expressions and Control Flow](07-expressions-and-control-flow.md) — assignment targets, conditions, while/for/for-in, ranges, switch, break/continue, defer, and static assertions from the parser.
8. [Data Structures and Modules](08-data-structures-and-modules.md) — structures, fields, enums, traits, impl blocks, imports, module resolution, cycles, and a lexer/parser support boundary for union.
9. [Compiler Pipeline and Internals](09-compiler-pipeline-and-internals.md) — the actual source-to-AST-to-semantic-to-IR-to-backend path, check/build/run differences, verification, and debugging stages.
10. [The Standard Library](10-standard-library.md) — current 24-module inventory, I/O, UTF-8 strings, math, collections, binary data, JSON/CSV, networking, crypto, and platform boundaries.
11. [Memory, Borrowing, and Resource Lifetimes](11-memory-borrowing-and-resource-lifetimes.md) — moves, borrows, lifetime checks, raw pointers, unsafe blocks, Drop, and scope cleanup.
12. [ABI, C Interoperability, and Linking](12-abi-ffi-and-linking.md) — C-compatible layouts, exports, extern declarations, shared libraries, object files, archives, and freestanding ELF.
13. [Working Programs and Exercises](13-working-programs-and-exercises.md) — complete Ge'ez-first programs for output, Fibonacci, UTF-8 strings, vectors, and reproducible compiler checks.
14. [Command-Line and Development Workflow](14-command-line-and-development-workflow.md) — project setup, check/build/run, fmt, lint, token/AST dumps, target selection, debugging, profiling, and release workflow.
15. [Generics, Pattern Matching, and Closures](15-generics-patterns-and-closures.md) — type parameters, trait bounds, where clauses, lifetimes, enum patterns, match guards, and closure forms.
16. [Testing and Quality Assurance](16-testing-and-quality-assurance.md) — lexer/parser/semantic/backend tests, sanitizers, reproducible builds, Unicode regression tests, and release gates.
17. [Networking and HTTP Services](17-networking-and-http.md) — TCP/IPv4/IPv6, sockets, HTTP routing, event loops, TLS, and Linux platform boundaries.
18. [Concurrency and Async Work](18-concurrency-and-async.md) — threads, atomics, futex locks, channels, wait groups, thread pools, cancellation, and epoll.

## What AKSUM is

AKSUM is an independent compiled programming language and software-development ecosystem designed around Ge'ez-first and bilingual Ge'ez/English source code. Its documented ecosystem includes a standalone C11 compiler, a native toolchain, a standard library, package and project workflows, developer tools, a browser workbench, and AKSUM OS.

AKSUM is not a C syntax skin and is not dependent on a browser workbench to compile native programs. The C11 implementation is the standalone compiler implementation; AKSUM source programs use the AKSUM language and the `.ኣክ` extension.

## Documentation accuracy policy

This repository has contained documents from multiple AKSUM generations. Some older files identify themselves as AKSUM 2.1 while the top-level README and compiler identify AKSUM 3.0.1. Therefore:

- This first edition is written against the 3.0.1 repository baseline and the source/documentation inspected for that baseline.
- The canonical source extension in current examples is `.ኣክ`. Legacy extensions such as `.ak`, `.aks`, `.aksum`, and `.አክ` may be accepted by parts of the toolchain for compatibility; use `.ኣክ` in new projects.
- A feature is not considered supported merely because it appears in an old specification, a planned roadmap, or an experimental backend description.
- Target names, backend maturity, platform limitations, standard-library inventory, and command flags must be checked against the current compiler and release tests before each book release.
- Examples should be compiled and run with the release compiler before they are marked verified. Where an example is illustrative but has not been executed, it must be labelled accordingly.
- The compiler's actual diagnostic output is authoritative for exact error wording.

## Release and compatibility

The first edition records the repository's AKSUM 3.0.1 baseline. On every compiler release:

1. Update the edition and tested compiler version.
2. Run the compiler unit, sanitizer, conformance, standard-library, application, and CI tests.
3. Compile and execute every book example.
4. Reconcile the command reference with the actual CLI help and implementation.
5. Update the supported-target and platform matrix from release evidence.
6. Record breaking changes and migration instructions.
7. Publish the updated book with the same release tag as the compiler.

See [Exercises and Reference](04-exercises-and-reference.md#maintaining-this-book-with-every-release) for the maintenance checklist.

## Project links

- Source repository: https://github.com/zelalem-desta3/aksum
- Main project README: https://github.com/zelalem-desta3/aksum/blob/main/README.md
- Compiler source: https://github.com/zelalem-desta3/aksum/tree/main/c-compiler
- Existing language specification: https://github.com/zelalem-desta3/aksum/blob/main/docs/LANGUAGE_SPEC.md
- Existing type-system specification: https://github.com/zelalem-desta3/aksum/blob/main/docs/TYPE_SYSTEM.md
- Existing CLI reference: https://github.com/zelalem-desta3/aksum/blob/main/docs/CLI_REFERENCE.md

---

**AKSUM — ኣክሱም**  
*Write in your language. Compile with your own toolchain. Build for the machine.*
