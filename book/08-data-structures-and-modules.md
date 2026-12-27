# Chapter 8 — Structures, Enumerations, Traits, and Modules

**Edition basis:** parser.c and module.c in the AKSUM 3.0.1 C11 compiler.

This chapter separates three facts that are often confused:

1. A word may be recognized as a keyword by the lexer.
2. The parser may or may not implement a declaration form using that keyword.
3. The semantic analyzer and backend may impose further restrictions after parsing.

For example, the 3.0.1 lexer recognizes the word union and the Ge'ez spelling ጥምረት as TOKEN_KW_UNION. The parser source inspected for this edition has no TOKEN_KW_UNION declaration branch and the AST enum has no union-declaration node. Therefore this book does not teach union declarations as a supported language feature merely because the lexer recognizes the word. This is a deliberate source-accuracy rule.

## 8.1 Structures: named records with typed fields

The parser handles TOKEN_KW_STRUCT by calling parse_struct_decl. It reads a structure name, optional generic type parameters and bounds, then a brace-delimited list of fields. Each field has an identifier and may have a type annotation after a colon. In the parser implementation, a field without an explicit annotation is initially represented with the default internal i64 type.

A basic record shape is:

~~~aksum
struct Student {
    id: i64,
    name: str,
    active: bool
}
~~~

The Ge'ez keyword spelling is መዋቅር:

~~~aksum
መዋቅር ተማሪ {
    id: ቁጥር,
    name: ጽሑፍ,
    active: bool
}
~~~

The field names in these examples remain ordinary identifiers. A Ge'ez keyword is not required to make the language Ge'ez-first; identifiers, comments, and string contents can also contain Ge'ez text.

The parser accepts comma or semicolon separators between fields. Prefer commas in new examples because they are visually consistent with parameter and list syntax.

## 8.2 Field visibility markers

The structure parser recognizes contextual identifiers pub/ይፋ and private/ግል when they appear before a field name in the expected position. These words are not entries in the reserved keyword table; the parser consumes them contextually.

~~~aksum
struct Account {
    pub id: i64,
    private balance: i64
}
~~~

The AST records field visibility flags. The semantic analyzer determines what code may access a field. Do not infer the complete module privacy model from the parser flags alone.

## 8.3 Structure layout attributes

The structure parser receives metadata for packed layout, C representation, and alignment. The top-level parser collects attributes before dispatching to a structure declaration. The AST records:

- Whether the structure is packed.
- Whether it uses the C representation marker.
- An explicit alignment value.

These options are ABI-sensitive. A structure used across a C boundary must have a documented field order, size, alignment, and calling convention. Never assume that a normal AKSUM structure has the same layout as a C struct.

The exact attribute spellings and validation rules should be read from the attribute parser, semantic analyzer, and ABI tests for the compiler release. This chapter intentionally does not invent an attribute syntax example without having the full attribute parser and test case in view.

## 8.4 Enumerations and variants

The parser handles TOKEN_KW_ENUM through parse_enum_decl. It reads the enum name, optional generic parameters and bounds, then a brace-delimited list of variant identifiers. A variant may have a parenthesized payload type list.

~~~aksum
enum NetworkState {
    Offline,
    Connecting,
    Online,
    Failed(i64)
}
~~~

The Ge'ez keyword form is መረጃ:

~~~aksum
መረጃ የአውታረመረብሁኔታ {
    ከመስመርውጭ,
    በመገናኘትላይ,
    በመስመርላይ,
    አልተሳካም(ቁጥር)
}
~~~

The parser stores variant names and their optional payload type descriptions. It does not, by itself, prove a particular memory layout or numeric discriminant policy. Those details belong to semantic analysis and code generation.

### Payload variants

A payload variant contains types in parentheses:

~~~aksum
enum Result {
    Success(i64),
    Failure(i64, str)
}
~~~

The parser records the number and types of payload elements. This is structurally different from a variant with no payload. Pattern matching and construction syntax must be checked against the expression parser and semantic tests before relying on a particular form.

## 8.5 Traits

The word trait is recognized contextually by the parser as an identifier, not as a TOKEN_KW_* reserved token. The Ge'ez spelling shown in parser diagnostics and contextual matching is ባህሪ.

A trait declaration contains associated type names and bodyless function signatures:

~~~aksum
trait Printable {
    type Output;
    func print(self) -> Output;
}
~~~

The parser's trait routine accepts optional pub/ይፋ before members, associated type declarations introduced by the type keyword, and function signatures parsed through the bodyless function path.

This is a syntax-level interface declaration. Whether a type satisfies a trait, whether associated types resolve, and which method calls are legal are semantic-analysis questions.

## 8.6 Implementation blocks

The parser recognizes impl as a contextual identifier and parses an implementation block. It supports an inherent implementation for a target type and a trait implementation form with a for separator.

~~~aksum
impl Student {
    func is_active(self) -> bool {
        return self.active;
    }
}
~~~

A trait implementation has the general parser shape:

~~~aksum
impl Printable for Student {
    func print(self) -> str {
        return self.name;
    }
}
~~~

These are syntax illustrations, not certified working programs. Method receiver semantics, self borrowing, associated types, trait conformance, and method resolution require semantic verification.

The parser also records method modifiers such as visibility, inline, and unsafe when those contextual words occur in the expected position. These modifiers are not automatically reserved words throughout the language.

## 8.7 Imports: source-level declaration

The parser accepts import followed by either a string literal or an identifier. The import value is stored in the program AST. The module loader then resolves and loads the imported source file recursively.

~~~aksum
import "models/student";
import "std/io";
~~~

Ge'ez keyword spelling:

~~~aksum
ጨምር "models/student";
ጨምር "std/io";
~~~

The quoted string is a module specification, not an arbitrary shell path. The loader tries a defined set of file names and directories.

## 8.8 Module resolution order

The current module resolver tries import candidates in this order:

1. Relative to the directory containing the importing source file.
2. Relative to the entry source file's directory.
3. Each additional include directory supplied to the module search configuration.
4. The discovered standard-library directory, unless standard-library resolution is disabled.
5. The project root.
6. The project's src directory.
7. Package paths under .aksum/pkgs, including package src/lib and lib layouts.
8. Workspace-root fallbacks when a workspace root is configured.

For a source specification such as models/student, the resolver checks the exact candidate and then extensions in this order:

- .ኣክ
- .ak
- .aks
- .aksum
- .አክ

It also checks module-directory conventions such as models/student/mod.ኣክ and models/student/lib.ኣክ, with legacy .ak forms included.

**New-project convention:** use .ኣክ and keep source modules under a clear project directory. The compiler may accept older extensions for compatibility, but the book's canonical examples should use the Ge'ez extension.

## 8.9 Recursive loading, duplicate imports, and cycles

The module loader recursively loads each imported file. It maintains two path lists:

- An active list for the current recursion stack.
- A loaded list for modules that have already been processed.

If a canonical path is already active, the loader reports a circular import. If a canonical path is already loaded, it avoids loading the same file again.

This is a graph traversal, not textual copy-and-paste. After loading, the module loader merges declarations into a combined program AST while retaining source-module identity information.

A practical module layout:

~~~text
project/
  aksum.toml
  src/
    main.ኣክ
    models/
      student.ኣክ
    services/
      report.ኣክ
~~~

The exact project root and entry-file conventions are also affected by the manifest and compiler invocation. Use the project creation command for a release-matched template rather than assuming every directory layout is automatically discovered.

## 8.10 Standard-library discovery

The module resolver can find the standard library through configured and environment-based locations. The source checks:

- An explicit standard-library directory in the module search configuration.
- AKSUM_STD_DIR.
- AKSUM_HOME with std or lib/std subdirectories.
- Paths relative to the running compiler executable.
- Conventional installation directories such as /usr/lib/aksum/std.

The compiler CLI also advertises -I and --std-dir for additional module or standard-library search paths. When an import fails, run the compiler's doctor command and verify the installation path before rewriting source code.

## 8.11 Workspace boundaries

The module resolver includes workspace-root checks. When a workspace root is configured, it restricts imports to paths within that root, with a controlled allowance for standard-library files imported from within the standard-library tree.

This is a security-relevant design point: module lookup is not only about finding a matching file; it also decides whether the resolved path is permitted. Avoid recommending arbitrary absolute imports or bypasses. Use the project and workspace configuration intentionally.

## 8.12 The union keyword: recognized but not documented as a declaration

The lexer maps union and ጥምረት to TOKEN_KW_UNION. However, in the parser source inspected for AKSUM 3.0.1, top-level declarations include functions, structures, enums, traits, implementation blocks, aliases, and imports; no TOKEN_KW_UNION branch was found. The AST declaration kinds likewise do not include a union declaration node.

Therefore:

- The lexer recognizes the spelling.
- The current parser path inspected here does not establish a supported union declaration.
- This book does not publish a union declaration example as working AKSUM syntax.
- If union support is added later, the compiler should add parser, semantic, backend, and regression tests before this chapter is changed.

This distinction is essential to the credibility of a language reference. A token table is not a complete grammar.

## 8.13 Module and data-structure debugging

When a structure, enum, trait, or import fails:

1. Run aksum version and record the exact version.
2. Run aksum check on the entry file.
3. Confirm every imported path exists with the exact .ኣክ spelling.
4. Check whether the imported module imports another module that creates a cycle.
5. Check the module search order and standard-library path.
6. Use --dump-tokens to confirm keywords and punctuation.
7. Use --dump-ast to inspect declarations and their grouping.
8. Reduce the issue to one declaration and one import.
9. Add a compiler regression test for a newly supported construct.

### Implementation files for this chapter

- c-compiler/src/parser.c — structure, enum, trait, impl, and import parsing.
- c-compiler/src/module.c — module resolution, recursive loading, cycle detection, and AST merging.
- c-compiler/include/ast.h — declaration AST nodes and type descriptions.
- c-compiler/src/semantic.c — type, visibility, trait, and name validation.
- c-compiler/tests/test_compiler.c — compiler regression tests.
