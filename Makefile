# Taipan Compiler (taipanc) v0.2.0 — Makefile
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

PREFIX      := /usr/local
BINDIR      := $(PREFIX)/bin
LIBDIR      := $(PREFIX)/lib
BASH_COMPDIR:= /etc/bash_completion.d
ZSH_COMPDIR := $(PREFIX)/share/zsh/site-functions
FISH_COMPDIR:= /etc/fish/completions
EDITORDIR   := $(PREFIX)/share/taipan/editor

.PHONY: all clean test install uninstall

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
	@echo "=== Taipan v0.2.0 Test Suite ==="
	@echo "--- Positive tests (must build & run) ---"
	set -e; \
	for t in tests/test_*.tp; do \
		echo "=== $$t ==="; \
		./$(TAIPANC) build "$$t" -o "/tmp/opencode/$$(basename "$$t" .tp)"; \
		echo "--- Running ---"; \
		/tmp/opencode/$$(basename "$$t" .tp); \
	done
	@echo "--- Negative tests (must fail with expected TP-E code) ---"
	set +e; \
	for t in tests/fail_*.tp; do \
		name=$$(basename "$$t"); \
		case "$$name" in \
			fail_queue_escape.tp) expect="TP-E104" ;; \
			fail_uninit_link.tp)   expect="TP-E105" ;; \
			fail_asm_clobber.tp)   expect="TP-E201" ;; \
			fail_type_mismatch.tp) expect="TP-E012" ;; \
			*) expect="TP-E" ;; \
		esac; \
		echo "=== $$t (expect $$expect) ==="; \
		./$(TAIPANC) build "$$t" -o "/tmp/opencode/$$(basename "$$t" .tp)" \
			>/tmp/opencode/$$(basename "$$t" .tp).out 2>&1; \
		rc=$$?; \
		if [ $$rc -eq 0 ]; then \
			echo "FAIL: $$t compiled successfully but should have failed"; \
			exit 1; \
		fi; \
		if ! grep -q "$$expect" /tmp/opencode/$$(basename "$$t" .tp).out; then \
			echo "FAIL: $$t missing expected $$expect diagnostic"; \
			cat /tmp/opencode/$$(basename "$$t" .tp).out; \
			exit 1; \
		fi; \
		echo "OK: $$t failed with $$expect"; \
	done
	set -e;
	@echo "=== All tests passed ==="

clean:
	rm -rf $(BUILD_DIR) $(TAIPANC) $(LIBRT)
	rm -rf /tmp/opencode/*.tp.out 2>/dev/null || true

install: all
	install -m 0755 $(TAIPANC) $(BINDIR)/taipanc
	install -m 0644 $(LIBRT) $(LIBDIR)/libtaipan_rt.a
	install -d $(BASH_COMPDIR) $(ZSH_COMPDIR) $(FISH_COMPDIR) $(EDITORDIR)
	install -m 0644 completions/taipan.bash $(BASH_COMPDIR)/taipanc
	install -m 0644 completions/_taipan $(ZSH_COMPDIR)/_taipan
	install -m 0644 completions/taipan.fish $(FISH_COMPDIR)/taipanc.fish
	install -m 0644 editor/taipan.tmLanguage.json $(EDITORDIR)/
	install -m 0644 editor/taipan.vim $(EDITORDIR)/
	@echo "Installed taipanc to $(BINDIR) and libtaipan_rt.a to $(LIBDIR)"

uninstall:
	rm -f $(BINDIR)/taipanc
	rm -f $(LIBDIR)/libtaipan_rt.a
	rm -f $(BASH_COMPDIR)/taipanc
	rm -f $(ZSH_COMPDIR)/_taipan
	rm -f $(FISH_COMPDIR)/taipanc.fish
	rm -f $(EDITORDIR)/taipan.tmLanguage.json
	rm -f $(EDITORDIR)/taipan.vim
	@echo "Uninstalled taipanc"
