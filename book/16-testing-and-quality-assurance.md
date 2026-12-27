# Chapter 16 — Testing the Language and the Compiler

A compiler is infrastructure. A syntax change can affect every source file that uses a token, grammar rule, type, or backend feature. A serious AKSUM project therefore needs tests at several layers, not just a handful of programs that print expected output.

The repository's C11 Makefile provides a native compiler test suite, an AddressSanitizer/UndefinedBehaviorSanitizer test build, and a reproducibility check. The book adds a separate executable-example suite for the language manual.

## 16.1 Four distinct test layers

### Lexer tests

Lexer tests answer questions such as:

- Does a UTF-8 sequence decode correctly?
- Does a Ge'ez keyword map to the intended token?
- Is Ethiopic wordspace skipped?
- Does a malformed byte sequence fail?
- Does a multi-character operator win over its single-character prefix?
- Are source line and column positions correct?

A lexer test should assert the token type, lexeme, and source location. Testing only whether the source file is rejected or accepted is not enough to catch a token-classification regression.

### Parser tests

Parser tests answer whether a token sequence becomes the intended AST shape. Important cases include:

- Operator precedence and associativity.
- Nested blocks and else-if chains.
- Function declarations and return types.
- Tuple and array type syntax.
- Match patterns and guards.
- Generic parameters and where clauses.
- Import declarations and contextual keywords.
- Invalid assignment targets and unterminated constructs.

For a parser test, assert the node kind and the relevant child structure. A parser can accept a source file but construct an AST different from the one the author intended.

### Semantic tests

Semantic tests cover rules that are not purely grammatical:

- Name lookup and scope.
- Type compatibility and inference.
- Immutable/mutable assignment.
- Function argument and return checking.
- Borrow conflicts and move-after-use.
- Lifetime escape.
- Unsafe pointer operations.
- Trait and generic constraints.
- ABI restrictions.

A good semantic suite includes both positive and negative cases. A test that only proves valid programs pass does not prove invalid programs are rejected.

### Backend and integration tests

Backend tests must inspect actual output artifacts or execute generated programs. They cover code generation, calling conventions, relocations, object files, linking, runtime support, and target-specific behavior.

The repository's C test suite includes end-to-end cases for native executables, C interoperability, object files, archives, shared libraries, and freestanding ELF output. These tests are stronger than parsing tests because they exercise multiple compiler stages.

## 16.2 The C compiler test binary

The c-compiler Makefile compiles tests/test_compiler.c with the same library object files used by the compiler. The test binary links the AKSUM runtime library and libm.

Build and run it:

~~~sh
make -C c-compiler test
~~~

The Makefile uses C11, -Wall, -Wextra, and -Werror. A warning is therefore a build failure in the normal compiler build. This is a useful quality policy for a C compiler codebase: warnings should be fixed rather than accumulated.

The compiler test binary is not the same as aksum test. The former tests the C implementation of the compiler; the latter is the source-level test command advertised by the AKSUM CLI.

## 16.3 AddressSanitizer and UndefinedBehaviorSanitizer

The Makefile defines a sanitizer build with:

- AddressSanitizer.
- UndefinedBehaviorSanitizer.
- Debug information.
- Frame pointers retained for diagnostics.
- A separate sanitized object directory and test executable.

Run:

~~~sh
make -C c-compiler test-san
~~~

AddressSanitizer can detect many out-of-bounds accesses, use-after-free errors, and invalid memory operations during the test run. UndefinedBehaviorSanitizer can detect selected classes of undefined C behavior.

Sanitizers do not prove memory safety. They only detect defects reached by the tests under the instrumented build. Keep positive and negative tests, and use fuzzing or additional analysis for complex parser and memory-management code.

## 16.4 Reproducible compiler builds

The Makefile includes repro-check. It creates two temporary build directories, builds the compiler and runtime library independently in each, hashes both pairs of outputs, and compares the hashes.

Run:

~~~sh
make -C c-compiler repro-check
~~~

The build uses file-prefix mapping so that source paths embedded by the compiler do not depend on the absolute checkout directory. The archive flags are selected for deterministic archive creation.

A passing reproducibility check means the two outputs created by that exact procedure have identical hashes. It does not prove that builds on every operating system, compiler version, or dependency set will produce the same bytes.

## 16.5 The book example suite

The book has a dedicated test harness at book/verify-examples.sh. It is intentionally separate from the C test binary.

For each .ኣክ source file, the script:

1. Runs aksum check.
2. Builds a native executable.
3. Executes it.
4. Captures standard output.
5. Compares output with a sibling .out file when one exists.

Run it with:

~~~sh
make -C c-compiler
bash book/verify-examples.sh
~~~

This harness prevents a common documentation failure: source code that looks correct in a printed manual but no longer compiles after a compiler change.

## 16.6 Continuous integration

The book workflow in .github/workflows/book-examples.yml runs on pushes and pull requests that change the book or C compiler. It builds the compiler from source, runs the compiler's C tests, and checks/builds/executes every book example.

The broader repository CI workflow is separate. The book workflow exists because documentation examples need their own failure signal and should not be hidden inside a large repository-wide job.

When a workflow fails, inspect the exact failed step. Do not assume the source program is wrong if the compiler build itself failed.

## 16.7 Designing a good regression test

A useful regression test has:

- One behavior under test.
- A minimal source file.
- A clear expected result.
- A negative counterpart when the rule rejects invalid code.
- A stable compiler and target configuration.
- A cleanup path for temporary files.
- A name that explains the rule being tested.

For example, the compiler's move checker has both a valid move case and a use-after-move rejection case. Its borrow checker has a valid borrow case and a move-while-borrowed rejection case. These pairs prevent a change from “fixing” a false positive by accidentally allowing invalid programs.

## 16.8 Testing Unicode carefully

Unicode tests should cover more than a normal Ge'ez identifier. Include:

- ASCII identifiers.
- Ge'ez identifiers.
- Ethiopic wordspace.
- Ethiopic punctuation aliases.
- Combining marks.
- Precomposed characters.
- Valid and invalid UTF-8 byte sequences.
- Truncated multi-byte sequences.
- Overlong encodings.
- Surrogate code points.
- Code points above U+10FFFF.
- Byte-order marks at the start of the file.
- The U+FFFD replacement character.

A Unicode regression should assert both success/failure and the diagnostic stage/location. A compiler that rejects an invalid source at the correct stage is behaving differently from one that crashes or silently rewrites the bytes.

## 16.9 Cross-target testing

The compiler advertises multiple targets. A target-specific test should:

1. Build the compiler with the intended backend support.
2. Compile a minimal program for the target.
3. Inspect the artifact format.
4. Run it in the target environment or emulator where possible.
5. Check stdout, exit status, and expected side effects.
6. Record unsupported standard-library dependencies.
7. Preserve the target triple and artifact hash.

Do not count a successful target name parse as a successful target build. Do not count a successful object emission as successful runtime execution.

## 16.10 Testing standard-library modules

Each standard-library module needs tests for:

- Normal input.
- Empty input.
- Boundary sizes.
- Invalid arguments.
- Allocation failure where it can be simulated.
- Resource cleanup.
- Error reporting.
- Unicode/byte boundary behavior for text APIs.
- Platform-specific system-call failure.
- Concurrency and shutdown behavior for threaded modules.

A collection test should check growth, indexing, removal, clear, and free. A string test should check ASCII and multi-byte Ge'ez text. A network test should check connection failure and close behavior as well as the successful path.

## 16.11 Release gates

Before tagging a compiler release, run at least:

~~~sh
make -C c-compiler clean all
make -C c-compiler test
make -C c-compiler test-san
make -C c-compiler repro-check
bash book/verify-examples.sh
~~~

Then build the release targets and run the relevant cross-target tests. Review the generated changelog, CLI version, standard-library inventory, and language-reference differences.

The book should be updated in the same release cycle as the compiler. A changed keyword, suffix, standard-library function, target, or command must trigger a documentation review.

### Implementation files for this chapter

- c-compiler/Makefile — test, test-san, and repro-check.
- c-compiler/tests/test_compiler.c — compiler regression suite.
- .github/workflows/book-examples.yml — book example CI.
- book/verify-examples.sh — source example verification harness.
- .github/workflows/ — repository-wide CI and release automation.
