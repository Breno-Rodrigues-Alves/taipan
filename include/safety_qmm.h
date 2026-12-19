#ifndef TAIPAN_SAFETY_QMM_H
#define TAIPAN_SAFETY_QMM_H

/*
 * safety_qmm.h — Compile-time Queue lifetime & Escape analysis checker
 *
 * Enforces the QMM queue hierarchy:
 *   short < medium < persistent
 * A value allocated in a `short` queue must not escape to a `medium` or
 * `persistent` queue (and `medium` must not escape to `persistent`) unless
 * explicitly promoted with `promote(x)`.
 *
 * Also enforces exclusive `link` rules and emits actionable errors
 * ([TP-E104]) and optimization tips ([TP-W012]).
 */

#include "ast.h"
#include "diag.h"

#include <stdbool.h>
#include <stddef.h>

/* The checker context. One per function body. */
typedef struct {
    TpQueueScope scope;   /* queue scope the expression lives in */
    bool         promoted;/* true if wrapped in promote() */
    bool         is_link; /* true if expression is a `link T` place */
    bool         ok;      /* analysis passed for this expression */
} TpEscapeResult;

/* Track initialization state of link-typed locals (for TP-E105). */
typedef struct {
    const char *name;
    bool        initialized;
} LinkVar;

/* The checker context. One per function body. */
typedef struct {
    TaipanArena *arena;
    TpQueueScope current_scope;   /* innermost enclosing queue */
    TpQueueScope fn_scope;        /* scope of the enclosing function */
    bool        had_error;
    /* Symbol table of locals: name -> scope (arena-owned, linear search OK
     * for v0.1 prototypes). */
    const char **local_names;
    TpQueueScope *local_scopes;
    TpType      **local_types;   /* declared type of each local (may be NULL) */
    bool        *local_is_link;  /* true if the local is link-typed */
    size_t        local_count;
    size_t        local_cap;
    /* Track initialization of link-typed locals (for TP-E105). */
    LinkVar      *link_vars;
    size_t        link_count;
    size_t        link_cap;
} TpSafetyCtx;

/* Initialize a safety context for a function. */
void tp_safety_init(TpSafetyCtx *ctx, TaipanArena *arena,
                    TpQueueScope fn_scope);

/* Analyze a statement block; report escape violations via tp_diag_emit. */
void tp_safety_check_block(TpSafetyCtx *ctx, TpStmt *block);

/* Analyze a whole function declaration. */
void tp_safety_check_fn(TpSafetyCtx *ctx, TpDecl *fn);

/* Queue scope of a type (link/pointer types are tracked by their pointee). */
TpQueueScope tp_type_queue_scope(TpType *type);

#endif /* TAIPAN_SAFETY_QMM_H */
