# AKSUM Type System Specification (`2.1.0`)

## 1. Fundamental Scalar Types

| Type | Width / Representation | Semantics |
|------|------------------------|-----------|
| `i8`, `i16`, `i32`, `i64` (`int`, `ቁጥር`) | 8/16/32/64-bit two's complement signed | Explicit cast/narrowing wraps two's-complement modulo `2^W` and sign-extends on widening. Arithmetic uses two's complement wrapping at register/target width (`i64` for default integer literals). |
| `u8`, `u16`, `u32`, `u64`, `usize` | 8/16/32/64-bit unsigned | Unsigned comparison (`ULT`/`UGT`), unsigned division/modulo (`UDIV`/`UMOD`), logical right shift (`USHR`), zero extension. |
| `f32`, `f64` (`float`, `ነጥብ`) | IEEE-754 single / double precision | Hardware SSE2 operations (`+`, `-`, `*`, `/`, comparisons). Division by `0.0` yields IEEE-754 `+/-Inf` or `NaN`. |
| `bool` (`እውነት_ሐሰት`) | 1-byte logical (`0` or `1`) | Distinct from integers; requires explicit `b as i64` cast. |
| `char` (`ቁምፊ`) | 32-bit Unicode scalar value | Validated UTF-8 codepoint literal. |
| `str` (`string`, `ጽሑፍ`) | Pointer to null-terminated UTF-8 byte buffer | Supports `+` concatenation, indexing/slicing via `std/str`, equality `==`/`!=`. |
| `void` (`ባዶ`) | Unit type (zero payload) | Procedures without return value. |
| `never` (`!`) | Diverging bottom type | `return`, `break`, `continue`, `panic` expressions coerce to any expected type. |

## 2. Composite Types

- **Dynamic Arrays (`[T]`)**: Heap-backed resizable buffer (`AksumArray`), supporting `len(a)`, `push(a, x)`, bounds-checked `a[i]`, `[val; N]` array repeat literals.
- **Fixed Arrays (`[T; N]`)**: Inline fixed-count arrays with compile-time constant length `N`.
- **Tuples (`(T1, T2, ...)`)**: Anonymous fixed-arity product types (`t.0`, `t.1`) and `var (a, b) = pair` destructuring.
- **Structs (`struct Name { ... }`)**: Nominal product types. Supports methods in `impl Name { ... }`, generic parameters `struct Box<T>`, and C-layout attributes `@repr(C)` / `@packed`.
- **Enums & Tagged Unions (`enum Name { ... }`)**:
  - Unit variants (`Color::Red`).
  - Payload variants (`Option::Some(T)`, `Result::Ok(T)`, `Shape::Circle(f64)`).
  - `match` enforces static exhaustiveness over `bool`, `enum` variants, `Option`, and `Result`.

## 3. Generics, Traits & Functions

- **Generics**: `func id<T>(x: T) -> T` and `struct Pair<A, B>` are instantiated via compile-time **monomorphization** per distinct concrete type argument tuple. Trait bounds (`<T: Printable>`) are checked at call sites.
- **Traits & Impl**: `trait T { func f(self, ...) -> R; }` implemented via `impl T for MyType { ... }`. Method dispatch resolves statically.
- **Functions & Closures**:
  - Signature types: `fn(A, B) -> R`.
  - Default parameter values (`func f(x: i64 = 10) -> i64`).
  - Function overloading permitted when parameter counts or parameter types are distinct.
  - Capturing lambdas (`|a: i64| a + captured`) capture environment variables cleanly as lifted closure functions + heap environment structs.
  - `const func` supports compile-time constant evaluation where operands are constant.
  - `async func foo(...) -> T` returns `Future<T>`, awaited via `await f` or `f.await` (`ጠብቅ`).

## 4. References & Raw Pointers

- **Safe References**: `&T` (shared immutable borrow) and `&mut T` (exclusive mutable borrow).
- **Raw Pointers**: `*T` and `*mut T`, created via `&raw x` / `&raw mut x` or integer casts (`addr as *mut u8`). Reading/writing (`*p`) and pointer arithmetic (`p + off`) require an `unsafe` block or `unsafe func`.
