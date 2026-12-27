# Chapter 10 — The Standard Library: Modules and Everyday APIs

**Edition basis:** the files currently present under lib/std in the AKSUM repository. The directory contains 24 source modules in this checkout. This inventory is based on the actual directory and module headers, not on an older specification's module count.

The standard library is written in AKSUM source and imported through the module system. A standard-library function is not magic merely because its name begins with a familiar prefix. Some functions are implemented in AKSUM; others call compiler-provided runtime intrinsics or operating-system syscalls. Read the module source when ownership, blocking behavior, platform requirements, or error conventions matter.

## 10.1 The current module inventory

The current lib/std directory contains these 24 modules:

| Module | Purpose stated by its source header |
|---|---|
| arena | Bump-pointer arena allocation and fixed-size block pools |
| async | Linux epoll reactor, listeners, and buffered asynchronous TCP connections |
| bytes | Binary byte buffers, endian codecs, and hexadecimal encoding |
| cli | Declarative command-line parser for flags, options, subcommands, and positional arguments |
| collections | Dynamic vectors, string-keyed hash maps, and integer sets |
| compress | Lossless RLE/LZ77 compression and Adler-32/CRC-32 checksums |
| core | Runtime helpers, assertions, process information, environment variables, and panic support |
| crypto | SHA-256 hashing and hexadecimal encoding utilities |
| csv | RFC 4180 CSV parsing and formatting |
| db | File-backed key-value and relational table database, transactions, and connection pooling |
| fs | Native Linux syscall filesystem and path utilities |
| gui | Retained-mode terminal UI, UTF-8/Ethiopic cell helpers, ANSI rendering, and native text shaping |
| http | HTTP/1.1 router, request/response context, middleware, and server loop |
| io | Standard input/output/error and file-descriptor I/O |
| json | Recursive-descent JSON parser and escaped serializer |
| log | Structured leveled logging |
| math | Integer and floating-point mathematical functions |
| net | Native Linux TCP/UDP sockets and HTTP/1.1 helpers |
| process | Native Linux process creation, pipes, waiting, and stdout capture |
| rand | SplitMix64 pseudorandom generator and OS entropy seeding |
| str | UTF-8/byte-level string operations, parsing, formatting, and string builder |
| sync | Threads, atomics, futex mutexes, read/write locks, condition variables, wait groups, channels, and thread pool |
| test | Lightweight unit-testing helpers |
| time | Monotonic/realtime clocks and nanosecond sleep through Linux syscalls |

This inventory is a snapshot of the source tree. A future release may add, rename, or remove modules. The book's release process must compare this table with the actual lib/std directory and update it.

## 10.2 Importing a standard-library module

The parser accepts an import followed by a string literal or identifier. Standard modules conventionally use the std/ prefix.

~~~aksum
import "std/io";
import "std/str";
~~~

The Ge'ez keyword form is also recognized:

~~~aksum
ጨምር "std/io";
ጨምር "std/str";
~~~

The module resolver removes the std/ prefix when searching the discovered standard-library directory. The compiler can locate the standard library through explicit configuration, AKSUM_STD_DIR, AKSUM_HOME, paths relative to the compiler executable, and conventional installation locations.

If the compiler reports that std/io cannot be resolved, check the installation and standard-library path before changing the import spelling. The --no-stdlib option deliberately disables standard-library auto-resolution.

## 10.3 Input and output: std/io

The current io.ak source imports std/str and defines these public-facing routines:

| Function | Signature | Behavior visible in source |
|---|---|---|
| io_write_fd | (fd: int, s: str) -> int | Writes a string to a file descriptor, looping over partial writes |
| io_print | (s: str) -> void | Writes to file descriptor 1 |
| io_println | (s: str) -> void | Writes the string and a line feed to file descriptor 1 |
| io_eprint | (s: str) -> void | Writes to file descriptor 2 |
| io_eprintln | (s: str) -> void | Writes the string and a line feed to file descriptor 2 |
| io_read_fd | (fd: int, max_bytes: int) -> str | Reads up to the requested number of bytes |
| io_read_line | () -> str | Delegates to the runtime read_line helper |

Example shape:

~~~aksum
import "std/io";

func main(): int {
    io_println("ሰላም ኣክሱም");
    return 0;
}
~~~

This example is a source-level illustration. It is not part of the executable fixture set until it is added there and passes CI. The I/O implementation calls low-level syscall helpers. The current source uses Linux syscall numbers and file-descriptor conventions, so do not assume identical behavior on every advertised compiler target.

## 10.4 Strings: std/str

The string module deliberately exposes both character-oriented and byte-oriented operations.

Important functions visible in str.ak include:

| Function | Purpose |
|---|---|
| str_byte_len | Return the UTF-8 byte length |
| str_char_len | Return the language/runtime character length |
| str_byte_at | Read a byte at a byte offset |
| str_from_bytes | Construct a string from a byte range |
| str_from_byte | Construct a string from one byte |
| str_eq | Compare strings |
| str_concat | Concatenate strings |
| str_slice_bytes | Slice using byte offsets |
| str_find / str_find_from | Search for a substring |
| str_contains | Test substring membership |
| str_starts_with | Test a prefix |
| str_ends_with | Test a suffix |
| str_trim | Trim ASCII whitespace |
| str_to_upper / str_to_lower | Convert ASCII letter case |
| sb_new | Create a string builder |
| sb_append | Append a string to a builder |
| sb_append_int | Append an integer representation |
| sb_to_str / sb_finish | Produce a string from a builder |
| sb_free | Release builder storage |
| str_replace | Replace occurrences of a substring |
| str_split | Split a string into parts |

### Bytes are not characters

A UTF-8 string may contain a character represented by multiple bytes. Therefore, str_byte_len and str_char_len answer different questions. Byte slicing can cut through a multi-byte sequence if the caller chooses an arbitrary offset. Use character-aware iteration or validated UTF-8 boundaries when working with human text.

The current str_trim implementation checks ASCII space, tab, line feed, and carriage return. Do not assume it trims every Unicode whitespace character. Likewise, the upper/lower conversion routines shown in the source operate on ASCII byte ranges; they are not full Unicode case-folding algorithms.

For Ge'ez text, preserve the original bytes unless you have a specific Unicode-aware transformation and tests for it.

## 10.5 Math: std/math

The current math module includes integer helpers such as:

- math_abs_i
- math_min_i and math_max_i
- math_clamp_i
- math_gcd
- math_pow_i

It also includes floating-point helpers such as:

- math_pi and math_e
- math_abs_f
- math_sqrt
- math_f_to_i and math_i_to_f
- math_floor, math_ceil, and math_round
- math_pow_f
- math_sin and math_cos

Some routines are implemented directly in AKSUM; others delegate to compiler runtime helpers such as __ak_sqrt or numeric conversion intrinsics. Review the source before assuming a function uses a system libm implementation or provides a particular precision guarantee.

## 10.6 Collections: std/collections

The current collection module provides a dynamic vector, a string-keyed open-addressed hash map, and integer-set functionality.

Visible vector API:

| Function | Purpose |
|---|---|
| vec_new | Allocate an empty vector |
| vec_len | Return the element count |
| vec_push | Append an integer-sized element |
| vec_get | Read an element by index |
| vec_set | Replace an element by index |
| vec_pop | Remove and return the last element |
| vec_clear | Set the logical length to zero |
| vec_free | Release vector storage |
| svec_push / svec_get | Convenience operations for string pointers |

The vector source documents a 24-byte header containing a data pointer, length, and capacity. The data region stores 8-byte elements. The vector grows its capacity when it fills.

Visible string-map API includes:

- smap_new
- smap_len
- smap_set
- smap_has
- smap_get
- smap_remove
- smap_keys
- smap_set_str

The map source documents an open-addressed bucket table with state, key pointer, and integer value fields. Its hash routine is FNV-1a over string bytes.

**Ownership warning:** these APIs use integer values and pointer-shaped integers internally. A pointer returned from a helper is not automatically a separately owned string object. Study the allocation and free paths before storing pointers, returning them from functions, or sharing them across threads.

## 10.7 Binary data: std/bytes

The bytes module describes binary buffers with byte-level operations and little-endian/big-endian integer codecs. It is the appropriate module family for network protocols, file formats, and binary serialization where a string's text semantics are not desired.

When using binary codecs, specify the external format explicitly:

- Field width.
- Byte order.
- Signedness.
- Alignment or padding.
- Whether a field is text or arbitrary binary data.
- Length and bounds checks.

Never serialize a native in-memory structure by dumping its bytes unless the ABI and layout are intentionally part of the format.

## 10.8 JSON and CSV

The json module describes a recursive-descent JSON parser and escaped JSON serializer. The csv module describes RFC 4180 parsing and formatting.

Use JSON for structured configuration and API payloads. Use CSV for tabular interchange. Neither format should be parsed with naive string splitting: quoted values, escapes, delimiters inside values, and line endings require a real parser.

The module headers establish the intended feature area. For exact public function names, ownership, error representation, and limits, inspect the module source and its tests for the compiler version you ship.

## 10.9 Filesystem, network, HTTP, and process modules

The fs, net, http, process, async, and time module headers explicitly describe native Linux syscall-based behavior or Linux-specific mechanisms such as epoll.

This is an important platform boundary. The compiler may advertise multiple output targets, but a standard-library module that directly uses Linux syscalls is not automatically portable to Windows, WebAssembly, or bare metal.

Before using one of these modules on a target:

1. Inspect the module's imports and runtime intrinsic calls.
2. Check whether the target runtime implements those intrinsics.
3. Compile for the exact target.
4. Run the result in the actual target environment.
5. Record the result as a target-specific test.

Do not describe a Linux-only API as cross-platform simply because the compiler can emit a binary for another target.

## 10.10 Cryptography and randomness

The crypto module header identifies RFC 6234 SHA-256 and hexadecimal encoding utilities. A hash is not encryption and does not provide confidentiality. Use a hash for integrity identifiers or digest calculations; use a reviewed authenticated-encryption design when confidentiality and integrity are required.

The rand module provides a SplitMix64 pseudorandom generator and an OS entropy seeding path using /dev/urandom. A fast PRNG is useful for simulation and non-security randomized behavior, but the exact cryptographic suitability of an API must be established from its implementation and security review. Do not use a non-cryptographic generator for passwords, keys, session tokens, or security-sensitive nonces.

## 10.11 Concurrency and asynchronous networking

The sync module header lists OS threads, atomics, futex mutexes, read/write locks, condition variables, wait groups, bounded channels, and a thread pool. The async module describes a Linux epoll reactor and buffered asynchronous TCP connections.

Concurrency introduces lifetime and shared-state obligations. Before using these APIs, establish:

- Who owns the shared data.
- Which thread may mutate it.
- How a thread is stopped and joined.
- How errors propagate.
- Whether a queue is bounded and what happens when full.
- Whether cancellation and shutdown release all resources.
- Which operations are safe from callbacks or event-loop contexts.

The module header alone does not prove a memory model or guarantee race freedom. Use the module's implementation and stress tests to document those details.

## 10.12 Testing with std/test

The test module header describes lightweight unit-testing helpers for native AKSUM test suites. The source exposes a test-suite start function and assertion-style helpers.

A test should have one clear purpose, deterministic inputs, and an observable pass/fail result. For tests that involve files, networking, time, or concurrency, isolate external resources and ensure cleanup occurs even on failure.

The repository's C compiler test suite and AKSUM standard-library tests are different layers. A successful compiler unit-test run does not prove every standard-library API is correct on every platform.

## 10.13 Reading the library source as documentation

The canonical source for a module is its file under lib/std. For a release-quality API reference, each exported function should have:

1. Exact signature.
2. Parameter meaning and valid range.
3. Return value and error convention.
4. Ownership and lifetime behavior.
5. Blocking or asynchronous behavior.
6. Platform requirements.
7. A minimal Ge'ez-first example.
8. A negative/boundary test.
9. A source/test reference tied to the release commit.

This chapter is an inventory and orientation, not a replacement for the function-by-function reference. The next expansion pass should add detailed API pages, starting with io, str, collections, fs, json, net, and test, then documenting each remaining module.

### Implementation files for this chapter

- lib/std/ — current module inventory.
- lib/std/io.ak
- lib/std/str.ak
- lib/std/math.ak
- lib/std/collections.ak
- lib/std/bytes.ak
- lib/std/json.ak
- lib/std/csv.ak
- lib/std/crypto.ak
- lib/std/fs.ak
- lib/std/net.ak
- lib/std/http.ak
- lib/std/sync.ak
- lib/std/async.ak
- lib/std/test.ak
