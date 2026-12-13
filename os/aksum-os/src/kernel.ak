/// AKSUM OS bare-metal kernel entry logic.
///
/// Compiled by the AKSUM native compiler in freestanding relocatable-object
/// mode. The architecture entry shim calls aksum_fn_kernel_main using the
/// System V AMD64 ABI. No standard library, allocator, libc, or syscalls.

func kernel_main() -> i64 {
    // The boot shim verifies this value after executing AKSUM-generated code.
    return 42;
}
