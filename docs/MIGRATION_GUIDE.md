# AKSUM Migration Guide (1.0 -> 2.0 -> 2.1)

## 1. Compatibility Guarantee

AKSUM 2.1 maintains **source backward compatibility** with valid AKSUM 1.0 and AKSUM 2.0 programs:
- `.ኣክ` is the primary native AKSUM source extension (`src/main.ኣክ` / `src/lib.ኣክ`), with `.ak`, `.aks`, `.aksum`, and `.አክ` retained as optional compatibility aliases.
- Legacy `func name(x: int): int` colon return syntax coexists cleanly with `func name(x: i64) -> i64` arrow syntax.
- `int`, `float`, `str` aliases continue to map cleanly to `i64`, `f64`, and `string`.
- All Ge'ez keywords (`ተግባር`, `ለውጥ`, `ከሆነ`, `ተመለስ`, etc.) and Ethiopic numerals (`፩`..`፼`) remain first-class equivalents.

## 2. Behavioral Changes & Stricter Validation in 2.1

1. **Incremental Cache Invalidation (`aksum build`)**:
   - In 2.0, changing `lib/std/*.ak`, external `-I` modules, or compiler version could return a stale cached binary.
   - In 2.1, cache keys include compiler version, stdlib checksums, and resolved import checksums; stale or corrupted `.aksum/cache/build.cache` files trigger automatic clean rebuilds.
2. **Stricter ELF Object & Archive Linking**:
   - Corrupted `.o` / `.a` inputs (overlapping/overflowing section bounds, oversized headers, out-of-range relocation offsets) are rejected immediately with explicit diagnostics rather than silently patched.
3. **Package Security & Verification (`aksum pkg`)**:
   - Unsigned packages still install cleanly from local manifests unless strict signature verification is requested (`aksum pkg verify --sig`), while archive bombs (> max files / extracted size) and symlinked extraction paths are strictly rejected.
   - Generate keys via `aksum pkg keygen`, sign packages with `aksum pkg sign`, and manage trusted keys via `aksum pkg trust` / `aksum pkg revoke`.
4. **Freestanding Projects (`aksum.toml`)**:
   - Projects targeting zero-runtime ELF binaries can now set `freestanding = true` under `[build]` in `aksum.toml` instead of requiring manual `--freestanding` CLI flags on every build.
5. **IR Optimizer Invariant Verification**:
   - All optimization passes (`-O1`, `-O2`, `-O3`, `-Os`, `-Oz`) run IR invariant verification before and after every pass, preventing malformed IR transformations.
