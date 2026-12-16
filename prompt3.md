# TASK: FIX TOP-LEVEL `import io`, ABORT ON COMPILE ERRORS, AND ADD `--version` (TAIPAN 0.1)

## OBJECTIVE
Fix three critical issues discovered while compiling a standard `Hello, World!` program (`import io` + `io.print("Hello, World!")`) and add the `--version` CLI flag to `taipanc`, keeping the codebase strictly in C17 + NASM x86_64 with zero warnings.

---

## 1. REQUIRED FIXES

### 1.1 Support Top-Level `import` and Built-in `io` Module (`ast.h`, `parser.c`, `safety_qmm.c`, `codegen_x64.c`)
- **Bug:** Compiling:
  ```taipan
  import io

  fn main() {
      io.print("Hello, World!")
  }
```

fails with `[TP-E1013] unexpected top-level declaration | Fix: expected fn, class, extern, or let`.

* **Fix:**
  * Update `parse_program` in `src/parser.c` to parse `import <identifier> { "." <identifier> }` at the top level (`AST_IMPORT`).
  * Register built-in module `io` in semantic analysis (`safety_qmm.c`) and code generation (`codegen_x64.c`) so `io.print(str)` and `io.println(str)` work out of the box (emitting a clean call to `puts` or Linux `write` syscall in x86_64 NASM without requiring manual `extern "C"` declarations).
  * Allow `fn main()` without an explicit return type (`-> i32`) to default cleanly to returning `0` in `codegen_x64.c`.

### 1.2 Abort Compilation When Errors Occur (`main.c`)

* **Bug:** Even when `[TP-E1013]` emits `2 error(s), 0 warning(s)`, `taipanc` proceeds to assembly/linking and prints `[taipanc] built /tmp/opencode/taipan_out`.
* **Fix:** In `src/main.c`, check `tp_diag_error_count() > 0` immediately after parsing and after semantic/QMM safety checks. If errors > 0, do NOT emit assembly or invoke `nasm`/`ld`, and return a non-zero exit code (`1`).

### 1.3 Add `--version` CLI Flag (`main.c` & `completions/*`)

* Add `--version` (and `-V`) support to `taipanc` in `src/main.c`, printing:
  `Taipan 0.1.0 (x86_64-linux-gnu)`
  and exiting with status `0`.
* Update `completions/taipan.bash`, `completions/_taipan`, and `completions/taipan.fish` to include `--version`.

---

## 2. VERIFICATION STEPS

1. Add `tests/test_import_io.tp` containing:
```taipan
import io

fn main() {
    io.print("Hello, World!")
}
```
2. Run `make clean && make all && make test` — verify zero warnings across Clang, NASM, and `ld`.
3. Verify `./taipanc --version` prints `Taipan 0.1.0 (x86_64-linux-gnu)`.
4. Verify invalid syntax stops before linking and returns exit code `1`.
