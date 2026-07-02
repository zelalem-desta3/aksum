CC = gcc
CFLAGS = -Wall -Wextra -O2 -g -Iinclude -Isrc -std=c11
LDFLAGS = -lm
TARGET = aksumc

SRC = $(shell find src -name "*.c" 2>/dev/null || echo "")
OBJ = $(SRC:%.c=build/%.o)
DEP = $(OBJ:%.o=%.d)

.PHONY: all clean test install format release debug help

all: $(TARGET)

$(TARGET): $(OBJ)
	$(CC) $(CFLAGS) -o $@ $^ $(LDFLAGS)

build/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -MMD -MP -c $< -o $@

-include $(DEP)

clean:
	rm -rf build/
	rm -f $(TARGET)
	rm -f *.o *.out *.s *.ir *.dSYM

test: $(TARGET)
	chmod +x tests/run_tests.sh
	./tests/run_tests.sh

install: $(TARGET)
	cp $(TARGET) /usr/local/bin/
	cp tools/aks /usr/local/bin/
	cp tools/aksfmt /usr/local/bin/
	cp tools/aksdoc /usr/local/bin/
	cp tools/akslsp /usr/local/bin/

format:
	clang-format -i $(SRC) 2>/dev/null || true

release: CFLAGS = -Wall -Wextra -O3 -DNDEBUG -Iinclude -Isrc -std=c11
release: $(TARGET)

debug: CFLAGS = -Wall -Wextra -g3 -DDEBUG -Iinclude -Isrc -std=c11
debug: $(TARGET)

help:
	@echo "Available targets:"
	@echo "  all        Build the compiler"
	@echo "  clean      Remove build artifacts"
	@echo "  test       Run tests"
	@echo "  install    Install compiler to system"
	@echo "  format     Format source code"
	@echo "  release    Build optimized release"
	@echo "  debug      Build with debug symbols"
	@echo "  help       Show this help"
