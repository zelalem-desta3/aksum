# Chapter 11 — Memory, Borrowing, Moves, and Resource Cleanup

**Edition basis:** semantic.c, ir.c, parser.c, runtime sources, and end-to-end tests in the AKSUM 3.0.1 C11 compiler.

Memory safety is not established by a type spelling alone. It emerges from the semantic rules, lowering, runtime helpers, and the program's actual behavior. This chapter documents concrete mechanisms visible in the implementation and tests. It does not claim that AKSUM has the same complete formal guarantees as Rust or another language.

## 11.1 Values, bindings, and storage

A variable declaration creates a named binding in a scope. The semantic analyzer records information about the symbol, including its type, mutability, initialization state, move state, borrow counts, and lifetime-related metadata.

The IR lowerer maps local variables to slots and tracks scope depth. It also maintains drop-variable metadata for values that require cleanup. This is why source-level scope boundaries matter: they influence when temporary borrows are released and when resource cleanup is emitted.

The runtime exposes low-level allocation and memory-access helpers. The standard library uses them to implement data structures and strings. Treat those helpers as low-level operations, not as a replacement for ownership discipline.

## 11.2 Mutable and immutable bindings

The lexer maps var, let, and ለውጥ to TOKEN_KW_VAR. The semantic analyzer records a mutable flag for var declarations. The parser handles const declarations separately.

A mutable binding can be reassigned subject to type and borrow checks. A constant binding is intended for a value that should not be reassigned. Use explicit type annotations when the value crosses an API, file, or network boundary.

~~~aksum
ለውጥ ቆጣሪ: ቁጥር = 0;
ቆጣሪ = ቆጣሪ + 1;
ቋሚ መጠን: ቁጥር = 64;
~~~

This is a syntax illustration. Add it to the compiler fixture suite before claiming a particular semantic outcome for every line.

## 11.3 Shared and mutable borrowing

The semantic analyzer's borrow-target routine checks the referenced symbol. The implementation rejects borrowing a moved value. It rejects a mutable borrow of an immutable variable. It also rejects a new mutable borrow when shared borrows or another mutable borrow are active, and rejects a shared borrow while the symbol is mutably borrowed.

The implementation tracks shared-borrow counts and a mutable-borrow flag in the symbol.

Conceptually, the accepted access patterns are:

- Multiple simultaneous shared borrows, provided no mutable borrow conflicts.
- One mutable borrow when there are no shared or mutable borrows.
- No move of a non-Copy value while it is borrowed.

This is a description of the checks present in the semantic implementation, not a promise of a complete formal borrow checker for every possible aliasing pattern.

The parser recognizes reference type forms such as:

~~~aksum
&i64
&mut i64
&'a i64
&'a mut i64
~~~

The lifetime token is recorded in the type description. The word mut is consumed contextually by the parser; it is not a reserved token in the keyword inventory.

## 11.4 Moving a non-Copy value

The semantic analyzer has a maybe_move_expr routine. When an expression is an identifier whose type is classified as non-Copy, the analyzer checks whether the symbol is currently borrowed. If it is borrowed, the move is rejected. Otherwise the symbol is marked moved and the expression is marked as a move-out.

This behavior is not identical to copying an integer. A resource-owning structure may transfer its value from one binding to another. After a move, later use or borrowing of the old binding is rejected by semantic checks.

The compiler's end-to-end tests contain a negative use-after-move case using a structure with a Drop implementation. They also contain a negative move-while-borrowed case. These are executable regression tests in the compiler's own test suite.

## 11.5 Borrowing and lifetime validation

The analyzer tracks borrow origin information and optional lifetime names. When a reference is assigned to a longer-lived binding, it checks whether the borrowed value can outlive the destination. The source contains diagnostics for lifetime mismatches and for borrowed values that do not live long enough.

The analyzer also rejects returning a reference to a local variable from a block. It can promote temporary borrow metadata to an enclosing scope when the source lifetime permits it.

A useful mental model:

- A reference does not own the value it points to.
- The referenced value must remain alive for every use of the reference.
- A mutable reference must not conflict with active shared or mutable borrows.
- A value cannot be moved while a tracked borrow is active.
- A local variable's reference must not escape beyond the local variable's lifetime.

Use explicit lifetimes in advanced API signatures only after reading the compiler's lifetime compatibility rules and tests. The presence of lifetime tokens in the lexer is not proof that every lifetime relation is inferred or checked identically to another language.

## 11.6 Raw pointers and unsafe code

The parser recognizes raw-address syntax beginning with ampersand followed by the contextual identifier raw. It also recognizes an optional mut marker after raw.

~~~aksum
&raw value
&raw mut value
~~~

The word unsafe is contextual in the parser. It can introduce an unsafe block, and the parser also records unsafe function modifiers in relevant declaration contexts. The Ge'ez contextual spelling used by the parser is ያልተጠበቀ.

~~~aksum
unsafe {
    // Raw pointer operations belong in a deliberately reviewed region.
}
~~~

The semantic analyzer tracks unsafe-block depth. Its tests explicitly reject raw pointer dereference outside an unsafe block and reject calling an unsafe function outside an unsafe block. The analyzer also rejects raw-pointer indexing outside unsafe context and detects some known-null dereference/indexing cases.

Unsafe does not mean the compiler stops checking everything. It means some operations require the programmer to uphold additional invariants. Every unsafe block should document:

1. Why the pointer is valid.
2. How long the pointed-to storage remains alive.
3. Which alignment and bounds assumptions are required.
4. Whether aliasing can occur.
5. Whether the memory may be mutated concurrently.
6. Why the operation cannot violate the target ABI or runtime contract.

Never use unsafe to silence a diagnostic without proving these conditions.

## 11.7 Scope exit and Drop

The test suite contains an end-to-end RAII test using a user-defined structure and an implementation of the Drop trait. It checks that resources are dropped in last-in, first-out order when scopes end. It also tests move-out suppression of duplicate cleanup and reassignment cleanup of the previous value.

The IR lowerer tracks drop variables and scope depth. It also tracks deferred statements. These structures are used to emit cleanup in the appropriate control-flow paths.

The regression test demonstrates the following observable order:

- Reassigning a resource-owning variable drops its previous value before replacing it.
- Leaving an inner block drops its remaining owned values in reverse declaration order.
- Leaving the outer function scope drops the remaining outer-scope values.

This behavior is important for file handles, locks, buffers, and other resources. Do not assume every type is automatically resource-owning; the Drop protocol and semantic classification determine which values need cleanup.

## 11.8 Defer and Drop are related but not identical

The parser represents defer as an AST_DEFER statement containing another statement. Drop is a trait-based cleanup mechanism for values tracked by the semantic analyzer and IR lowerer.

Use defer for a specific statement that should be scheduled for later execution, where its exact scope and ordering rules have been verified. Use Drop for type-defined cleanup behavior when the type's ownership lifecycle is the right abstraction.

Do not claim defer and Drop have identical ordering or failure semantics. Read the lowering implementation and run dedicated tests for early return, loop break, continue, and nested scopes before depending on edge cases.

## 11.9 Arrays, indexing, and bounds

The semantic analyzer requires integer indexes for arrays and strings. For fixed-size arrays and constant indexes, it checks negative indexes and indexes outside the declared length. For pointer indexing, it requires an unsafe block and rejects some known-null pointer cases. It rejects indexing a raw void pointer.

The standard string module also contains byte-indexing functions. A byte index is not a Unicode character index. A multi-byte Ge'ez character can occupy more than one byte.

For ordinary application code, prefer safe arrays, strings, and collection APIs. Raw pointer indexing should be restricted to carefully reviewed low-level code.

## 11.10 A memory-safety review checklist

Before merging low-level AKSUM code, review:

- Is every allocated object released or intentionally transferred?
- Can an object be moved while a borrow remains active?
- Can a mutable reference overlap a shared reference?
- Can a reference escape the scope of its referent?
- Are raw pointer operations inside the required unsafe context?
- Are pointer bounds, alignment, and nullability established?
- Can cleanup run twice or be skipped on an early exit?
- Does a Drop implementation release only resources it owns?
- Are shared objects protected from concurrent mutation?
- Are string offsets byte offsets or character offsets?
- Does every failure path release temporary allocations?

## 11.11 What the compiler tests prove—and what they do not

The compiler test suite includes positive and negative end-to-end tests for RAII drop order, move-out behavior, use-after-move rejection, move-while-borrowed rejection, raw-pointer dereference restrictions, unsafe function-call restrictions, and ABI/FFI interactions.

A passing test proves that the tested source and expected result passed under that compiler build and host environment. It does not prove the absence of all memory-safety bugs. Treat the tests as regression evidence, not as a formal proof.

### Implementation files for this chapter

- c-compiler/src/semantic.c — borrow tracking, moves, lifetimes, unsafe checks, and scope analysis.
- c-compiler/src/ir.c — local slots, drop tracking, defer lowering, and cleanup paths.
- c-compiler/src/parser.c — references, pointers, raw addresses, and unsafe syntax.
- c-compiler/runtime/runtime.c — runtime allocation and low-level helpers.
- c-compiler/tests/test_compiler.c — borrow, move, RAII, unsafe, and FFI regression tests.
