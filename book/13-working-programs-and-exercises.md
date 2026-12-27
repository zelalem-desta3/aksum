# Chapter 13 — Working Programs: From First Output to Data Structures

This chapter uses complete source files stored under book/examples. The repository's book verification workflow builds the real C11 compiler, runs the compiler's own test suite, then checks, builds, executes, and compares expected standard output for every example that has a matching .out file.

A printed example and an executable test are different things. The source file is the canonical program; the text here explains it. If an example changes, update the source file and expected output together. CI is the authority for whether the example passes.

## 13.1 The first Ge'ez program: print a greeting

File: book/examples/hello_geez.ኣክ

~~~aksum
ጨምር "std/io";

ተግባር main(): int {
    io_println("ሰላም ኣክሱም");
    ተመለስ 0;
}
~~~

This small program demonstrates several independent language features:

- ጨምር is the Ge'ez import keyword.
- The string identifies the standard-library module.
- ተግባር begins a function declaration.
- main is the entry-point identifier used by this native executable example.
- io_println writes a line to standard output.
- ተመለስ returns the process status.

Expected standard output:

~~~text
ሰላም ኣክሱም
~~~

Build and run from the repository root:

~~~sh
make -C c-compiler
./c-compiler/build/aksum check book/examples/hello_geez.ኣክ
./c-compiler/build/aksum build book/examples/hello_geez.ኣክ -o /tmp/hello-geez
/tmp/hello-geez
~~~

The example's expected output is stored in book/examples/hello_geez.out. The automated workflow compares the program's output byte-for-byte with that file.

## 13.2 Arithmetic with a reusable function: Fibonacci

File: book/examples/fibonacci_geez.ኣክ

~~~aksum
ጨምር "std/io";

ተግባር fibonacci(n: i64) -> i64 {
    ከሆነ (n <= 1) {
        ተመለስ n;
    }
    ለውጥ a: i64 = 0;
    ለውጥ b: i64 = 1;
    ለውጥ i: i64 = 2;
    እስከ (i <= n) {
        ለውጥ next: i64 = a + b;
        a = b;
        b = next;
        i += 1;
    }
    ተመለስ b;
}

ተግባር main(): int {
    io_println(__ak_i_to_str(fibonacci(10)));
    ተመለስ 0;
}
~~~

This program demonstrates a function with a typed parameter and result, a conditional base case, mutable local variables, a while loop, arithmetic, assignment, and integer-to-string conversion.

The loop maintains the invariant that a and b hold adjacent Fibonacci values. Each iteration computes the next value before shifting the pair forward. The function returns the tenth Fibonacci value under the sequence convention F(0)=0 and F(1)=1.

Expected output:

~~~text
55
~~~

The program intentionally uses an iterative algorithm. It avoids the repeated work of a naive recursive Fibonacci implementation and is easier to reason about when inspecting generated loops.

## 13.3 UTF-8 bytes are not Ge'ez characters

File: book/examples/string_utf8_geez.ኣክ

~~~aksum
ጨምር "std/io";
ጨምር "std/str";

ተግባር main(): int {
    ለውጥ word: ጽሑፍ = "ሰላም";
    io_println(__ak_i_to_str(str_byte_len(word)));
    io_println(__ak_i_to_str(str_char_len(word)));
    ተመለስ 0;
}
~~~

The program calls two deliberately different standard-library functions:

- str_byte_len counts UTF-8 bytes.
- str_char_len calls the runtime character-length operation.

The string contains three Ethiopic characters. In UTF-8, each character in this word occupies three bytes, so the expected byte length is nine and the character length is three.

Expected output:

~~~text
9
3
~~~

This example is a practical reason to avoid using byte offsets as if they were character positions. If a program slices a UTF-8 string at an arbitrary byte offset, it may split a multi-byte character.

## 13.4 A dynamic vector

File: book/examples/vector_geez.ኣክ

~~~aksum
ጨምር "std/io";
ጨምር "std/collections";

ተግባር main(): int {
    ለውጥ values = vec_new();
    vec_push(values, 10);
    vec_push(values, 20);
    vec_push(values, 12);
    io_println(__ak_i_to_str(vec_len(values)));
    io_println(__ak_i_to_str(vec_get(values, 2)));
    vec_free(values);
    ተመለስ 0;
}
~~~

The program allocates an empty vector, appends three integer-sized values, reads the vector length, reads the element at index two, releases the vector, and exits.

Expected output:

~~~text
3
12
~~~

The explicit vec_free call is important. The collection implementation allocates a vector header and a separate data buffer. Releasing only the header would leave the backing buffer allocated.

The current vector API in std/collections stores 8-byte elements. Treat it as an integer/pointer-sized collection, not as a generic type-safe container for arbitrary inline AKSUM structures.

## 13.5 A minimal return-value program

File: book/examples/return_geez.ኣክ

~~~aksum
ተግባር main(): int {
    ለውጥ ቁጥር: i64 = 40 + 2;
    ተመለስ ቁጥር - 42;
}
~~~

The expected process exit status is zero and the program prints nothing. This isolates parsing, type checking, arithmetic, code generation, and process return behavior without depending on standard output.

The English-keyword equivalent is stored in book/examples/return_english.ኣክ. Both files are compiled and executed by the book verification script.

## 13.6 Reproducing the book's example checks

From the repository root:

~~~sh
make -C c-compiler clean all
make -C c-compiler test
bash book/verify-examples.sh
~~~

The script performs these operations for every .ኣክ file in book/examples:

1. Prints the compiler version.
2. Runs aksum check.
3. Builds a native executable.
4. Executes the program.
5. If a sibling .out file exists, compares captured stdout with the expected output using diff.
6. Fails immediately if any command, program, or output comparison fails.

The GitHub Actions workflow performs the same sequence on Ubuntu 24.04 after building the actual C11 compiler. It also runs the compiler's own C test suite.

## 13.7 How to add a new book example

Use this process for every future example:

1. Create a source file under book/examples with the canonical .ኣክ extension.
2. Prefer a complete program with main when the example is intended to execute.
3. Write Ge'ez keyword examples where the lexer supports the corresponding spelling.
4. Add a sibling .out file if the program prints output.
5. Run the exact verification script locally or in CI.
6. If the example fails, fix the source or compiler before publishing it as a working example.
7. Record any target-specific limitation beside the example.
8. Link the program from the relevant chapter.

Do not write “tested” next to an example simply because it looks syntactically plausible. A test result must identify the compiler version and the source commit that produced it.

### Example files

- book/examples/hello_geez.ኣክ
- book/examples/fibonacci_geez.ኣክ
- book/examples/string_utf8_geez.ኣክ
- book/examples/vector_geez.ኣክ
- book/examples/return_geez.ኣክ
- book/examples/return_english.ኣክ
- book/verify-examples.sh
- .github/workflows/book-examples.yml
