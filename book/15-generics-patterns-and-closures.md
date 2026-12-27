# Chapter 15 — Generics, Pattern Matching, and Closures

**Edition basis:** the generic-parameter, where-clause, pattern, match-expression, and closure parsing routines in the 3.0.1 C11 parser. This chapter explains the syntax tree the parser constructs. Generic type checking, trait satisfaction, inference, and closure capture semantics are later compiler responsibilities.

## 15.1 Why generic parameters exist

A generic declaration describes an operation or data structure in terms of one or more type parameters rather than fixing every field and parameter to a single concrete type.

The parser recognizes a less-than token after a function, structure, enum, or implementation name as the start of generic parameters. It then reads type-parameter identifiers and optional trait bounds.

~~~aksum
func identity<T>(value: T) -> T {
    return value;
}
~~~

The type parameter T is an identifier in the generic parameter list. It is not a built-in type and is not a reserved keyword.

The parser stores generic parameter names and their optional bounds on the corresponding AST node. The semantic analyzer is responsible for resolving uses of those parameters and checking whether a concrete type satisfies the constraints.

## 15.2 Trait bounds on a generic parameter

A generic type parameter may have a colon followed by one or more trait/type bounds. The parser reads the first bound as a type description and accepts additional bounds separated by plus signs.

~~~aksum
func render<T: Printable>(value: T) -> str {
    return value.to_string();
}
~~~

Multiple bounds use plus:

~~~aksum
func process<T: Printable + Clone>(value: T) -> T {
    return value.clone();
}
~~~

These are grammar examples, not a guarantee that the named traits or methods exist in the current standard library. Define the trait and method before using a bound in a working program.

The plus sign has two different jobs in these contexts: arithmetic addition in an expression and bound composition in a generic parameter list. The parser knows which grammar it is in.

## 15.3 Where clauses

The parser supports a contextual where clause after generic parameters. It reads a type parameter name, a colon, and a list of bounds. It checks that the named parameter exists in the declaration's generic parameter list; an unknown parameter produces a parser diagnostic.

~~~aksum
func combine<T, U>(left: T, right: U) -> T
where T: Clone + Printable, U: Printable
{
    return left.clone();
}
~~~

The contextual Ge'ez spelling recognized for where is የት.

~~~aksum
ተግባር copy_value<T>(value: T) -> T
የት T: Clone
{
    ተመለስ value;
}
~~~

The parser stores the bounds associated with each type parameter. It does not prove that the method calls in the function body are valid; semantic analysis must resolve the trait definitions and method implementations.

## 15.4 Generic structures

The structure parser reads generic parameters and bounds before the field block.

~~~aksum
struct Boxed<T> {
    value: T
}
~~~

The AST records the generic parameter list, bounds, and fields. The semantic analyzer contains structure-template and monomorphization support. The exact instantiation rules, recursive-type restrictions, and code-size behavior should be tested before relying on a generic structure in a low-level ABI.

Do not mark a generic structure as repr(C) and assume that every instantiation has a stable C layout. A C-facing type should use a concrete, explicitly tested representation.

## 15.5 Generic enums and payload types

The enum parser also accepts generic parameters and where clauses. Variant payloads are parsed as type descriptions.

~~~aksum
enum Outcome<T> {
    Success(T),
    Failure(i64)
}
~~~

The parser records each variant name and its payload type list. This AST representation is enough to distinguish a unit-like variant from a variant carrying data. Pattern matching and construction must agree with the enum declaration and pass semantic checks.

## 15.6 Lifetime parameters

The generic-parameter parser also recognizes lifetime tokens in the parameter list. A lifetime token begins with a single quote and is stored separately from ordinary type parameters.

~~~aksum
struct View<'a, T> {
    value: &'a T
}
~~~

The parser's lifetime-parameter path records the lifetime name. The type parser separately recognizes references with optional lifetime names. The semantic analyzer uses lifetime metadata when checking borrowed values and struct fields.

This is not a claim that the compiler implements every lifetime feature of Rust. Use only lifetime relationships that are covered by the AKSUM semantic implementation and regression tests.

## 15.7 Match expressions

The parser recognizes match contextually rather than as a TOKEN_KW_* keyword. It also recognizes the Ge'ez spelling አዛምድ. A match expression contains a discriminant followed by a brace-delimited list of arms.

Each arm contains:

1. A pattern.
2. An optional if guard expression.
3. A fat arrow or colon separator.
4. A block, control-flow statement, or expression body.
5. An optional comma or semicolon separator.

~~~aksum
match status {
    0 => "offline",
    1 => "connecting",
    2 => "online",
    _ => "unknown"
}
~~~

Ge'ez contextual spelling:

~~~aksum
አዛምድ status {
    0 => "ከመስመር ውጭ",
    1 => "በመገናኘት ላይ",
    2 => "በመስመር ላይ",
    _ => "ያልታወቀ"
}
~~~

The parser creates an AST_MATCH node with a discriminant and a list of arms. The semantic analyzer must determine whether each pattern is compatible with the discriminant type and whether the match is exhaustive or contains unreachable arms.

## 15.8 Pattern forms

The parser implements these pattern categories:

| Pattern form | Example | Parser representation |
|---|---|---|
| Wildcard | _ | PAT_WILDCARD |
| Literal | 42, true, "x", 'A' | PAT_LITERAL |
| Range | 1..5, 1..=5 | PAT_RANGE |
| Binding | value | PAT_BIND |
| Variant | State.Online | PAT_VARIANT |
| Payload variant | Result.Success(value) | PAT_VARIANT with subpatterns |
| Tuple | (left, right) | PAT_TUPLE with subpatterns |

Negative numeric patterns are parsed as negative literal values. Range patterns preserve whether the upper bound is inclusive.

A binding pattern introduces a name for the matched value. A variant pattern can name the enum and variant with a dot or path separator. Payload patterns recursively parse their subpatterns.

## 15.9 Match guards

An arm may include an if guard after its pattern:

~~~aksum
match score {
    value if value >= 90 => "excellent",
    value if value >= 50 => "pass",
    _ => "retry"
}
~~~

The guard is stored separately from the pattern in the AST. This matters because a guard is an additional runtime condition; it does not change the literal or variant identity of the pattern itself.

## 15.10 Closures with pipe syntax

The parser recognizes a closure that begins with a vertical bar. The parameters are separated by commas and the parameter list ends at the next vertical bar. A return type may follow with an arrow or colon. The body may be a block or a single expression.

~~~aksum
|x: i64| x + 1
~~~

A closure with two parameters:

~~~aksum
|left: i64, right: i64| left + right
~~~

A block closure:

~~~aksum
|value: i64| {
    return value * 2;
}
~~~

The parser also recognizes an empty-parameter closure beginning with the logical-or token:

~~~aksum
|| 42
~~~

Because || is also the logical OR operator, the parser's primary-expression look-ahead distinguishes the closure position from an ordinary expression context.

## 15.11 Function-style closures

The parser also accepts a function-keyword form for an anonymous closure:

~~~aksum
func(value: i64) -> i64 {
    return value + 1;
}
~~~

This produces an AST_CLOSURE node rather than a named top-level function declaration. The parser records parameter names, optional type annotations, an optional return type, and a block body.

## 15.12 Closure parameter inference

In pipe-style closures, a parameter may omit its type annotation. The parser records that the parameter type was inferred. The semantic analyzer then has to infer or validate the parameter type from the closure's use context.

For public APIs and educational examples, explicit closure parameter types are easier to read and make type errors more local.

~~~aksum
|value: i64| value + 1
~~~

Do not assume a closure can always be inferred without context. A closure passed to a generic function or stored in a variable may need additional type information.

## 15.13 Captures and lifetime behavior

A closure body can refer to names outside its parameter list. The parser records the body as an AST block; closure lifting and capture analysis occur later in semantic analysis and IR lowering.

The IR lowerer contains a lifted-closure path and a loop over the semantic context's lifted closures. This shows that closures are transformed into compiler-managed function representations.

The exact capture-by-value/capture-by-reference rules, mutable capture behavior, and closure lifetime constraints must be established from semantic tests. Do not infer a capture mode solely from the surface syntax.

## 15.14 When to use each abstraction

- Use a generic function when the algorithm is independent of a concrete data type and the type constraints are clear.
- Use a generic structure when the stored value type should be chosen by the caller.
- Use a trait when multiple types must provide a common set of operations.
- Use an enum when a value represents one of a closed set of alternatives.
- Use match when behavior depends on which alternative or value is present.
- Use a closure for a small function value passed to another function or retained for later work.

Choose the simplest form that communicates the data model. Generics, traits, and closures add expressive power, but they also increase the amount of type and lifetime reasoning required.

## 15.15 Generic and match debugging

When a generic or pattern expression fails:

1. Confirm that angle brackets are being parsed as a type-parameter list rather than a comparison expression.
2. Check every type parameter name and bound.
3. Confirm that a where clause names a parameter declared in the same generic list.
4. Verify that each trait name exists and the concrete type implements it.
5. Reduce the match to one literal arm and a wildcard arm.
6. Add payload patterns only after the unit-variant case works.
7. Add guards after the unguarded pattern is valid.
8. Use --dump-ast to inspect the parsed match or closure structure.
9. Add a regression test for the exact generic instantiation or pattern.

### Implementation files for this chapter

- c-compiler/src/parser.c — parse_type_params_ex, parse_trait_bound_list, parse_where_clause, parse_pattern, parse_match_expr, and parse_closure_after_pipes.
- c-compiler/include/ast.h — generic parameter metadata, AST_MATCH, AST_CLOSURE, and ASTPattern.
- c-compiler/src/semantic.c — generic resolution, trait checking, lifetime and closure analysis.
- c-compiler/src/ir.c — generic lowering and lifted closure functions.
- c-compiler/tests/test_compiler.c — generic, pattern, closure, and lifetime regression tests.
