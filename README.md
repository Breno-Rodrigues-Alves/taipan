# Taipan Programming Language — v0.2.0 (`taipanc`)

[![License: MIT](https://img.shields.io/badge/License-MIT-yellow.svg)](https://opensource.org/licenses/MIT)

Taipan is a compiled, general-purpose, systems-level programming language with
English syntax. This is the v0.2.0 refinement release of the Taipan compiler
(`taipanc`), implemented strictly in C17 and x86_64 NASM assembly with **zero
external dependencies** (no LLVM, no Flex/Bison, no libm).

## Features

- **Assembly-level execution speed** with typed inline `asm` blocks (x86_64).
- **Rust-level memory safety without syntactic friction**: Queueing Theory
  Memory Management (QMM) with compile-time Escape Analysis — no lifetime
  annotations (`'a`) or borrow-checker fighting.
- **Pragmatic OOP** (`class` with composition, zero-cost methods).
- **Zero-Cost Native Exceptions** (`try` / `catch` / `throw` compiled to
  conditional jumps) plus `or` guard clauses.
- **Torvalds-style indirect link primitives** (`link T`, `->`, `:=`) to
  eliminate redundant `if/else` edge cases.
- **Built-in Pedagogical Logic Mentor** (`--explain`) that teaches programming
  logic and flow invariants during compilation with zero runtime overhead.
- **Full C-ABI compatibility** from day one (`extern "C"`, `export`, C-compatible
  struct layouts).
- **Safe temporary build artifacts**: `.asm` and `.o` intermediates are emitted
  to `/tmp/taipan_<pid>_<basename>/` and auto-cleaned after linking; use
  `--emit-asm` or `--keep-temps` to preserve them.
- **Official system installation**: `make install` places `taipanc` in
  `/usr/local/bin`, `libtaipan_rt.a` in `/usr/local/lib`, shell completions in
  their system directories, and editor syntax files in
  `/usr/local/share/taipan/editor/`.
- **Hardened negative testing**: `make test` runs positive tests (must build
  & pass) and negative `tests/fail_*.tp` tests (must fail with exact `TP-E*`
  codes), proving queue safety, link initialization, asm register validation,
  and type compatibility.
- **Source-level LLDB debugging**: valid NASM `[file]`/`[loc]` debug directives
  produce DWARF `.debug_line` tables, enabling
  `lldb -b -o "b foo.tp:N" -o "run"`.
- **Peephole optimizer**: removes redundant `push`/`pop` pairs and
  `mov reg,reg` from emitted assembly.
- **While loop hardening**: all loop-carried variables live in stack frame
  slots (`[rbp - offset]`) and are reloaded every iteration, surviving calls
  and inline asm.

## Repository structure

```
taipan-0.2/
├── Makefile                     # Builds 'taipanc' and 'libtaipan_rt.a'
├── README.md                    # this file
├── include/                     # public headers
│   ├── arena.h                  # deterministic arena allocator
│   ├── tp_math.h                # zero-dependency log/antilog primitives
│   ├── diag.h                   # diagnostic engine + --explain mentor
│   ├── lexer.h                  # token definitions + lexer state
│   ├── ast.h                    # LL(1) AST node definitions
│   ├── parser.h                 # recursive descent parser interface
│   ├── safety_qmm.h             # compile-time queue lifetime / escape analysis
│   ├── qmm.h                    # runtime QMM C-ABI
│   └── codegen.h                # x86_64 NASM + DWARF emitter interface
├── src/                         # compiler implementation (C17 + NASM)
│   ├── main.c                   # CLI: build/run/check/completions/--explain/--highlight/-g
│   ├── arena.c                  # static arena allocator
│   ├── tp_math.c                # ceil_log2, antilog2, fast_ln, fast_exp
│   ├── diag.c                   # diagnostic formatting & mentor explanations
│   ├── lexer.c                  # C17 lexer + ANSI --highlight
│   ├── lexer_simd.s             # NASM SSE4.2/AVX2 whitespace scanner
│   ├── parser.c                 # LL(1) recursive descent parser
│   ├── safety_qmm.c             # queue hierarchy & escape analysis checker
│   └── codegen_x64.c            # NASM x86_64 + DWARF emitter
├── runtime/
│   └── qmm_core.s               # NASM x86_64 O(1) segregated queue allocator
├── editor/
│   ├── taipan.tmLanguage.json   # TextMate grammar (VS Code / Neovim / Zed)
│   └── taipan.vim               # Vim/Neovim syntax file
├── completions/
│   ├── taipan.bash              # Bash completion
│   ├── _taipan                  # Zsh completion
│   └── taipan.fish              # Fish completion
└── tests/
    ├── test_hello_abi.tp        # extern "C" + export functions
    ├── test_import_io.tp        # io.print built-in
    ├── test_inline_asm.tp       # typed inline assembly blocks
    ├── test_queue_safety.tp     # QMM short/medium/persistent + link ops
    ├── test_while_loop.tp       # 5-iteration loop with calls & inline asm
    ├── fail_queue_escape.tp     # must fail with TP-E104
    ├── fail_uninit_link.tp      # must fail with TP-E105
    ├── fail_asm_clobber.tp      # must fail with TP-E201
    └── fail_type_mismatch.tp    # must fail with TP-E012
```

## Build

Requires **Clang** and **NASM**:

```sh
make                    # builds taipanc and libtaipan_rt.a
make clean              # remove build artifacts
```

The compiler itself is built with:
`-std=c17 -Wall -Wextra -Werror -pedantic -fno-builtin -O2 -Iinclude`

and assembly with:
`-f elf64 -g -F dwarf`

## Installation

```sh
make                   # builds taipanc and libtaipan_rt.a
sudo make install      # install to /usr/local
taipanc --version      # Taipan 0.2.0 (x86_64-linux-gnu)
```

Installs:
- `taipanc` → `/usr/local/bin/taipanc`
- `libtaipan_rt.a` → `/usr/local/lib/libtaipan_rt.a`
- Shell completions → `/etc/bash_completion.d/taipanc`,
  `/usr/local/share/zsh/site-functions/_taipan`,
  `/etc/fish/completions/taipanc.fish`
- Editor syntax files → `/usr/local/share/taipan/editor/`

```sh
sudo make uninstall    # remove all installed files
```

## CLI usage

```sh
taipanc build   <file.tp> -o <out>      compile a .tp file to a native executable
taipanc run     <file.tp>               compile and execute
taipanc check   <file.tp>               type/safety check only (no emit)
taipanc completions <bash|zsh|fish>    print a shell completion script
taipanc --explain <file.tp>             enable pedagogical logic mentor insights
taipanc --highlight <file.tp>           print ANSI-highlighted source
taipanc -g                                emit debug info (DWARF)
taipanc --emit-asm <file.tp> -o <out>   keep generated .asm in user-visible location
taipanc --keep-temps <file.tp> -o <out> preserve .asm and .o after linking
taipanc --help                           show help
taipanc --version                        show version
```

## Example valid Taipan program

```taipan
extern "C" {
    fn printf(fmt: *u8, val: u64) -> i32
}

class Node {
    pub id: u64
    pub next: Node
}

fn remove_node(head: link Node, target_id: u64) -> bool {
    let cursor = head
    while cursor != null and cursor.id != target_id {
        cursor = cursor->next
    }
    let found = cursor or return false
    cursor := found.next
    return true
}

export fn fast_square(x: u64) -> u64 {
    let res: u64 = 0
    asm (x86_64) {
        in(rax) x
        out(rax) res
        imul rax, rax
    }
    return res
}

fn main() {
    queue short {
        let v = fast_square(12)
        printf("Result: %lu\n", v)
    }
}
```

## Running the test suite

```sh
make test
```

This runs positive tests (`tests/test_*.tp`, must build & execute successfully)
and negative tests (`tests/fail_*.tp`, must fail with the expected `TP-E*`
diagnostic code and zero compiler crashes).

## DWARF / LLDB debugging

Generated assembly emits NASM `[file]` and `[loc]` debug directives that NASM
translates into DWARF `.debug_line` tables, enabling source-level debugging in
LLDB:

```sh
taipanc build -g example.tp -o example
lldb -b -o "b example.tp:6" -o "run" ./example
# Breakpoint resolves at the exact source line (v0.2.0)
```

## License

This project is licensed under the MIT License — see the [LICENSE](./LICENSE) file for details.
