# Taipan Compiler (taipanc) v0.1 — Makefile
# Builds 'taipanc' and 'libtaipan_rt.a' with Clang + NASM + LLDB flags.
# Zero external dependencies. -std=c17 -Wall -Wextra -Werror -pedantic -fno-builtin

CC      := clang
AS      := nasm
AR      := ar
CFLAGS  := -std=c17 -Wall -Wextra -Werror -pedantic -fno-builtin -O2 -Iinclude
ASFLAGS := -f elf64 -g -F dwarf -Werror
ARFLAGS := rcs

SRC_DIR     := src
INC_DIR     := include
RT_DIR      := runtime
BUILD_DIR   := build

# Compiler sources
C_SRCS := $(SRC_DIR)/main.c \
          $(SRC_DIR)/arena.c \
          $(SRC_DIR)/tp_math.c \
          $(SRC_DIR)/diag.c \
          $(SRC_DIR)/ast.c \
          $(SRC_DIR)/lexer.c \
          $(SRC_DIR)/parser.c \
          $(SRC_DIR)/safety_qmm.c \
          $(SRC_DIR)/codegen_x64.c

# SIMD lexer (NASM) — optional runtime CPUID-dispatched acceleration
ASM_SRCS := $(SRC_DIR)/lexer_simd.s

# QMM runtime (NASM)
RT_ASM := $(RT_DIR)/qmm_core.s

C_OBJS := $(C_SRCS:$(SRC_DIR)/%.c=$(BUILD_DIR)/%.o)
ASM_OBJS := $(ASM_SRCS:$(SRC_DIR)/%.s=$(BUILD_DIR)/%.o)
RT_OBJS := $(RT_ASM:$(RT_DIR)/%.s=$(BUILD_DIR)/%.o)

TAIPANC := taipanc
LIBRT   := libtaipan_rt.a

.PHONY: all clean test completions editor

all: $(TAIPANC) $(LIBRT)

$(BUILD_DIR):
	mkdir -p $(BUILD_DIR)

# Compile C sources
$(BUILD_DIR)/%.o: $(SRC_DIR)/%.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

# Assemble SIMD lexer
$(BUILD_DIR)/lexer_simd.o: $(SRC_DIR)/lexer_simd.s | $(BUILD_DIR)
	$(AS) $(ASFLAGS) $< -o $@

# Assemble QMM runtime
$(BUILD_DIR)/qmm_core.o: $(RT_DIR)/qmm_core.s | $(BUILD_DIR)
	$(AS) $(ASFLAGS) $< -o $@

# Compiler binary: link against libc only
$(TAIPANC): $(C_OBJS) $(ASM_OBJS)
	$(CC) $(CFLAGS) -o $@ $(C_OBJS) $(ASM_OBJS)

# Static runtime archive (C-ABI QMM runtime)
$(LIBRT): $(RT_OBJS)
	$(AR) $(ARFLAGS) $@ $(RT_OBJS)

test: $(TAIPANC)
	@echo "=== Taipan Test Suite ==="
	@set -e; \
	for t in tests/*.tp; do \
		echo "--- Compiling $$t ---"; \
		./$(TAIPANC) build "$$t" -o "/tmp/opencode/$$(basename "$$t" .tp)"; \
		echo "--- Running /tmp/opencode/$$(basename "$$t" .tp) ---"; \
		/tmp/opencode/$$(basename "$$t" .tp); \
	done

clean:
	rm -rf $(BUILD_DIR) $(TAIPANC) $(LIBRT)
	rm -rf /tmp/opencode/*.tp.out 2>/dev/null || true
