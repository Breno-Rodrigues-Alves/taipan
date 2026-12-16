#ifndef TAIPAN_DIAG_H
#define TAIPAN_DIAG_H

/*
 * diag.h — Surgical diagnostic engine + --explain pedagogical mentor
 *
 * Produces concise, deterministic, actionable diagnostics:
 *   [TP-E104] file.tp:18:12 — Queue lifetime violation: ... | Fix: ...
 *
 * The --explain flag teaches programming logic and flow invariants during
 * compilation with zero runtime overhead.
 */

#include <stdbool.h>
#include <stddef.h>

typedef struct {
    const char *file;   /* source file (arena-owned) */
    size_t      line;   /* 1-based */
    size_t      column; /* 1-based */
} TpSourceLoc;

typedef enum {
    TP_DIAG_ERROR,   /* hard error — compilation stops */
    TP_DIAG_WARN,    /* warning — compilation continues */
    TP_DIAG_NOTE,    /* informational note */
    TP_DIAG_EXPLAIN, /* --explain pedagogical insight */
} TpDiagSeverity;

/* Initialize the diagnostic engine. Call once at startup. */
void tp_diag_init(bool explain_mode, bool highlight_mode);

/* Emit a formatted diagnostic. `code` is e.g. "TP-E104". `message` and `fix`
 * are arena-owned or static strings. location may be NULL (then no loc
 * prefix is printed). Returns the number of diagnostics emitted (>=1). */
int tp_diag_emit(TpDiagSeverity sev, const char *code,
                 const TpSourceLoc *loc,
                 const char *message, const char *fix);

/* Convenience: emit an error with source location. */
int tp_diag_error(const char *code, const TpSourceLoc *loc,
                  const char *message, const char *fix);

/* Convenience: emit a warning. */
int tp_diag_warn(const char *code, const TpSourceLoc *loc,
                 const char *message, const char *fix);

/* Emit an --explain logical flow invariant note. Only visible in explain mode. */
int tp_diag_explain(const TpSourceLoc *loc, const char *lesson);

/* Final summary: print error/warning counts and return non-zero if any error
 * was emitted. Call at end of compilation. */
int tp_diag_summary(void);

/* Counters (read-only). */
size_t tp_diag_error_count(void);
size_t tp_diag_warn_count(void);
size_t tp_diag_explain_count(void);

/* ANSI color control. */
void tp_diag_set_color(bool enabled);

#endif /* TAIPAN_DIAG_H */
