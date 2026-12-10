/// AKSUM Standard Library: test
/// Lightweight unit testing helpers for native AKSUM test suites.

import "std/core";

func test_suite_begin(name: str): void {
    println("=== Test Suite:", name, "===");
}

func test_pass(case_name: str): void {
    println("  [PASS]", case_name);
}

func test_fail(case_name: str, detail: str): void {
    println("  [FAIL]", case_name, "-", detail);
    panic("Test failed: " + case_name);
}

func test_eq_i(case_name: str, got: int, expected: int): void {
    if (got != expected) {
        test_fail(case_name, "got " + __ak_i_to_str(got) + ", expected " + __ak_i_to_str(expected));
    }
    test_pass(case_name);
}

func test_eq_s(case_name: str, got: str, expected: str): void {
    if (got != expected) {
        test_fail(case_name, "got \"" + got + "\", expected \"" + expected + "\"");
    }
    test_pass(case_name);
}

func test_check(case_name: str, cond: bool): void {
    if (!cond) {
        test_fail(case_name, "condition was false");
    }
    test_pass(case_name);
}
