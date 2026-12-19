# Your First AKSUM Program

AKSUM uses `.ኣክ` as its native source extension and `src/main.ኣክ` as the default project entry file.

## 1. Scaffold the `hello` Project

```sh
aksum new hello
cd hello
```

This creates:

- `aksum.toml` — Project manifest (`name = "hello"`, `entry = "src/main.ኣክ"`)
- `src/main.ኣክ` — Main entry program
- `tests/basic_test.ኣክ` — Unit test suite
- `README.md`

## 2. Inspect `src/main.ኣክ`

```aksum
import "std/io";

func greet(who: str): str {
    return "ሰላም " + who + "!";
}

func main(): int {
    io_println(greet("AKSUM"));
    return 0;
}
```

Native Ge'ez keywords (`ተግባር`, `ተለዋዋጭ`, `መልስ`, `አስገባ`, etc.) also work interchangeably with ASCII keywords—see `examples/geez_native/` for a multi-file Ge'ez project.

## 3. Run & Test

```sh
aksum run
# Output: ሰላም AKSUM!

aksum test
# Runs tests/basic_test.ኣክ
```
