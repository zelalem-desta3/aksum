# AKSUM 2.2 — Development Roadmap

**Status:** Proposed execution plan. No 2.2 feature is considered implemented by this roadmap.  
**Branch:** `aksum-2.2-development`  
**Dependency:** Finish and accurately qualify the AKSUM 2.1 baseline before calling it a stable foundation.

## Release strategy

Deliver 2.2 through small, independently reviewable milestones. Avoid a single large rewrite. Keep the existing x86-64 compiler working while adding optional backends and platform services.

| Milestone | Workstream | Deliverables | Exit criteria |
|---|---|---|---|
| M0 | Baseline qualification | Corrected 2.1 CI artifact upload; reconciled audit/status/roadmap; known-issue register | CI re-run passes and uploads expected files; all remaining 2.1 audit findings classified |
| M1 | Language and ABI contract | Frozen language/type/memory/ABI specs; target triple policy; compatibility policy | Conformance fixtures and documented ABI tests |
| M2 | Typed IR and verifier | Versioned IR contract; verifier invariants; pass pre/postconditions | Invalid IR rejected; verifier runs at each optimization boundary |
| M3 | Backend abstraction | Target descriptor, data layout, ABI and object-emission interfaces | Existing x86-64 backend passes unchanged shared suite |
| M4 | LLVM backend prototype | Optional LLVM lowering and pinned build integration | Native/LLVM differential suite passes on Linux x86-64 |
| M5 | AArch64 backend foundation | AArch64 ABI, encoder, integer instruction selection, frame/call lowering | Encoder tests and first valid relocatable object inspected with standard tools |
| M6 | AArch64 executable path | Relocations, runtime integration, link strategy, CI execution | Representative programs execute natively or in supported emulator |
| M7 | DWARF | Line tables, types, scopes, variables, unwind metadata | GDB/LLDB source-level debugging verified |
| M8 | DAP | Adapter process, launch/attach, breakpoints, stepping, stack/variables | VS Code end-to-end debug smoke test |
| M9 | Workspace LSP | Workspace graph, incremental analysis, JSON-RPC hardening, navigation/refactor features | Protocol suite, stress suite and editor smoke test |
| M10 | Async networking | TCP/UDP, IPv4/IPv6, DNS, cancellation, deadlines | Loopback and network integration suite |
| M11 | TLS | Maintained TLS library integration, certificate validation, trust configuration | Valid and invalid certificate scenarios pass; no custom crypto |
| M12 | Package security | Canonical archive, signatures, trust store, revocation, extraction hardening | Adversarial archive and signature test suite |
| M13 | Registry | Local registry protocol/reference server, immutable versions, audit metadata | Publish/install/verify/revoke workflow works end-to-end |
| M14 | Self-hosting compiler | Full compiler frontend and declared backend path in AKSUM | Genuine multi-stage bootstrap and conformance parity |
| M15 | GUI foundation | Window/event/render/input abstraction and first platform backend | Native example application runs and passes lifecycle tests |
| M16 | Ethiopic typography | Shaping, font fallback, mixed-script text, accessibility groundwork | Visual regression suite passes on representative Ethiopic samples |
| M17 | Release qualification | Compatibility matrix, migration docs, SBOM, provenance, benchmarks, platform matrix | Mandatory CI and security/release review gates pass |

## Priority order

1. M0–M3: correctness and architecture.
2. M4–M8: compiler backends and debugging.
3. M9–M11: developer tooling and production networking.
4. M12–M13: package trust and registry.
5. M14–M16: self-hosting and native GUI/typography.
6. M17: release qualification.

Some work can proceed in parallel only after interfaces are agreed. For example, LSP implementation can proceed alongside backend work, but it must consume the shared language contract and diagnostics model.

## Mandatory branch and PR discipline

- Keep `main` unchanged until reviewed and verified.
- Keep 2.1 completion work on `aksum-2.1-hardening`.
- Use `aksum-2.2-development` for architecture and subsequent 2.2 work.
- Create focused feature branches from the 2.2 development branch for substantial subsystems.
- Do not merge a subsystem without passing tests and documented acceptance criteria.
- Do not mark a milestone complete from code presence alone.

## Current known risks inherited from 2.1

The audit records unresolved or incomplete work in ELF parsing and resource caps, linker relocation bounds, IR verification, runtime memory diagnostics, package archive extraction/trust, cache invalidation, profiler/debugger/LSP robustness, C ABI aggregate classification, and genuine self-hosting. These must be tracked and closed or explicitly accepted with documented rationale before a stable 2.1 release.

## Release naming and support claims

- The existing native C11 compiler's verified production target remains Linux x86-64 until new target execution evidence exists.
- LLVM integration, AArch64, DWARF, DAP, production async networking/TLS, registry, full self-hosting and native Ethiopic GUI are planned until acceptance tests prove them.
- Web workbench emitters are not evidence of native backend support.
- A green Linux x86-64 CI run does not establish cross-platform support or close independent audit findings.
