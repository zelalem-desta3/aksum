# Chapter 6 — Bindings, Types, and Function Signatures

**Edition basis:** the 3.0.1 C11 parser and AST declarations. This chapter is intentionally narrower than the older 2.1 language specification. It documents the constructs visible in the current parser's type-description and declaration routines; semantic restrictions are not inferred merely from parser acceptance.

A compiler's parser answers a grammatical question: can this sequence of tokens be represented as a syntax tree? The semantic analyzer answers a different question: are the names, types, scopes, mutability rules, and operations valid? Keep those stages separate when learning AKSUM. A type expression can parse successfully and still fail semantic analysis.

## 6.1 A binding is a name with a declared or inferred type

The C11 parser has a dedicated variable-declaration routine. It records whether the declaration began with TOKEN_KW_VAR, reads an identifier (or a tuple of identifiers), optionally reads a type after a colon, and optionally reads an initializer after an equals sign.

The basic shapes are:

~~~aksum
var count: i64 = 0;
var title: str = "ሰላም";
var inferred = 42;
~~~

The Ge'ez spelling for the mutable-binding keyword is ለውጥ:

~~~aksum
ለውጥ ብዛት: i64 = 0;
ለውጥ ርዕስ: str = "ሰላም";
~~~

A declaration can carry a type annotation, an initializer, or both at the parser level. Whether a declaration without either is legal is a semantic question and should be tested against the current compiler. For portable teaching examples, initialize a local binding and give an explicit type when inference is not the topic.

The parser marks var declarations as mutable. The token table maps let to the same TOKEN_KW_VAR category, so let is a lexical alias for var in this compiler. The Ge'ez spelling ለውጥ maps to the same category.

## 6.2 Constants

The keyword table maps const to TOKEN_KW_CONST and ቋሚ to that same category. The parser handles constants as a separate declaration path from mutable var declarations. Do not describe const as merely another spelling of var: it has a distinct token and should have distinct semantic rules.

~~~aksum
const maximum: i64 = 100;
~~~

Ge'ez keyword form:

~~~aksum
ቋሚ ከፍተኛ: i64 = 100;
~~~

The exact scope, compile-time evaluation rules, and permitted initializer expressions must be documented from the semantic analyzer and its regression tests. In particular, do not promise that every constant is evaluated at compile time unless the compiler explicitly enforces that property.

## 6.3 Primitive type inventory

The AST's DataType enum currently includes the following scalar categories:

| Type category | Parser spelling(s) | Notes |
|---|---|---|
| TYPE_I8 | i8 | Signed 8-bit integer |
| TYPE_I16 | i16 | Signed 16-bit integer |
| TYPE_I32 | i32 | Signed 32-bit integer |
| TYPE_I64 | i64, int, int32, int64, ቁጥር, ኢ32 | The parser currently maps every listed alias to TYPE_I64. |
| TYPE_U8 | u8 | Unsigned 8-bit integer |
| TYPE_U16 | u16 | Unsigned 16-bit integer |
| TYPE_U32 | u32 | Unsigned 32-bit integer |
| TYPE_U64 | u64 | Unsigned 64-bit integer |
| TYPE_USIZE | usize | Unsigned size-oriented integer |
| TYPE_F32 | f32 | 32-bit floating-point category |
| TYPE_F64 | f64, float, double, ነጥብ | 64-bit floating-point category |
| TYPE_STRING | str, string, ጽሑፍ | String category |
| TYPE_CHAR | char, ቁምፊ | Character category |
| TYPE_BOOL | bool, እውነት_ሐሰት | Boolean category |
| TYPE_VOID | void, ባዶ | No-value return/type category |
| TYPE_NEVER | never, ! | Diverging type marker |

**Important compatibility warning:** the parser currently maps the legacy spelling int32 to TYPE_I64, not TYPE_I32. Do not infer a type's width from the spelling of an alias. Prefer the explicit fixed-width spelling i32 when you need a 32-bit signed integer. This is precisely why a serious language reference must be derived from source and tests rather than from suggestive names.

The AST also contains compound categories: arrays, structs, enums, tuples, function types, references, pointers, futures, generic types, and an error type. These are not all primitive machine scalars.

## 6.4 Type names that use Ge'ez

The parser has explicit Ge'ez aliases for selected built-in types:

| Ge'ez type name | Parser category | English canonical spelling |
|---|---|---|
| ቁጥር | TYPE_I64 | i64 |
| ነጥብ | TYPE_F64 | f64 |
| ጽሑፍ | TYPE_STRING | str |
| ቁምፊ | TYPE_CHAR | char |
| እውነት_ሐሰት | TYPE_BOOL | bool |
| ባዶ | TYPE_VOID | void |

These spellings are recognized by the parser's built-in type-name mapper. They are not all reserved lexer keywords: most are ordinary identifier tokens interpreted as type names in a type position. That distinction matters. The word ባዶ is also in the lexer keyword table as the Ge'ez spelling of void, whereas ቁጥር and ጽሑፍ are type-name aliases handled by the parser.

Example:

~~~aksum
func identify(value: ጽሑፍ) -> ቁጥር {
    return 42;
}
~~~

The fragment demonstrates the type aliases, not a promise that the function's name or return behavior is useful. Compile a complete program before relying on any example in a production codebase.

## 6.5 Type annotations

A variable annotation follows the variable name after a colon:

~~~aksum
var port: u16 = 443;
var ratio: f64 = 0.75;
var enabled: bool = true;
var initial: char = 'ሀ';
~~~

Function parameters use the same colon form:

~~~aksum
func multiply(left: i64, right: i64) -> i64 {
    return left * right;
}
~~~

The function parser accepts either a colon or an arrow before the return type. Thus both forms are present in the parser:

~~~aksum
func first(value: i64): i64 {
    return value;
}

func second(value: i64) -> i64 {
    return value;
}
~~~

For a single project, choose one return-type style and use it consistently. This book uses -> in most examples because it visually separates the parameter list from the result type.

## 6.6 Type inference and explicitness

The parser represents an omitted variable annotation as a declaration without a declared type; it does not invent a type merely by reading the declaration. The initializer expression is parsed separately. The semantic analyzer then resolves the type and checks whether the binding is valid.

~~~aksum
var answer = 42;
var greeting = "ሰላም";
~~~

Inference is convenient when the initializer makes the intended type obvious. An explicit annotation is useful at API boundaries, when integer width matters, and when a declaration is intentionally uninitialized (if the semantic rules permit that form).

Do not write examples that depend on undocumented numeric coercions. Use explicit types when passing values between signed and unsigned integers or between integer and floating-point categories.

## 6.7 Arrays and slices in type syntax

The parser recognizes a bracketed type expression. The inner type is parsed recursively. If a semicolon and integer token appear before the closing bracket, the parser records a fixed-size array length.

~~~aksum
[T]
[T; 4]
[i64; 16]
[ቁጥር; 8]
~~~

These forms are type syntax, not array-value syntax. The parser distinguishes the fixed-length form by the semicolon plus integer literal. The precise runtime layout, bounds behavior, initialization rules, and ownership behavior belong to the semantic and backend chapters.

A type such as [T] is represented as an array type without the fixed-size flag in the parser's TypeDesc. Do not automatically equate that parser representation with a particular C pointer or a Rust slice; inspect the semantic and code-generation paths for the exact meaning in a given release.

## 6.8 References and pointers

The parser recognizes reference and pointer type constructors recursively.

A reference begins with ampersand. It may include a lifetime token and the contextual identifier mut before its inner type:

~~~aksum
&i64
&'a i64
&mut i64
&'a mut i64
~~~

A pointer begins with an asterisk. The parser also accepts the contextual identifier mut after the asterisk:

~~~aksum
*i64
*mut i64
~~~

The word mut is not in the reserved keyword table shown in Chapter 5. The parser consumes it contextually when it appears in the relevant type or parameter position.

The AST TypeDesc records whether a reference or pointer is mutable, its inner type, and an optional lifetime name for references. The semantic analyzer contains compatibility checks for references and pointers, including a rule that a mutable expected reference/pointer cannot be satisfied by a non-mutable actual one.

**Safety rule:** parsing a pointer type is not proof that dereferencing it is safe. Pointer validity, lifetime, aliasing, nullability, and unsafe-context rules must be learned from the semantic analyzer and tested examples. Do not use raw pointers in beginner programs.

## 6.9 Tuple types

Parenthesized type syntax is interpreted according to the number of elements:

- An empty pair of parentheses produces the void type.
- One type without a trailing comma is grouping, not a one-element tuple.
- Two or more types produce a tuple type.
- A one-element tuple requires the trailing comma.

~~~aksum
()
(i64)
(i64, str)
(i64,)
(i64, str, bool)
~~~

This behavior comes directly from the parser's tuple-type construction. It is a common source of mistakes when reading or writing type annotations.

## 6.10 Function types

The parser can construct function types from a parameter-type list and a result type. It recognizes a function type introduced by the func keyword, and it also recognizes a parenthesized parameter list followed by an arrow or colon and a result type.

~~~aksum
func(i64, i64) -> i64
(i64, i64) -> i64
(i64, str): bool
~~~

The TypeDesc stores the parameter types and the result type. A function type is a type-level description; it is not the same thing as a function declaration with a body.

## 6.11 Function declarations

A function declaration begins with func (or its lexer aliases fn and ተግባር), then an identifier and a parameter list.

~~~aksum
func add(a: i64, b: i64) -> i64 {
    return a + b;
}
~~~

Ge'ez keyword form:

~~~aksum
ተግባር ድምር(a: ቁጥር, b: ቁጥር) -> ቁጥር {
    ተመለስ a + b;
}
~~~

A function parameter can be marked mut in the parameter position. The parser also accepts a leading ampersand and optional mut before a parameter name, which it uses for reference-style receiver/parameter information. Parameters can have default expressions after an equals sign.

~~~aksum
func configure(mut options: i64) -> i64 {
    return options;
}
~~~

The exact semantic effect of mut on a parameter, default argument evaluation, and reference passing must be checked in the semantic analyzer and tests. The parser's acceptance is not a substitute for those checks.

## 6.12 Function return types and bodyless declarations

The parser initializes a normal function's internal return type to TYPE_I64 and replaces it when it reads an explicit colon or arrow return annotation. A bodyless declaration handled through the allow_bodyless parser path defaults to TYPE_VOID when no result type is specified.

This is an implementation detail with an important teaching consequence: write explicit return types in all public examples. Do not rely on a default that differs between a function definition and an external/bodyless declaration.

The parser allows a bodyless function declaration in the contexts that call parse_function_ex with allow_bodyless enabled. It also recognizes an ellipsis in that path for a variadic declaration. This is not a general claim that ordinary AKSUM functions can be variadic.

## 6.13 Return statements

The return keyword is TOKEN_KW_RETURN; the Ge'ez spelling ተመለስ maps to the same token. A return statement may contain an expression.

~~~aksum
func get_answer() -> i64 {
    return 42;
}
~~~

~~~aksum
ተግባር መልስ() -> ቁጥር {
    ተመለስ ፵፪;
}
~~~

The second fragment combines a Ge'ez function/return keyword, a Ge'ez type alias, and an Ethiopic numeral literal. Its parser and semantic validity should be checked with the compiler release before it is used as a conformance fixture.

## 6.14 Reading the AST

The parser creates AST nodes rather than generating machine instructions while it reads tokens. The public AST enum includes distinct node kinds for:

- Function declarations.
- Variable declarations and assignments.
- Return and defer statements.
- Blocks, conditionals, loops, and switch/match constructs.
- Calls, closures, arrays, tuples, indexing, struct literals, and member access.
- Casts, binary operations, unary operations, and literal values.
- Struct, enum, trait, and implementation declarations.

This distinction is central to compiler architecture. The source text 40 + 2 becomes an expression tree; later semantic analysis assigns types and verifies operations; later lowering converts the validated representation to an intermediate representation and target code.

To inspect a program's parsed structure, use the compiler's advertised AST dump option:

~~~sh
./c-compiler/build/aksum build path/to/program.ኣክ --dump-ast
~~~

Use --dump-tokens first when the tokenization is in doubt. Use --dump-ast when the tokens look right but the grammar grouping is unexpected.

## 6.15 Practical rules for writing reliable declarations

1. Prefer .ኣክ as the source extension for new files.
2. Use explicit fixed-width types for data that crosses an ABI, file, network, or hardware boundary.
3. Do not assume int32 means i32; the current parser maps that alias to i64.
4. Initialize local variables in beginner examples.
5. Use const for values that should not be reassigned; do not treat it as a spelling alias for var.
6. State function return types explicitly.
7. Use parentheses and trailing commas carefully in tuple types.
8. Keep references and pointers out of beginner examples until lifetime and unsafe rules have been studied.
9. Treat parser acceptance, semantic validity, code generation, and successful execution as four separate verification stages.

### Implementation files for this chapter

- c-compiler/include/ast.h
- c-compiler/src/parser.c
- c-compiler/src/semantic.c
- c-compiler/src/lexer.c
- c-compiler/tests/test_compiler.c
