# AKSUM 2.2 — Technical Architecture

**Status:** Architecture proposal; implementation has not yet been verified.  
**Working branch:** `aksum-2.2-development`  
**Baseline:** Branched from `aksum-2.1-hardening`. AKSUM 2.1 CI's first Linux x86-64 run passed its build/test gates, but its artifact-upload ordering defect is being corrected and the independent 2.1 audit still records unresolved security and compiler-completeness work. This branch is therefore a development branch, not a declaration that 2.1 is released.

## 1. Product objective

AKSUM 2.2 is intended to evolve AKSUM from a single-target native compiler with supporting tools into a portable systems-language toolchain and developer platform.

The release must prioritize semantic correctness, memory and package safety, deterministic builds, ABI stability, and usable diagnostics. Feature names do not count as implementation. Each capability must have an executable acceptance test and an explicit support status.

## 2. Verified starting point and constraints

The current native compiler is a C11 implementation that emits x86-64 Linux ELF64. The repository audit identifies a custom typed IR, custom x86-64 encoding, ELF object reader/writer and linker, runtime, standard library, debugger/profiler/LSP commands, package manager, and a web workbench.

The same audit identifies important gaps:
- Native AArch64 and RISC-V code generation are not implemented.
- The AKSUM self-host frontend is a small parser/interpreter prototype, not a complete compiler.
- Native DWARF emission is absent; the existing custom debug section is not a substitute for DWARF.
- ELF parser overflow/resource caps, linker relocation bounds, IR verifier invariants, package extraction limits and signing/trust need further work.
- The current native LSP has a fixed open-document capacity and a hand-written JSON parser that needs robustness work.
- Native networking, TLS, GUI and Ethiopic shaping require capability-by-capability validation.

The web workbench's pedagogical target emitters must not be presented as native production backends.

## 3. Architectural principles

1. **One language contract:** frontend, optimizer, native backends, LLVM lowering, LSP, debugger and formatter consume the same versioned language and type-system specification.
2. **Target-independent middle end:** parsing, name resolution, type checking, borrow/memory rules, and canonical IR do not depend on host CPU.
3. **Verified IR boundaries:** verify IR after frontend lowering, after every mutating optimization pass, and before each backend.
4. **Backend parity:** each backend has shared conformance tests for integer widths, floats, aggregates, calls, panic behavior, memory operations and runtime ABI.
5. **Explicit platform support:** a target is supported only when its compiler, linker/object output, runtime, standard library subset and tests all work.
6. **No custom cryptography:** package signatures and TLS use maintained cryptographic libraries and documented algorithms.
7. **Reproducibility:** pinned dependencies, lockfiles, deterministic metadata where possible, and recorded toolchain versions.
8. **Incremental delivery:** separate PRs per subsystem, with a working baseline retained at every stage.

## 4. Compiler architecture

### 4.1 Pipeline

`Source → Lexer → Parser/AST → Name Resolution → Type & Safety Analysis → Typed IR → Verified IR → Optimization Pipeline → Target Backend → Object/Executable`

The compiler driver owns target selection, diagnostics, dependency discovery, build profiles and artifact metadata. The frontend and middle end must not include target-specific register or instruction logic.

### 4.2 IR contract

Define a versioned IR specification covering:
- Type representation, layout and alignment.
- SSA/value identity and temporary lifetime.
- Basic blocks, terminators, branch targets and reachability.
- Function signatures, parameter and return conventions.
- Calls, arguments, variadic boundaries and external symbols.
- Memory operations, pointer provenance assumptions and volatile/atomic semantics.
- Source spans and debug metadata.
- Target-independent intrinsics and explicitly target-specific intrinsics.

The verifier must reject malformed references, invalid block edges, invalid call arity/types, invalid aggregate layout, invalid memory operations and unsupported intrinsic combinations. Optimizer passes declare preconditions and postconditions. A failed verifier is a compiler error, not a warning to continue into code generation.

### 4.3 Backend interface

Use a documented backend contract conceptually equivalent to:
- target descriptor and data layout
- target feature/capability query
- ABI classification and lowering
- instruction selection
- register allocation
- frame and stack-map layout
- relocation/object emission
- debug information emission
- runtime/linker integration
- target validation

Do not force LLVM and the native backends to share internal machine-instruction representations. They share typed IR and conformance fixtures.

### 4.4 LLVM backend

LLVM is an optional backend integration, not a replacement for the existing native compiler. Pin a supported LLVM major version and define a reproducible build configuration. Generate LLVM IR from AKSUM typed IR, run a controlled optimization pipeline, and emit target object code through LLVM's supported APIs/toolchain.

Acceptance:
- A test matrix compiles the same conformance programs through native x86-64 and LLVM x86-64.
- Observable output, exit status, panic behavior and ABI tests match.
- Debug information is inspectable with standard tools.
- Builds without LLVM remain possible if the dependency is explicitly optional.
- LLVM version, license notices, build instructions and target availability are documented.

No claim of LLVM support until those tests run in CI.

## 5. Native AArch64 backend

Implement `aarch64-linux-gnu` or a clearly specified Linux AArch64 target in discrete milestones:
1. Target triple, data layout and ABI document.
2. Integer and branch instruction encoding with encoder unit tests.
3. Function prologues/epilogues, stack alignment and register preservation.
4. Integer arithmetic, comparisons, branches and calls.
5. Floating-point operations and aggregate ABI classification.
6. ELF64 AArch64 relocatable object output and relocation validation.
7. Runtime syscall/ABI integration and linker strategy.
8. Cross-build tests plus native/emulated execution in CI.

Do not label ARM64 as supported when only instruction snippets or web workbench assembly previews exist. If an external linker is used initially, document the dependency and version; do not imply a fully native linker.

## 6. Debug information and DAP

### 6.1 DWARF
Emit DWARF line tables, compilation units, subprograms, lexical scopes, parameter/local variable locations, type descriptions and frame/unwind information to the extent supported by the ABI. Validate with `readelf`, `llvm-dwarfdump` and GDB/LLDB.

### 6.2 Debug Adapter Protocol
Implement a separate DAP adapter process that communicates with the editor over framed JSON-RPC and controls a debugger backend. Define capabilities before advertising them: initialize, launch/attach, breakpoints, continue, next, step-in, step-out, stack trace, scopes, variables, threads, pause and terminate. Unsupported capabilities must be omitted rather than simulated.

Acceptance includes a VS Code-compatible end-to-end session on a real AKSUM program, including source breakpoints and variable inspection.

## 7. Networking and TLS

Provide a safe standard-library networking layer with:
- TCP and UDP sockets.
- IPv4/IPv6 address types and parsing.
- DNS resolution.
- Nonblocking/asynchronous operations with cancellation and deadlines.
- Explicit socket ownership and close semantics.
- TLS client/server APIs using a maintained TLS implementation.
- Certificate-chain and hostname verification enabled by default.
- Explicit trust-store configuration and clear error reporting.

Use a platform abstraction for readiness/completion (for example epoll on Linux initially) behind stable async interfaces. Do not build a custom TLS or cryptographic protocol. Define minimum TLS versions, cipher policy, certificate handling, dependency licenses and platform support. Add integration tests for invalid certificates, expired certificates, hostname mismatch, timeout, cancellation, IPv6 and connection lifecycle.

## 8. Workspace-aware LSP and IDE integration

Replace the single-file/fixed-capacity assumptions with a workspace model:
- Workspace roots, project manifests and multiple packages.
- Incremental document versions and cancellation of stale analysis.
- Robust JSON-RPC framing and standards-compliant JSON parsing.
- Diagnostics with source ranges and related information.
- Completion, hover, definition, references, rename, symbols, formatting and code actions.
- Dependency-aware indexing and bounded resource use.
- Build/test tasks and DAP launch configuration.

The server must remain responsive under large files, many open documents, malformed messages and rapid edits. Add protocol conformance tests and editor smoke tests.

## 9. Package security and registry

### 9.1 Signed packages
Define a canonical package manifest and deterministic archive format. Sign the manifest plus a cryptographic digest of every package payload file. Use a maintained Ed25519 implementation or another reviewed public-key signature scheme. Trust is rooted in explicitly configured keys; package installation must verify signatures and hashes before extraction.

### 9.2 Trust and supply chain
Implement key generation/import/export, trust store, key rotation/revocation, publisher identity metadata, package provenance, lockfiles, dependency resolution, audit output and registry policy. Document recovery from compromised signing keys.

### 9.3 Extraction defense
Enforce maximum archive size, entry count, per-file size, total extracted size, path depth and decompression ratio. Reject absolute paths, traversal, duplicate normalized paths, special files, symlinks and unsafe destination parents. Extract into a fresh staging directory and atomically publish only after validation.

### 9.4 Registry
Start with a local registry protocol and a reference implementation before a public hosted service. Define immutable versioned package records, checksums, signatures, publisher metadata, yank/deprecation states and audit logs. Network registry transport must use verified TLS.

## 10. Genuine self-hosting

Self-hosting is a compiler milestone, not merely a bootstrap script that rebuilds a small interpreter. Define a language subset and compiler coverage matrix. Port lexer, parser, semantic analysis, IR construction, verifier, optimizer, backend and driver incrementally into AKSUM.

Acceptance:
- Stage 0 trusted compiler builds Stage 1.
- Stage 1 builds Stage 2.
- Stage 2 builds Stage 3.
- Stage 2 and Stage 3 are byte-identical where deterministic output is promised, or differences are explained and compared at a reproducible semantic/artifact level.
- The generated compiler compiles the declared language conformance suite and selected standard-library modules.
- Bootstrap scripts, compiler provenance and known C implementation dependencies are documented.

## 11. Native GUI and Ethiopic typography

Separate GUI platform integration from the language runtime. Define window/event, rendering, text, input, accessibility and packaging interfaces. Begin with one Linux backend and a minimal toolkit.

Text rendering must use established shaping/layout technologies where appropriate (for example HarfBuzz and FreeType) and support Unicode normalization, grapheme clusters, combining marks, font fallback and Ethiopic/Ge'ez shaping. Include bidirectional text behavior where required by mixed Ethiopic/Latin content.

Acceptance uses visual and structural tests with representative Ethiopic syllables, punctuation, combining sequences, numerals and mixed-script strings. Record fonts and rendering dependencies. Do not claim Ethiopic typography support based only on UTF-8 acceptance.

## 12. Cross-cutting quality gates

Every subsystem must include:
- Unit and property tests.
- Negative/adversarial tests.
- Fuzz targets for parsers, archive readers, JSON-RPC and protocol boundaries.
- ASan/UBSan and suitable thread-safety checks.
- Deterministic fixtures and differential tests where possible.
- Performance baselines with methodology and regression thresholds.
- Documentation for supported platforms, dependencies and limitations.

## 13. Release and compatibility policy

Before 2.2 stabilizes:
- Freeze language syntax/semantics and publish migration policy.
- Version the ABI and runtime interfaces.
- Document target triples and support tiers.
- Keep unstable APIs behind explicit experimental markers.
- Publish a compatibility matrix for compiler, stdlib, package format and tooling.
- Generate release artifacts and checksums from CI; retain SBOM and provenance.
- Require all mandatory CI jobs and security review before release.

## 14. Definition of done

A feature is complete only when implementation, tests, documentation and CI evidence exist. A design document or prototype is not a completed feature. Each PR must state:
- Scope and design decision.
- Changed files and commit SHA.
- Tests executed and exact results.
- Platforms tested.
- Known limitations and security implications.
- Migration/compatibility impact.

AKSUM 2.2 is complete only when the release acceptance matrix is met. Unsupported or unfinished items must remain explicitly marked experimental, partial or not implemented.
