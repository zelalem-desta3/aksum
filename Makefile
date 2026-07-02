CC = gcc
CFLAGS = -Wall -Wextra -O2 -std=c11 -Iinclude
TARGET = aksumc

SRC = src/main.c \
	src/lexer/lexer.c \
	src/parser/parser.c \
	src/semantic/semantic.c \
	src/ir/ir.c \
	src/ir/ir_generator.c \
	src/ir/optimizer.c \
	src/codegen/codegen.c

OBJ = $(SRC:src/%.c=obj/%.o)

.PHONY: all clean directories

all: directories $(TARGET)

$(TARGET): $(OBJ)
	$(CC) $(OBJ) -o $(TARGET)

obj/%.o: src/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

directories:
	@mkdir -p obj/lexer obj/parser obj/semantic obj/ir obj/codegen

clean:
	rm -rf obj $(TARGET)
