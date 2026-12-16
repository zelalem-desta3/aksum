# AKSUM Language Specification (2.0 Standard — Native & Web)

**Version:** 3.0.2 (Native `.ኣክ` standard; backwards-compatible with `.ak`, `.aks`, `.aksum`, `.አክ` aliases)  
**File Extensions:** `.ኣክ` (primary native extension), `.ak`, `.aks`, `.aksum`, `.አክ` (optional compatibility aliases)  
**Character Encoding:** UTF-8 (NFC-normalized prior to lexing)

## 1. Lexical Structure

### 1.1 Encoding & Normalization
- Source files must be valid UTF-8. Lone surrogates, truncated multi-byte sequences, overlong encodings, and `U+FFFD` replacement characters produce fatal lexer diagnostics.
- Source text is normalized to Unicode NFC before identifier and keyword matching so canonically equivalent decomposed (NFD) and precomposed (NFC) sequences compare identically.
- Line and column numbers track 1-based lines and 1-based visual column positions; combining marks (`U+135D–U+135F` and Unicode category `Mn`/`Mc`/`Me`) do not advance column counters.

### 1.2 Identifiers & Ge'ez Support
Identifiers begin with an ASCII letter (`a–z`, `A–Z`, `_`), a Ge'ez letter (`U+1200–U+135C`, `U+2D80–U+2DDF`, `U+AB00–U+AB2F`), or a Unicode alphabetic character, followed by identifier-start characters, ASCII digits `0–9`, or combining marks.

### 1.3 Keywords (Bilingual Equivalence)

| Concept | Ge'ez | English |
|---|---|---|
| Function | `ተግባር` | `func`, `fn` |
| Entry Name | `ዋና` | `main` |
| Mutable Variable | `ለውጥ` | `var` |
| Constant | `ቋሚ` | `const` |
| Conditional | `ከሆነ` | `if` |
| Else Branch | `ሌላ` | `else` |
| While Loop | `እስከ` | `while` |
| For Loop | `ለ` | `for` |
| Range / Collection Binding | `ውስጥ` | `in` |
| Switch | `ወደ` | `switch` |
| Case | `ጉዳይ` | `case` |
| Default | `ነባሪ` | `default` |
| Pattern Match | `አዛምድ` | `match` |
| Struct | `መዋቅር` | `struct` |
| Enum / Tagged Union | `መረጃ` | `enum` |
| Trait / Interface | `ባህሪ` | `trait` |
| Implementation Block | `ትግበራ` | `impl` |
| Type Alias | `አይነት` | `type` |
| Cast | `እንደ` | `as` |
| Unsafe Block / Fn | `ያልተጠበቀ` | `unsafe` |
| External ABI Block | `ውጭ` | `extern` |
| Inline Hint | `ውስጠ_መስመር` | `inline` |
| Async / Await | `ያልተመሳሰለ` / `ጠብቅ` | `async` / `await` |
| Defer | `አስተናግድ` | `defer` |
| Return | `ተመለስ` | `return` |
| Break | `ሰብስብ` | `break` |
| Continue | `ቀጥል` | `continue` |
| Boolean True | `እውነት` | `true` |
| Boolean False | `ሐሰት` | `false` |
| Void Type | `ባዶ` | `void` |
| Import | `ጨምር` / `አስገባ` | `import` |
| Self Receiver | `ራሱ` | `self` |

### 1.4 Literals, Attributes & Punctuation
- **Integers:** Decimal (`42`, `1_000`), Hexadecimal (`0xFF`), Binary (`0b1010`), and Ethiopic Numerals (`፩`–`፼`, `U+1369–U+137C`).
- **Floating-Point:** `3.14`, `0.5` (`f64` by default, or coerced to `f32`).
- **Strings & Chars:** `"..."`, `'a'`, `'\n'`, `'ሀ'`.
- **Attributes:** `@packed`, `@repr(C)`, `@export("c_name")`, `@inline`.
- **Ge'ez Punctuation Aliases:** `፡` (wordspace), `።` / `፤` (`;`), `፣` (`,`), `፥` (`:`).
- **Operators & Arrows:** `->`, `=>`, `::`, `..`, `..=`, `|...|` closures, `&`, `&mut`, `*` deref, `as`.

## 2. Type System (2.0)

### 2.1 Scalar Types
- **Signed Integers:** `i8`, `i16`, `i32`, `i64` (`int`, `ቁጥር` default to 64-bit signed `i64` for 1.0 compatibility; `i8`/`i16`/`i32` enforce exact width truncation and sign extension).
- **Unsigned Integers:** `u8`, `u16`, `u32`, `u64`, `usize` (zero-extension and unsigned arithmetic/comparison/shift semantics).
- **Floating-Point:** `f32` (IEEE-754 single precision), `f64` (`float`, `ነጥብ` IEEE-754 double precision).
- **Logical, Char, Text & Control:** `bool` (`እውነት_ሐሰት`), `char` (`ቁምፊ`), `str` (`string`, `ጽሑፍ`), `void` (`ባዶ`), `never` (`!`).
- **Explicit Conversions:** `expr as TargetType` performs checked/explicit numeric, pointer, and boolean/integer casts.

### 2.2 Composite, Algebraic & Generic Types
- **Dynamic & Fixed Arrays:** `[T]` (bounds-checked dynamic slice/vector), `[T; N]` (fixed-length inline array).
- **Tuples:** `(T1, T2, ...)` with positional indexing `t.0`, `t.1` and pattern destructuring.
- **Structs (`struct` / `መዋቅር`):** Named product types supporting optional `@packed` / `@repr(C)` layout and `sizeof(T)` / `alignof(T)`.
- **Enums & Tagged Unions (`enum` / `መረጃ`):** Unit variants (`Color.Red`) and algebraic payload variants (`Shape.Circle(f64)`, `Option.Some(T)`, `Option.None`, `Result.Ok(T)`, `Result.Err(E)`).
- **Generics & Traits:**
  - Parameterized structs & functions: `struct Box<T> { ... }`, `func id<T>(x: T): T`, `func show<T: Printable>(x: T)`.
  - Resolved via compile-time monomorphization.
  - `trait Name { ... }` and `impl Trait for Type { ... }` or inherent `impl Type { func method(self, ...) { ... } }`.
- **Functions & Closures:**
  - First-class function & closure types `(A, B) -> R`.
  - Capturing lambdas `|x: i64| x + offset` or `func(x: i64): i64 { ... }`.
  - Default parameters (`func greet(name: str = "world")`), unambiguous parameter-typed overloading, `const func` compile-time folding, `inline func`.

### 2.3 References, Pointers & Ownership Safety
- **Safe References (`&T`, `&mut T`):** Tracked by lexical move/borrow analysis (multiple immutable `&T` borrows OR one exclusive `&mut T` borrow; rejects use-after-move and dangling local reference returns).
- **Raw Pointers (`*T`, `*mut T`):** Created via `&raw x` or casts (`addr as *mut u8`), dereferenced (`*p`) and offset (`p + n`) strictly inside `unsafe { ... }` / `ያልተጠበቀ { ... }` blocks or `unsafe func`.
- **Deterministic Cleanup:** `defer` / `አስተናግድ` statements and `impl Drop for T { func drop(mut self) { ... } }` destructors execute in reverse declaration order on scope exit.

## 3. Pattern Matching & Control Flow
- `match expr { Pattern => body, ... }` / `አዛምድ`: Supports literals, integer ranges `0..10`, tuple destructuring `(a, b)`, enum / tagged union variant destructuring (`Some(v)`, `Ok(x)`, `Err(e)`), and wildcard `_`. Exhaustiveness is verified statically for booleans, enums, `Option`, and `Result`.

## 4. C Interoperability & ABI
- `extern "C" { func puts(s: *u8): i32; }` / `ውጭ "C" { ... }` declares external System V AMD64 C symbols resolved by AKSUM's native ELF linker against `.o`, `.a`, or `.so` libraries.
- `@export("sym_name")` exports AKSUM functions with unmangled C ABI linkage; `--emit-header` generates matching `.h` prototypes.
