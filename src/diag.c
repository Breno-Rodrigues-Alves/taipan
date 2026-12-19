#include "diag.h"

#include <stdio.h>
#include <string.h>

/*--------------------------------------------------------------------------
 * Global diagnostic state
 *------------------------------------------------------------------------*/
static struct {
    bool explain_mode;
    bool highlight_mode;
    bool color_enabled;
    size_t error_count;
    size_t warn_count;
    size_t explain_count;
} g_diag = { false, false, true, 0, 0, 0 };

/*--------------------------------------------------------------------------
 * Structured --explain messages for each diagnostic code.
 *------------------------------------------------------------------------*/

static const char *explain_for_code(const char *code) {
    if (!code) return NULL;
    if (strcmp(code, "TP-E104") == 0)
        return "Invariant: a value allocated in a shorter-lived queue "
               "(short < medium < persistent) must not be assigned into a "
               "longer-lived queue unless explicitly promoted. "
               "Fix: wrap the value with promote(x) before assignment.";
    if (strcmp(code, "TP-E105") == 0)
        return "Invariant: a link (link T) must be assigned before it is "
               "dereferenced with -> or read as a value. "
               "Fix: assign to the link (e.g. head := node) before traversing it.";
    if (strcmp(code, "TP-E201") == 0)
        return "Invariant: inline asm blocks may only reference valid x86_64 "
               "general-purpose registers; rsp/esp/sp must never be clobbered "
               "because it would corrupt the stack frame. "
               "Fix: use a different register (rax, rbx, r8-r15, etc.) and do "
               "not list rsp in clobber.";
    if (strcmp(code, "TP-E012") == 0)
        return "Invariant: the assigned expression type must be compatible "
               "with the target variable/field type. "
               "Fix: ensure both sides of the assignment have the same type "
               "or insert an explicit conversion.";
    if (strcmp(code, "TP-E1000") == 0)
        return "Invariant: the lexer scan position must stay within the "
               "source buffer bounds. Fix: check the input file for invalid bytes.";
    if (strcmp(code, "TP-E1001") == 0)
        return "Invariant: every source character must be a valid token. "
               "Fix: check for typos or unsupported symbols in the source.";
    if (strcmp(code, "TP-E1002") == 0)
        return "Invariant: the parser expected a specific token but found "
               "something else. Fix: correct the syntax at the reported location.";
    if (strcmp(code, "TP-E1003") == 0)
        return "Invariant: a type annotation is required where a type token "
               "was expected. Fix: provide a valid type (u8, u32, u64, i32, "
               "i64, f64, bool, void, raw, or a class name).";
    if (strcmp(code, "TP-E1004") == 0)
        return "Invariant: every parameter needs a name. Fix: name the parameter.";
    if (strcmp(code, "TP-E1005") == 0)
        return "Invariant: a field name must follow '.' or '->'. "
               "Fix: name the member after the access operator.";
    if (strcmp(code, "TP-E1006") == 0)
        return "Invariant: an expression was expected but the input ended. "
               "Fix: provide a complete expression.";
    if (strcmp(code, "TP-E1007") == 0)
        return "Invariant: an unexpected token appeared in expression context. "
               "Fix: check the expression syntax near the reported token.";
    if (strcmp(code, "TP-E1008") == 0)
        return "Invariant: a variable name must follow 'let'. "
               "Fix: name the variable after let.";
    if (strcmp(code, "TP-E1009") == 0)
        return "Invariant: a block '{...}' must follow 'otherwise'. "
               "Fix: provide a block after otherwise.";
    if (strcmp(code, "TP-E1010") == 0)
        return "Invariant: a function name must follow 'fn'. "
               "Fix: name the function.";
    if (strcmp(code, "TP-E1011") == 0)
        return "Invariant: a non-extern function needs a body. "
               "Fix: provide a block or declare with extern.";
    if (strcmp(code, "TP-E1012") == 0)
        return "Invariant: a class name must follow 'class'. "
               "Fix: name the class.";
    if (strcmp(code, "TP-E1013") == 0)
        return "Invariant: only fn, class, extern, or let are valid at top level. "
               "Fix: use a valid top-level declaration.";
    if (strcmp(code, "TP-E1014") == 0)
        return "Invariant: 'queue' must be followed by short/medium/persistent. "
               "Fix: specify a queue tier.";
    if (strcmp(code, "TP-E1015") == 0)
        return "Invariant: 'or' in a let guard must be followed by 'return'. "
               "Fix: use 'let x = init or return val'.";
    if (strcmp(code, "TP-E1016") == 0)
        return "Invariant: 'import' must be followed by a module name. "
               "Fix: provide a module name, e.g. 'import io'.";
    if (strcmp(code, "TP-E1017") == 0)
        return "Invariant: an import path component must follow '.' in import. "
               "Fix: provide the module path component.";
    if (strcmp(code, "TP-E2001") == 0)
        return "Invariant: the output assembly file must be openable for writing. "
               "Fix: check the output path and directory permissions.";
    if (strcmp(code, "TP-E3001") == 0)
        return "Invariant: the input source file must be readable. "
               "Fix: check the file path and permissions.";
    if (strcmp(code, "TP-E4000") == 0)
        return "Invariant: the QMM runtime must assemble successfully. "
               "Fix: ensure runtime/qmm_core.s exists and NASM is installed.";
    if (strcmp(code, "TP-E4001") == 0)
        return "Invariant: generated NASM assembly must assemble without errors. "
               "Fix: check the generated assembly for syntax issues.";
    if (strcmp(code, "TP-E4002") == 0)
        return "Invariant: linking the object files with libc must succeed. "
               "Fix: ensure clang and libc are available.";
    /* Warnings */
    if (strcmp(code, "TP-W012") == 0)
        return "Invariant: this pattern may indicate a logic issue. "
               "Fix: review the code at the reported location.";
    return NULL;
}

/* Emit an --explain note right after a diagnostic when explain mode is on. */
static void emit_explain_if_enabled(const TpSourceLoc *loc, const char *code) {
    (void)loc;
    if (!g_diag.explain_mode) return;
    const char *lesson = explain_for_code(code);
    if (lesson) {
        printf("\x1b[1;34m[TP-X%s]\x1b[0m %s\n", code + 3, lesson);
        g_diag.explain_count++;
    }
}

static const char *SEV_COLOR(TpDiagSeverity s) {
    if (!g_diag.color_enabled) return "";
    switch (s) {
        case TP_DIAG_ERROR:   return "\x1b[1;31m"; /* bold red */
        case TP_DIAG_WARN:    return "\x1b[1;33m"; /* bold yellow */
        case TP_DIAG_NOTE:    return "\x1b[1;36m"; /* bold cyan */
        case TP_DIAG_EXPLAIN: return "\x1b[1;34m"; /* bold blue */
        default:              return "\x1b[0m";
    }
}
static const char *COLOR_RESET = "\x1b[0m";

void tp_diag_init(bool explain_mode, bool highlight_mode) {
    g_diag.explain_mode  = explain_mode;
    g_diag.highlight_mode = highlight_mode;
    g_diag.color_enabled  = true; /* default; may be disabled via tp_diag_set_color */
    g_diag.error_count    = 0;
    g_diag.warn_count     = 0;
    g_diag.explain_count  = 0;
}

void tp_diag_set_color(bool enabled) {
    g_diag.color_enabled = enabled;
}

int tp_diag_emit(TpDiagSeverity sev, const char *code,
                 const TpSourceLoc *loc,
                 const char *message, const char *fix) {
    if (!code) code = "TP-E000";
    if (!message) message = "";

    const char *color = SEV_COLOR(sev);
    const char *reset = COLOR_RESET;

    /* Build the diagnostic line. Format:
     *   [TP-E104] file.tp:18:12 — message | Fix: fix
     */
    if (loc) {
        printf("%s[%s]%s %s:%zu:%zu — %s", color, code, reset,
               loc->file ? loc->file : "<input>",
               loc->line, loc->column, message);
    } else {
        printf("%s[%s]%s %s", color, code, reset, message);
    }

    if (fix && *fix) {
        printf(" | Fix: %s", fix);
    }
    printf("\n");

    /* --explain: print structured invariant explanation for errors/warnings. */
    if (g_diag.explain_mode && (sev == TP_DIAG_ERROR || sev == TP_DIAG_WARN)) {
        emit_explain_if_enabled(loc, code);
    }

    /* Update counters. */
    switch (sev) {
        case TP_DIAG_ERROR:   g_diag.error_count++; break;
        case TP_DIAG_WARN:    g_diag.warn_count++; break;
        case TP_DIAG_EXPLAIN: g_diag.explain_count++; break;
        case TP_DIAG_NOTE: break;
    }
    return 1;
}

int tp_diag_error(const char *code, const TpSourceLoc *loc,
                  const char *message, const char *fix) {
    return tp_diag_emit(TP_DIAG_ERROR, code, loc, message, fix);
}

int tp_diag_warn(const char *code, const TpSourceLoc *loc,
                 const char *message, const char *fix) {
    return tp_diag_emit(TP_DIAG_WARN, code, loc, message, fix);
}

int tp_diag_explain(const TpSourceLoc *loc, const char *lesson) {
    if (!g_diag.explain_mode) return 0;
    return tp_diag_emit(TP_DIAG_EXPLAIN, "TP-X000", loc, lesson,
                        "This is a logic-flow invariant; no runtime cost.");
}

int tp_diag_summary(void) {
    if (g_diag.error_count > 0) {
        printf("%s%zu error(s), %zu warning(s)%s\n",
               SEV_COLOR(TP_DIAG_ERROR), g_diag.error_count, g_diag.warn_count,
               COLOR_RESET);
        return 1;
    }
    if (g_diag.warn_count > 0) {
        printf("%s%zu warning(s)%s\n",
               SEV_COLOR(TP_DIAG_WARN), g_diag.warn_count, COLOR_RESET);
    }
    if (g_diag.explain_count > 0) {
        printf("%s%zu --explain insight(s)%s\n",
               SEV_COLOR(TP_DIAG_EXPLAIN), g_diag.explain_count, COLOR_RESET);
    }
    return 0;
}

size_t tp_diag_error_count(void) { return g_diag.error_count; }
size_t tp_diag_warn_count(void)   { return g_diag.warn_count; }
size_t tp_diag_explain_count(void){ return g_diag.explain_count; }
