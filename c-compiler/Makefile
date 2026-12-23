CC ?= gcc
AR ?= ar
UNAME_S := $(shell uname -s)
AR_FLAGS := $(if $(filter Darwin,$(UNAME_S)),rcs,rcsD)
CFLAGS := -std=c11 -Wall -Wextra -Werror -O2 -MMD -MP -Iinclude -ffile-prefix-map=$(CURDIR)/..=.
SAN_FLAGS := -std=c11 -Wall -Wextra -Werror -O1 -g -MMD -MP -fsanitize=address,undefined -fno-omit-frame-pointer -Iinclude -ffile-prefix-map=$(CURDIR)/..=.
LDFLAGS := -ldl

BUILD_DIR := build
OBJ_DIR := $(BUILD_DIR)/obj
SAN_OBJ_DIR := $(BUILD_DIR)/san_obj

LIB_SRCS := \
	src/diag.c \
	src/source.c \
	src/utf8.c \
	src/token.c \
	src/lexer.c \
	src/ast.c \
	src/parser.c \
	src/fmt.c \
	src/symtab.c \
	src/semantic.c \
	src/ir.c \
	src/ir_verify.c \
	src/ir_opt.c \
	src/codegen_x86_64.c \
	src/x86_64_enc.c \
	src/elf64.c \
	src/elf_obj.c \
	src/linker.c \
	src/rt_x86_64.c \
	src/codegen_elf64.c \
	src/codegen_llvm.c \
	src/arm64_enc.c \
	src/codegen_arm64.c \
	src/codegen_wasm.c \
	src/module.c \
	src/toolchain.c \
	src/sha256.c \
	src/project.c \
	src/pkg.c \
	src/docgen.c \
	src/debugger.c \
	src/dap.c \
	src/lsp.c \
	src/os_cmd.c \
	src/dist_pkg.c \
	src/platform_win32.c \
	src/pe64.c \
	src/codegen_pe64.c

WIN_CC ?= x86_64-w64-mingw32-gcc
WIN_AR ?= x86_64-w64-mingw32-ar
WIN_STRIP ?= x86_64-w64-mingw32-strip
WIN_CFLAGS := -std=c11 -Wall -Wextra -Werror -O2 -MMD -MP -Iinclude -DWIN32_LEAN_AND_MEAN -ffile-prefix-map=$(CURDIR)/..=.
WIN_LDFLAGS := -static -lws2_32 -lshell32
WIN_BUILD_DIR ?= build-win64
WIN_OBJ_DIR := $(WIN_BUILD_DIR)/obj
WIN_LIB_OBJS := $(patsubst src/%.c,$(WIN_OBJ_DIR)/%.o,$(LIB_SRCS))
WIN_RT_OBJ := $(WIN_OBJ_DIR)/runtime.o
WIN_RT_LIB := $(WIN_BUILD_DIR)/libaksum_rt.a
WIN_CLI_BIN := $(WIN_BUILD_DIR)/aksum.exe

LIB_OBJS := $(patsubst src/%.c,$(OBJ_DIR)/%.o,$(LIB_SRCS))
SAN_LIB_OBJS := $(patsubst src/%.c,$(SAN_OBJ_DIR)/%.o,$(LIB_SRCS))

RT_SRC := runtime/runtime.c
RT_OBJ := $(OBJ_DIR)/runtime.o
SAN_RT_OBJ := $(SAN_OBJ_DIR)/runtime.o
RT_LIB := $(BUILD_DIR)/libaksum_rt.a

CLI_BIN := $(BUILD_DIR)/aksum
SAN_CLI_BIN := $(BUILD_DIR)/aksum_san
TEST_BIN := $(BUILD_DIR)/test_compiler
SAN_TEST_BIN := $(BUILD_DIR)/test_compiler_san

.PHONY: all test test-san clean dist repro-check windows

all: $(CLI_BIN) $(RT_LIB)

$(OBJ_DIR) $(SAN_OBJ_DIR) $(BUILD_DIR):
	mkdir -p $@

$(OBJ_DIR)/%.o: src/%.c | $(OBJ_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(SAN_OBJ_DIR)/%.o: src/%.c | $(SAN_OBJ_DIR)
	$(CC) $(SAN_FLAGS) -c $< -o $@

$(RT_OBJ): $(RT_SRC) include/runtime.h | $(OBJ_DIR)
	$(CC) $(CFLAGS) -c $(RT_SRC) -o $(RT_OBJ)

$(SAN_RT_OBJ): $(RT_SRC) include/runtime.h | $(SAN_OBJ_DIR)
	$(CC) $(SAN_FLAGS) -c $(RT_SRC) -o $(SAN_RT_OBJ)

-include $(LIB_OBJS:.o=.d) $(OBJ_DIR)/main.d $(RT_OBJ:.o=.d) $(SAN_LIB_OBJS:.o=.d) $(SAN_OBJ_DIR)/main.d $(SAN_RT_OBJ:.o=.d)

$(RT_LIB): $(RT_OBJ) | $(BUILD_DIR)
	$(AR) $(AR_FLAGS) $@ $^

$(CLI_BIN): $(LIB_OBJS) $(OBJ_DIR)/main.o $(RT_LIB)
	$(CC) $(CFLAGS) $(LIB_OBJS) $(OBJ_DIR)/main.o -o $@ $(LDFLAGS)

$(SAN_CLI_BIN): $(SAN_LIB_OBJS) $(SAN_OBJ_DIR)/main.o $(RT_LIB)
	$(CC) $(SAN_FLAGS) $(SAN_LIB_OBJS) $(SAN_OBJ_DIR)/main.o -o $@ $(LDFLAGS)

$(TEST_BIN): $(LIB_OBJS) tests/test_compiler.c $(RT_LIB)
	$(CC) $(CFLAGS) $(LIB_OBJS) tests/test_compiler.c $(RT_LIB) -lm -o $@ $(LDFLAGS)

$(SAN_TEST_BIN): $(SAN_LIB_OBJS) $(SAN_RT_OBJ) tests/test_compiler.c $(RT_LIB)
	$(CC) $(SAN_FLAGS) $(SAN_LIB_OBJS) $(SAN_RT_OBJ) tests/test_compiler.c -lm -o $@ $(LDFLAGS)

test: $(CLI_BIN) $(RT_LIB) $(TEST_BIN)
	./$(TEST_BIN)

test-san: $(SAN_CLI_BIN) $(RT_LIB) $(SAN_TEST_BIN)
	./$(SAN_TEST_BIN)

dist: $(CLI_BIN)
	bash ../scripts/build_dist.sh

repro-check:
	@tdir=$$(mktemp -d "$${TMPDIR:-/tmp}/ak_repro_XXXXXX"); \
	trap 'rm -rf "$$tdir"' EXIT; \
	$(MAKE) --no-print-directory BUILD_DIR="$$tdir/b1" all >/dev/null; \
	$(MAKE) --no-print-directory BUILD_DIR="$$tdir/b2" all >/dev/null; \
	h1=$$(sha256sum "$$tdir/b1/aksum" | awk '{print $$1}'); \
	h2=$$(sha256sum "$$tdir/b2/aksum" | awk '{print $$1}'); \
	r1=$$(sha256sum "$$tdir/b1/libaksum_rt.a" | awk '{print $$1}'); \
	r2=$$(sha256sum "$$tdir/b2/libaksum_rt.a" | awk '{print $$1}'); \
	echo "aksum  b1=$$h1 b2=$$h2"; \
	echo "rt_lib b1=$$r1 r2=$$r2"; \
	test "$$h1" = "$$h2" && test "$$r1" = "$$r2"

windows: $(WIN_CLI_BIN) $(WIN_RT_LIB)

$(WIN_OBJ_DIR) $(WIN_BUILD_DIR):
	mkdir -p $@

$(WIN_OBJ_DIR)/%.o: src/%.c | $(WIN_OBJ_DIR)
	$(WIN_CC) $(WIN_CFLAGS) -c $< -o $@

$(WIN_RT_OBJ): $(RT_SRC) include/runtime.h | $(WIN_OBJ_DIR)
	$(WIN_CC) $(WIN_CFLAGS) -c $(RT_SRC) -o $(WIN_RT_OBJ)

-include $(WIN_LIB_OBJS:.o=.d) $(WIN_OBJ_DIR)/main.d $(WIN_RT_OBJ:.o=.d)

$(WIN_RT_LIB): $(WIN_RT_OBJ) | $(WIN_BUILD_DIR)
	$(WIN_AR) rcsD $@ $^

$(WIN_CLI_BIN): $(WIN_LIB_OBJS) $(WIN_OBJ_DIR)/main.o $(WIN_RT_LIB)
	$(WIN_CC) $(WIN_CFLAGS) $(WIN_LIB_OBJS) $(WIN_OBJ_DIR)/main.o -o $@ $(WIN_LDFLAGS)

clean:
	rm -rf $(BUILD_DIR) $(WIN_BUILD_DIR)
