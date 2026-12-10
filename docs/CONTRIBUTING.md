# Contributing to AKSUM

## Building and Testing

Always run all verification suites before submitting changes:

```sh
# 1. Native compiler & sanitizer suites
make -C c-compiler clean && make -C c-compiler
make -C c-compiler test
make -C c-compiler test-san

# 2. Standard library test suite
./c-compiler/build/aksum run tests/std_tests.ak -- --hello

# 3. Distributable installer bundle
make -C c-compiler dist

# 4. Web workbench & shared conformance tests
npm test
npm run lint
npm run build
```

## Coding Rules
- Native compiler (`c-compiler/`): strict C11 with `-Wall -Wextra -Werror`, zero external shell/toolchain calls.
- Standard library (`lib/std/`): pure AKSUM using built-in intrinsics only.
- Preserve bilingual Ge'ez and English syntax parity across lexer, parser, semantic analyzer, and formatter.
