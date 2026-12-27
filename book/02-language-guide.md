# Part II — The AKSUM Language Guide

This chapter introduces the language constructs described in the repository's language and type-system specifications. Because those specification files still carry a 2.1 version label while the compiler identifies itself as 3.0.1, treat this chapter as the documented language baseline and verify each feature against the compiler release you use.

## 1. One language, two keyword styles

AKSUM supports a unified grammar with English and Ge'ez keyword spellings. The language specification documents equivalent forms such as:

| Meaning | English | Ge'ez |
|---|---|---|
| Function | `func`, `fn` | `ተግባር` |
| Entry function | `main` | `ዋና` |
| Mutable binding | `var` | `ለውጥ` |
| Constant | `const` | `ቋሚ` |
| Import | `import` | `ጨምር`, `አስገባ` |
| Return | `return` | `ተመለስ` |
| Conditional | `if` | `ከሆነ` |
| Else | `else` | `ሌላ` |
| While | `while` | `እስከ` |
| For | `for` | `ለ` |
| In | `in` | `ውስጥ` |
| Struct | `struct` | `መዋቅር` |
| Enum | `enum` | `መረጃ` |
| Trait | `trait` | `ባህሪ` |
| Implementation | `impl` | `ትግበራ` |
| Defer | `defer` | `አስተናግድ` |
| True / false | `true` / `false` | `እውነት` / `ሐሰት` |

A reader may begin with English keywords and gradually use Ge'ez keywords. Do not mix spellings in a way that makes a program harder to read. A team should choose a consistent style.

The following is the documented keyword mapping in a small illustrative function:

```aksum
func add(a: i64, b: i64) -> i64 {
    return a + b;
}
```

The Ge'ez spellings are intended to lower to the same language constructs. A fully Ge'ez spelling of a declaration should be checked with the compiler version in use before it is used as a published example.

## 2. Source encoding, identifiers, and comments

AKSUM source files must be valid UTF-8 according to the language specification. The documented frontend strips a UTF-8 BOM at the beginning of a file and normalizes text to Unicode NFC before tokenization.

This matters because visually identical text can have different Unicode byte sequences. NFC normalization helps canonical equivalents be treated consistently.

Identifiers may begin with ASCII letters, underscore, Ge'ez syllabics, and other supported alphabetic Unicode characters. Digits and combining marks may continue an identifier.

Comments:

```aksum
// A line comment

/// A documentation comment for a declaration.

 /*
    A block comment.
 */
```

Use comments to explain intent, invariants, and non-obvious decisions. Do not use comments to repeat every line of code.

## 3. Literals

The language specification documents:

### Integer literals

```aksum
var decimal = 42;
var grouped = 1_000;
var hexadecimal = 0xFF00;
var binary = 0b1010_0101;
var geez_number = ፲፭;
```

The specification describes decimal, hexadecimal, binary, digit separators, and Ethiopic numerals. Default integer literals are documented as `i64` unless an explicit or inferred type applies.

### Floating-point literals

```aksum
var pi_approx = 3.14;
var small = 1.0e-5;
```

The documented default is `f64`.

### Strings and characters

```aksum
var greeting: str = "ሰላም";
var newline = "\n";
var letter: char = 'ሀ';
```

Strings are documented as UTF-8 byte-backed values. A `char` represents a Unicode scalar value, not necessarily one byte.

### Boolean values

```aksum
var enabled = true;
var disabled = false;
```

The language also documents Ge'ez boolean spellings `እውነት` and `ሐሰት`.

## 4. Variables and constants

A mutable local binding uses `var`; an immutable constant uses `const`.

```aksum
func main(): int {
    var count: i64 = 3;
    count = count + 1;

    const maximum: i64 = 100;

    return 0;
}
```

Use explicit type annotations when they make an API or a non-obvious value clearer. Let inference reduce noise for simple local values where the compiler can determine the type.

The specification also documents module-level `const` declarations. Module-level mutable `var` declarations have different execution and visibility semantics from local variables; do not assume that a top-level mutable variable is automatically a process-wide global shared by every function.

## 5. Fundamental types

The documented scalar types include:

| Family | Types | Notes |
|---|---|---|
| Signed integers | `i8`, `i16`, `i32`, `i64` | Fixed-width signed integers |
| Unsigned integers | `u8`, `u16`, `u32`, `u64`, `usize` | Fixed-width unsigned values and size type |
| Floating point | `f32`, `f64` | IEEE-754 single and double precision |
| Boolean | `bool` | Logical value |
| Unicode scalar | `char` | 32-bit Unicode scalar value |
| Text | `str` | UTF-8 string representation |
| Unit | `void` | No meaningful return payload |
| Diverging | `never` / `!` | Expression that does not return normally |

Avoid assuming that integer overflow, narrowing casts, or floating-point edge cases behave like another language. The type-system specification describes the current documented behavior; use explicit types and test boundary values.

## 6. Operators and expressions

The language specification documents assignment, logical, bitwise, equality, relational, shift, arithmetic, cast, unary, and postfix operations.

Examples:

```aksum
var sum = 10 + 20;
var remainder = 17 % 5;
var same = sum == 30;
var both = same && remainder == 2;
var mask = 0x0F & 0x03;
```

The documented precedence, from lower to higher, is broadly:

1. Assignment
2. Logical OR
3. Logical AND
4. Bitwise OR, XOR, AND
5. Equality
6. Relational comparisons
7. Bit shifts
8. Addition and subtraction
9. Multiplication, division, and remainder
10. Type cast
11. Prefix unary
12. Calls, indexing, member access, and other postfix operations

Use parentheses when the intended grouping is not immediately obvious.

The language specification documents left-to-right evaluation for function arguments, binary operands, array elements, and struct literal fields. Logical `&&` and `||` short-circuit.

## 7. Conditional logic

The documented conditional form is `if` / `else`:

```aksum
func classify(value: i64): str {
    if (value > 0) {
        return "positive";
    } else {
        if (value < 0) {
            return "negative";
        } else {
            return "zero";
        }
    }
}
```

AKSUM's known-limitations document states that the language uses `if` expressions/statements rather than a C-style `?:` ternary operator.

## 8. Loops

The language documentation describes `while` and `for ... in` loops. A conservative loop example is:

```aksum
import "std/io";
import "std/str";

func main(): int {
    var i: i64 = 1;

    while (i <= 5) {
        io_println(int_to_str(i));
        i += 1;
    }

    return 0;
}
```

This example uses `int_to_str`; include the appropriate string module import for the release's standard-library layout if the function is not re-exported in your installed version. For a self-contained program, the I/O and string module APIs should be checked against the current standard-library reference.

The language specification also documents `break` and `continue`. Use them to exit or skip an iteration where that makes the loop clearer.

## 9. Functions

Functions use a name, typed parameters, and a return type. The repository's first-program guide demonstrates the colon return-type form:

```aksum
func greet(who: str): str {
    return "ሰላም " + who + "!";
}
```

The language specification also documents the arrow return-type form in declarations:

```aksum
func add(a: i64, b: i64) -> i64 {
    return a + b;
}
```

Use the syntax emitted by the current project template as the canonical style for a given release. Do not assume every syntactic form from a historical specification is supported identically in every compiler generation.

The type-system document describes generic functions, default parameter values, function types, overloads, and capturing lambdas. These advanced features should be covered by compiler conformance tests before being treated as stable public API.

## 10. Arrays, tuples, structures, and enumerations

The type-system specification documents dynamic arrays `[T]`, fixed arrays `[T; N]`, tuples, nominal structs, and tagged enums.

A documented struct shape is:

```aksum
struct Point {
    x: i64,
    y: i64,
}
```

The type-system document describes methods in `impl` blocks and generic structures such as `struct Box<T>`.

An enum may contain unit variants or payload variants. The documented pattern-matching feature is written with `match`; the specification says exhaustiveness is checked for enums, booleans, `Option`, and `Result`.

Because the exact literal and pattern syntax can evolve, use the current conformance suite and generated examples to confirm full programs before relying on them in production.

## 11. Modules and imports

AKSUM imports modules using string paths. The documented standard-library form is:

```aksum
import "std/io";
import "std/str";
```

The language specification documents resolution relative to the importing file, the project source directory, package locations, include directories, and the standard-library directory. Circular imports are diagnosed and rejected.

Keep modules focused. Separate public interfaces from implementation details and avoid creating circular dependencies.

## 12. Memory, ownership, and unsafe operations

The type-system specification describes shared references `&T`, exclusive mutable references `&mut T`, raw pointers, and unsafe operations. It also documents explicit ownership, RAII-style `Drop`, and `defer`.

The known-limitations document warns that AKSUM uses explicit ownership and manual collection/arena APIs rather than a tracing garbage collector. Heap-allocated standard-library handles must be released using their matching `*_free` function.

Rules for safer code:

- Prefer safe references and ordinary typed values.
- Keep raw-pointer operations inside the smallest necessary unsafe block.
- Document the invariant that makes each unsafe operation valid.
- Pair allocation with the matching release function.
- Use arena allocation when many objects share one clear lifetime.
- Do not assume that an allocation is automatically reclaimed just because a local variable goes out of scope; verify the type's ownership and destructor behavior.

## 13. Testing language behavior

A project test is an AKSUM program. The repository includes a standard-library test module with assertion helpers such as `test_suite_begin`, `test_check`, `test_eq_i`, and `test_eq_s`.

Illustrative test shape:

```aksum
import "std/test";

func main(): int {
    test_suite_begin("arithmetic");

    test_eq_i("addition", 2 + 3, 5);
    test_eq_i("remainder", 17 % 5, 2);
    test_check("comparison", 10 > 3);

    return 0;
}
```

Run the project's test runner:

```sh
aksum test
```

Always confirm the exact assertion API and test output against the standard library shipped with the compiler release.

## 14. Language learning exercises

1. Write a function that returns the larger of two integers.
2. Write a loop that prints the integers from 1 through 20.
3. Count how many values in an array are greater than 10.
4. Create a `Point` structure and a function that computes a simple distance measure.
5. Define an enum for three application states and handle each state.
6. Split a program into two modules and import one from the other.
7. Write tests for normal, boundary, and invalid inputs.
8. Write a program that reads a line, validates it, and prints a result.

For every exercise, record: source code, compiler command, expected output, actual output, and compiler version.

## 15. Recommended learning order

Learn the language in this order: literals and variables; scalar types; expressions; conditions; loops; functions; arrays and structs; modules; testing; standard-library APIs; ownership and pointers; generics and traits; asynchronous and concurrent programming; system programming.

Do not begin with unsafe pointers, custom ABIs, or kernel code. First become comfortable writing and testing ordinary programs.
