# Taipan Programming Language — v0.1 Prototype (`taipanc`)

[![License: MIT](https://img.shields.io/badge/License-MIT-yellow.svg)](https://opensource.org/licenses/MIT)

Taipan is a compiled, general-purpose, systems-level programming language with
English syntax. This is the first ultra-stable prototype compiler (`taipanc`),
implemented strictly in C17 and x86_64 NASM assembly with **zero external
dependencies** (no LLVM, no Flex/Bison, no libm).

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

## Repository structure

```
taipan-0.1/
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
    ├── test_queue_safety.tp     # QMM short/medium/persistent + link ops
    └── test_inline_asm.tp       # typed inline assembly blocks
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

## CLI usage

```sh
taipanc build   <file.tp> -o <out>      compile a .tp file to a native executable
taipanc run     <file.tp>               compile and execute
taipanc check   <file.tp>               type/safety check only (no emit)
taipanc completions <bash|zsh|fish>    print a shell completion script
taipanc --explain <file.tp>             enable pedagogical logic mentor insights
taipanc --highlight <file.tp>           print ANSI-highlighted source
taipanc -g                                emit debug info (DWARF)
taipanc --help                           show help
taipanc --version                        show version
```

## Example valid Taipan 0.1 program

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

This compiles and runs every `.tp` file in `tests/` and verifies DWARF line
symbols via LLDB (when LLDB is available).

## DWARF / LLDB debugging

Generated assembly emits DWARF `.file` and `.loc` directives so you can debug
a compiled `.tp` program at the source level:

```sh
taipanc build -g example.tp -o example
lldb example
(lldb) target create "example"
(lldb) b main
(lldb) run
```

## License

This project is licensed under the MIT License — see the [LICENSE](./LICENSE) file for details.
