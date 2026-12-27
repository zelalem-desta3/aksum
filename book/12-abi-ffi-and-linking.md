# Chapter 12 — C Interoperability, ABI, Object Files, and Linking

**Edition basis:** the C11 compiler's end-to-end FFI tests and native object/linker implementation. This chapter documents behaviors exercised by the compiler's tests; it is not a substitute for the target platform's ABI specification.

Interoperability is where source-level types meet machine-level contracts. A function can be perfectly valid AKSUM code and still be unsafe to call from C if the two sides disagree about field layout, integer width, symbol name, calling convention, pointer representation, or ownership.

## 12.1 The ABI is a contract, not a type alias

An application binary interface defines how separately compiled code communicates. Relevant parts include:

- Calling convention and register/stack argument placement.
- Return-value representation.
- Integer and floating-point widths.
- Structure layout, alignment, and padding.
- Pointer size and representation.
- Symbol names and visibility.
- Object-file format and relocation rules.
- Dynamic-library naming and loading conventions.

Do not infer ABI compatibility from two languages using the same word for a type. For example, AKSUM's parser maps some legacy aliases to internal types in ways that are not obvious from their spelling. Use explicit fixed-width types and verify the generated C header.

## 12.2 C-compatible structure layout

The compiler test suite uses the repr(C) attribute on a structure and generates a C header from the AKSUM AST.

~~~aksum
@repr(C)
struct PairC {
    a: i64,
    b: i64,
}
~~~

The C test host includes the generated header, constructs a PairC value, and passes its address to an exported AKSUM function. The test expects the C and AKSUM sides to agree on the field layout.

A C representation marker is not decorative. It tells the compiler that the structure is intended to follow the C ABI layout rules implemented for the target. Validate layout on every target you support; a test on x86-64 Linux does not prove Windows or AArch64 compatibility.

## 12.3 Exporting AKSUM functions

The compiler's FFI test exercises both a default exported symbol and an export with an explicit external name.

~~~aksum
@export
func ak_sum_pair(p: *PairC) -> i64 {
    unsafe {
        return p.a * 10 + p.b;
    }
}

@export("ak_lerp")
func lerp(a: f64, b: f64, t: f64) -> f64 {
    return a + (b - a) * t;
}
~~~

The first function exports under its declared name. The second exposes the external symbol name ak_lerp even though the AKSUM source function is named lerp.

The test suite builds a shared object and a generated C header. It compiles a C host program with GCC, links the host against the AKSUM shared library, and runs the host. The C host checks that the structure function returns 47 for the pair {4, 7}, and that the interpolation function returns 12.5 for the selected inputs.

That is stronger evidence than a parser-only test: it crosses the language boundary, compiles a real C caller, links a real shared library, and checks runtime values.

## 12.4 Calling C functions from AKSUM

The parser accepts an extern C block containing function declarations:

~~~aksum
ውጭ "C" {
    func c_mul_add(a: i64, b: i64, c: i64) -> i64;
    func c_hypot2(a: f64, b: f64) -> f64;
}
~~~

The compiler test builds a C object file containing those functions, then compiles and links an AKSUM program with that object as an extra input.

The test calls the C functions inside an unsafe block. The semantic analyzer rejects an extern C call made outside an unsafe block in a negative regression test. Treat FFI calls as unsafe until the compiler's documented safety model says otherwise.

A C function declaration must match the actual C function's parameter and return types. If a pointer is passed, the caller must ensure that the pointed-to object is valid and correctly laid out for the duration of the call.

## 12.5 Variadic C functions

The FFI tests also declare C variadic functions such as printf using an ellipsis in an extern C declaration:

~~~aksum
extern "C" {
    func printf(fmt: *u8, ...) -> i32;
}
~~~

A variadic C call has additional ABI rules, including default argument promotions and format-string contracts. A mismatch between a format specifier and the actual argument type can corrupt output or cause undefined behavior in the C library. Use variadic functions only when the C API requires them and the exact ABI contract is understood.

## 12.6 Calling libc and libm

The end-to-end tests exercise calls to C library functions including printf, fflush, and cos. The test verifies the output string c=9:1.0 and a zero process exit status.

This demonstrates that the tested Linux native backend can resolve and call those dynamic-library symbols in the tested environment. It does not mean every libc or libm symbol is automatically available on every target.

Use the system headers and documentation for the host library as the authoritative C declaration. Keep the AKSUM extern declaration in sync with it.

## 12.7 Static objects, archives, and the linker

The test suite also covers separately compiled AKSUM object files and static archives:

1. Compile an AKSUM source module into a relocatable object.
2. Read the object back and inspect its exported symbol.
3. Package an object into a static archive.
4. Read the archive members back.
5. Link an AKSUM caller with the archive and runtime object.
6. Execute the final static executable and check its result.
7. Verify that duplicate symbols and undefined symbols are rejected.

The repository implements ELF object writing, archive reading/writing, symbol lookup, relocation processing, and a native linker path. These components are independent of the parser: they operate on object-level representations and symbols.

The command-line tool also advertises object and archive workflows. Always inspect the resulting artifact with tools such as file, readelf, nm, and objdump on a compatible host. Do not assume that a successful file write proves a valid object format.

## 12.8 Symbol visibility and external names

The FFI test uses @export and @export("ak_lerp"). Other compiler attributes and flags can affect symbol naming, visibility, sections, and linkage. The exact set of supported attributes must be documented from the parser, semantic checks, code generator, and tests for the release.

A stable library API should explicitly decide:

- Which functions are public to C.
- Which names are stable external symbols.
- Which structures have C representation.
- Which types are opaque handles.
- Who allocates and frees returned memory.
- Whether strings are borrowed or owned.
- How errors are reported.
- Whether callbacks may re-enter AKSUM code.
- Whether calls are thread-safe.

Avoid exporting internal structures whose layout may change between compiler releases.

## 12.9 Freestanding and bare-metal output

The compiler test suite includes a freestanding ELF test. It constructs a program with an _start entry function, uses a low-level syscall helper inside unsafe code, emits a freestanding executable, runs it, and checks both the output bytes and process exit status.

The test also builds a minimal main function in freestanding mode and verifies the exit code.

Freestanding compilation differs from an ordinary hosted application. There may be no standard C runtime startup, no hosted libc, and no normal process initialization. The program must satisfy the selected target's entry and runtime contract.

Do not copy a Linux syscall number or register convention into another target. System calls are operating-system and architecture specific.

## 12.10 A safe FFI design checklist

Before exposing or calling a C ABI:

1. Confirm the target triple and ABI.
2. Use fixed-width integer and floating-point types.
3. Mark C-layout structures explicitly where required.
4. Generate and inspect the C header.
5. Compile a small C host against that header.
6. Check structure size, alignment, and field offsets.
7. Verify exported symbol names with nm or readelf.
8. Match every extern declaration to the C header.
9. Put calls in the required unsafe context.
10. Define memory ownership and string lifetime at the boundary.
11. Test error paths and null pointers.
12. Run the test on every supported target/host combination.
13. Record the compiler commit and output artifact hashes.

## 12.11 What is proven by the current FFI tests

The current C compiler test suite contains executable cases for:

- Generating a C header from an AKSUM program.
- Exporting a C-layout structure and AKSUM functions in a shared library.
- Calling the shared library from a GCC-compiled C host.
- Compiling C source to an object and linking it into an AKSUM executable.
- Calling libc and libm functions through extern C.
- Rejecting an extern C call outside an unsafe block.
- Creating and reading ELF relocatable objects.
- Creating and reading static archives.
- Detecting duplicate and undefined symbols.
- Building and running freestanding ELF programs.

These are concrete test cases for the compiler's current native Linux path. They are not a universal certification of all ABI combinations or all external libraries.

### Implementation files for this chapter

- c-compiler/src/parser.c — extern blocks, export attributes, and C declarations.
- c-compiler/src/semantic.c — unsafe-call and FFI semantic checks.
- c-compiler/src/codegen_elf64.c — ELF64 native code generation and shared output.
- c-compiler/src/codegen_header.c — C header generation.
- c-compiler/src/elf_obj.c and c-compiler/src/elf64.c — object format and relocations.
- c-compiler/src/elf_ar.c — static archive support.
- c-compiler/src/linker.c — symbol resolution and native linking.
- c-compiler/tests/test_compiler.c — FFI, object, archive, dynamic-link, and freestanding tests.
