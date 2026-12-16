#include "safety_qmm.h"

#include <string.h>

/*--------------------------------------------------------------------------
 * Scope ordering: short(0) < medium(1) < persistent(2)
 *
 * A value may only be assigned into a queue of equal or *lower* scope than
 * where it was allocated (short cannot escape to medium/persistent).
 * -------------------------------------------------------------------------*/

static int scope_rank(TpQueueScope s) {
    switch (s) {
        case TP_Q_SCOPE_SHORT:      return 0;
        case TP_Q_SCOPE_MEDIUM:     return 1;
        case TP_Q_SCOPE_PERSISTENT: return 2;
        default:                    return 2;
    }
}

void tp_safety_init(TpSafetyCtx *ctx, TaipanArena *arena,
                    TpQueueScope fn_scope) {
    ctx->arena = arena;
    ctx->current_scope = fn_scope;
    ctx->fn_scope = fn_scope;
    ctx->had_error = false;
    ctx->local_names = NULL;
    ctx->local_scopes = NULL;
    ctx->local_count = 0;
    ctx->local_cap = 0;
}

static void ctx_register_local(TpSafetyCtx *ctx, const char *name,
                               TpQueueScope scope) {
    if (ctx->local_count == ctx->local_cap) {
        size_t ncap = ctx->local_cap ? ctx->local_cap * 2 : 8;
        const char **nn = (const char **)arena_alloc(ctx->arena,
            ncap * sizeof(const char *), 8);
        TpQueueScope *ns = (TpQueueScope *)arena_alloc(ctx->arena,
            ncap * sizeof(TpQueueScope), 8);
        if (ctx->local_names) {
            memcpy(nn, ctx->local_names, ctx->local_count * sizeof(const char *));
            memcpy(ns, ctx->local_scopes, ctx->local_count * sizeof(TpQueueScope));
        }
        ctx->local_names = nn;
        ctx->local_scopes = ns;
        ctx->local_cap = ncap;
    }
    ctx->local_names[ctx->local_count] = name;
    ctx->local_scopes[ctx->local_count] = scope;
    ctx->local_count++;
}

static TpQueueScope ctx_lookup_local(TpSafetyCtx *ctx, const char *name) {
    for (size_t i = 0; i < ctx->local_count; i++) {
        if (strcmp(ctx->local_names[i], name) == 0)
            return ctx->local_scopes[i];
    }
    return TP_Q_SCOPE_NONE;
}

/*--------------------------------------------------------------------------
 * Escape analysis on expressions
 *------------------------------------------------------------------------*/

static TpEscapeResult analyze_expr(TpSafetyCtx *ctx, TpExpr *e) {
    TpEscapeResult r = { TP_Q_SCOPE_NONE, false, false, true };
    if (!e) return r;

    switch (e->kind) {
        case TP_EXPR_IDENT: {
            r.is_link = false;
            TpQueueScope s = ctx_lookup_local(ctx, e->data.name);
            r.scope = (s == TP_Q_SCOPE_NONE) ? ctx->current_scope : s;
            /* bare ident of a link type -> treat as link place */
            if (e->type && e->type->kind == TP_TYPE_LINK) r.is_link = true;
            break;
        }
        case TP_EXPR_SELF:
            r.scope = ctx->current_scope; break;
        case TP_EXPR_LIT_INT: case TP_EXPR_LIT_FLOAT:
        case TP_EXPR_LIT_BOOL: case TP_EXPR_LIT_STRING:
        case TP_EXPR_LIT_NULL:
            r.scope = ctx->current_scope; break; /* literals: any scope */
        case TP_EXPR_MEMBER: {
            TpEscapeResult o = analyze_expr(ctx, e->data.member.object);
            r.scope = o.scope;
            r.is_link = e->data.member.is_link_arrow || o.is_link;
            break;
        }
        case TP_EXPR_CALL: {
            /* function call result lives in current scope unless the
               callee is known to return into a specific queue. */
            r.scope = ctx->current_scope;
            break;
        }
        case TP_EXPR_PROMOTE: {
            TpEscapeResult o = analyze_expr(ctx, e->data.promote.operand);
            r.scope = o.scope;
            r.promoted = true;
            break;
        }
        case TP_EXPR_BINARY: {
            TpEscapeResult l = analyze_expr(ctx, e->data.binary.left);
            TpEscapeResult rig = analyze_expr(ctx, e->data.binary.right);
            r.scope = (scope_rank(l.scope) > scope_rank(rig.scope))
                ? l.scope : rig.scope;
            break;
        }
        case TP_EXPR_UNARY: {
            r = analyze_expr(ctx, e->data.unary.operand);
            break;
        }
        case TP_EXPR_OR_GUARD: {
            TpEscapeResult l = analyze_expr(ctx, e->data.or_guard.left);
            TpEscapeResult rig = analyze_expr(ctx, e->data.or_guard.right);
            r.scope = (scope_rank(l.scope) > scope_rank(rig.scope))
                ? l.scope : rig.scope;
            break;
        }
        default:
            r.scope = ctx->current_scope; break;
    }
    return r;
}

/*--------------------------------------------------------------------------
 * Statement checking
 *------------------------------------------------------------------------*/

static void check_stmt(TpSafetyCtx *ctx, TpStmt *s) {
    if (!s) return;
    switch (s->kind) {
        case TP_STMT_LET: {
            TpEscapeResult init = analyze_expr(ctx, s->data.let_.init);
            /* The declared variable lives in current_scope. */
            if (init.scope != TP_Q_SCOPE_NONE &&
                scope_rank(init.scope) < scope_rank(ctx->current_scope) &&
                !init.promoted) {
                TpSourceLoc loc = s->loc;
                tp_diag_error("TP-E104", &loc,
                    "Queue lifetime violation: 'short' reference cannot escape "
                    "to a 'persistent' queue.",
                    "Use 'promote(x)' before assignment.");
            }
            if (s->data.let_.or_return && s->data.let_.or_return_value)
                analyze_expr(ctx, s->data.let_.or_return_value);
            ctx_register_local(ctx, s->data.let_.name,
                               s->data.let_.is_link ? TP_Q_SCOPE_SHORT
                                                    : ctx->current_scope);
            break;
        }
        case TP_STMT_ASSIGN: {
            TpEscapeResult rhs = analyze_expr(ctx, s->data.assign_.rhs);
            if (rhs.scope != TP_Q_SCOPE_NONE &&
                scope_rank(rhs.scope) < scope_rank(ctx->current_scope) &&
                !rhs.promoted) {
                TpSourceLoc loc = s->loc;
                tp_diag_error("TP-E104", &loc,
                    "Queue lifetime violation: assignment target is shorter-lived "
                    "than the assigned value.", "Use 'promote(x)' before assignment.");
            }
            break;
        }
        case TP_STMT_LINK_ASSIGN: {
            TpEscapeResult rhs = analyze_expr(ctx, s->data.link_assign.rhs);
            /* `lhs := rhs` mutates the link; rhs must not be shorter-lived
               than the link's queue. Conservative: require rhs scope >=
               current scope unless promoted. */
            if (rhs.scope != TP_Q_SCOPE_NONE &&
                scope_rank(rhs.scope) < scope_rank(ctx->current_scope) &&
                !rhs.promoted) {
                TpSourceLoc loc = s->loc;
                tp_diag_error("TP-E104", &loc,
                    "Queue lifetime violation: link target is shorter-lived "
                    "than the link slot.", "Use 'promote(x)' before assignment.");
            }
            break;
        }
        case TP_STMT_EXPR:
            analyze_expr(ctx, s->data.expr);
            break;
        case TP_STMT_RETURN:
            analyze_expr(ctx, s->data.ret.value);
            break;
        case TP_STMT_WHEN: {
            analyze_expr(ctx, s->data.when.cond);
            /* then branch: new scope = current (queue block) */
            TpQueueScope saved = ctx->current_scope;
            check_stmt(ctx, s->data.when.then_branch);
            if (s->data.when.otherwise) check_stmt(ctx, s->data.when.otherwise);
            ctx->current_scope = saved;
            break;
        }
        case TP_STMT_WHILE: {
            analyze_expr(ctx, s->data.while_.cond);
            check_stmt(ctx, s->data.while_.body);
            break;
        }
        case TP_STMT_TRY: {
            check_stmt(ctx, s->data.try_.try_block);
            if (s->data.try_.catch_block) check_stmt(ctx, s->data.try_.catch_block);
            break;
        }
        case TP_STMT_THROW:
            analyze_expr(ctx, s->data.throw_expr);
            break;
        case TP_STMT_BLOCK: {
            for (size_t i = 0; i < s->data.block.count; i++)
                check_stmt(ctx, s->data.block.stmts[i]);
            break;
        }
        case TP_STMT_QUEUE: {
            TpQueueScope saved = ctx->current_scope;
            ctx->current_scope = s->data.queue_.scope;
            check_stmt(ctx, s->data.queue_.body);
            ctx->current_scope = saved;
            break;
        }
        case TP_STMT_ASM:
            /* asm blocks are manually verified; skip safety. */
            break;
    }
}

void tp_safety_check_block(TpSafetyCtx *ctx, TpStmt *block) {
    if (!block) return;
    check_stmt(ctx, block);
}

void tp_safety_check_fn(TpSafetyCtx *ctx, TpDecl *fn) {
    if (!fn || fn->kind != TP_DECL_FN) return;
    /* Determine function scope from its signature/body queue context.
       For v0.1: functions default to persistent unless their body is a
       `queue short/medium` block. We conservatively use persistent. */
    ctx->current_scope = TP_Q_SCOPE_PERSISTENT;
    check_stmt(ctx, fn->data.fn.body);
}

TpQueueScope tp_type_queue_scope(TpType *type) {
    (void)type;
    return TP_Q_SCOPE_PERSISTENT;
}
