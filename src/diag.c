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
