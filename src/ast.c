#include "ast.h"

#include <string.h>

/*--------------------------------------------------------------------------
 * Module
 *------------------------------------------------------------------------*/

TpModule *tp_module_create(TaipanArena *arena) {
    TpModule *m = (TpModule *)arena_allocz(arena, sizeof(TpModule), 8);
    if (m) m->loc = (TpSourceLoc){NULL, 0, 0};
    return m;
}

/*--------------------------------------------------------------------------
 * Types
 *------------------------------------------------------------------------*/

TpType *tp_type_create(TaipanArena *arena, TpTypeKind kind) {
    TpType *t = (TpType *)arena_allocz(arena, sizeof(TpType), 8);
    if (t) t->kind = kind;
    return t;
}

TpType *tp_type_ptr(TaipanArena *arena, TpType *elem) {
    TpType *t = tp_type_create(arena, TP_TYPE_PTR);
    if (t) t->elem = elem;
    return t;
}

TpType *tp_type_link(TaipanArena *arena, TpType *elem) {
    TpType *t = tp_type_create(arena, TP_TYPE_LINK);
    if (t) t->elem = elem;
    return t;
}

TpType *tp_type_named(TaipanArena *arena, const char *name) {
    TpType *t = tp_type_create(arena, TP_TYPE_NAMED);
    if (t) t->name = name;
    return t;
}

/*--------------------------------------------------------------------------
 * Expressions
 *------------------------------------------------------------------------*/

TpExpr *tp_expr_int(TaipanArena *arena, TpSourceLoc loc, int64_t v) {
    TpExpr *e = (TpExpr *)arena_allocz(arena, sizeof(TpExpr), 8);
    if (e) { e->kind = TP_EXPR_LIT_INT; e->loc = loc; e->data.int_val = v; }
    return e;
}

TpExpr *tp_expr_float(TaipanArena *arena, TpSourceLoc loc, double v) {
    TpExpr *e = (TpExpr *)arena_allocz(arena, sizeof(TpExpr), 8);
    if (e) { e->kind = TP_EXPR_LIT_FLOAT; e->loc = loc; e->data.float_val = v; }
    return e;
}

TpExpr *tp_expr_bool(TaipanArena *arena, TpSourceLoc loc, bool v) {
    TpExpr *e = (TpExpr *)arena_allocz(arena, sizeof(TpExpr), 8);
    if (e) { e->kind = TP_EXPR_LIT_BOOL; e->loc = loc; e->data.bool_val = v; }
    return e;
}

TpExpr *tp_expr_string(TaipanArena *arena, TpSourceLoc loc, const char *v) {
    TpExpr *e = (TpExpr *)arena_allocz(arena, sizeof(TpExpr), 8);
    if (e) { e->kind = TP_EXPR_LIT_STRING; e->loc = loc; e->data.str_val = v; }
    return e;
}

TpExpr *tp_expr_null(TaipanArena *arena, TpSourceLoc loc) {
    TpExpr *e = (TpExpr *)arena_allocz(arena, sizeof(TpExpr), 8);
    if (e) { e->kind = TP_EXPR_LIT_NULL; e->loc = loc; }
    return e;
}

TpExpr *tp_expr_ident(TaipanArena *arena, TpSourceLoc loc, const char *name) {
    TpExpr *e = (TpExpr *)arena_allocz(arena, sizeof(TpExpr), 8);
    if (e) { e->kind = TP_EXPR_IDENT; e->loc = loc; e->data.name = name; }
    return e;
}

TpExpr *tp_expr_self(TaipanArena *arena, TpSourceLoc loc) {
    TpExpr *e = (TpExpr *)arena_allocz(arena, sizeof(TpExpr), 8);
    if (e) { e->kind = TP_EXPR_SELF; e->loc = loc; }
    return e;
}

TpExpr *tp_expr_binary(TaipanArena *arena, TpSourceLoc loc,
                       TpExpr *left, const char *op, TpExpr *right) {
    TpExpr *e = (TpExpr *)arena_allocz(arena, sizeof(TpExpr), 8);
    if (e) {
        e->kind = TP_EXPR_BINARY; e->loc = loc;
        e->data.binary.left = left;
        e->data.binary.op = op;
        e->data.binary.right = right;
    }
    return e;
}

TpExpr *tp_expr_unary(TaipanArena *arena, TpSourceLoc loc,
                      const char *op, TpExpr *operand) {
    TpExpr *e = (TpExpr *)arena_allocz(arena, sizeof(TpExpr), 8);
    if (e) {
        e->kind = TP_EXPR_UNARY; e->loc = loc;
        e->data.unary.op = op;
        e->data.unary.operand = operand;
    }
    return e;
}

TpExpr *tp_expr_call(TaipanArena *arena, TpSourceLoc loc,
                     TpExpr *callee, TpExpr **args, size_t arg_count) {
    TpExpr *e = (TpExpr *)arena_allocz(arena, sizeof(TpExpr), 8);
    if (e) {
        e->kind = TP_EXPR_CALL; e->loc = loc;
        e->data.call.callee = callee;
        e->data.call.arg_count = arg_count;
        if (arg_count > 0) {
            TpExpr **copy = (TpExpr **)arena_alloc(arena,
                arg_count * sizeof(TpExpr *), 8);
            memcpy(copy, args, arg_count * sizeof(TpExpr *));
            e->data.call.args = copy;
        } else {
            e->data.call.args = NULL;
        }
    }
    return e;
}

TpExpr *tp_expr_member(TaipanArena *arena, TpSourceLoc loc,
                       TpExpr *object, const char *field, bool is_link_arrow) {
    TpExpr *e = (TpExpr *)arena_allocz(arena, sizeof(TpExpr), 8);
    if (e) {
        e->kind = TP_EXPR_MEMBER; e->loc = loc;
        e->data.member.object = object;
        e->data.member.field = field;
        e->data.member.is_link_arrow = is_link_arrow;
    }
    return e;
}

TpExpr *tp_expr_or_guard(TaipanArena *arena, TpSourceLoc loc,
                         TpExpr *left, TpExpr *right) {
    TpExpr *e = (TpExpr *)arena_allocz(arena, sizeof(TpExpr), 8);
    if (e) {
        e->kind = TP_EXPR_OR_GUARD; e->loc = loc;
        e->data.or_guard.left = left;
        e->data.or_guard.right = right;
    }
    return e;
}

TpExpr *tp_expr_promote(TaipanArena *arena, TpSourceLoc loc, TpExpr *operand) {
    TpExpr *e = (TpExpr *)arena_allocz(arena, sizeof(TpExpr), 8);
    if (e) {
        e->kind = TP_EXPR_PROMOTE; e->loc = loc;
        e->data.promote.operand = operand;
    }
    return e;
}

/*--------------------------------------------------------------------------
 * Statements
 *------------------------------------------------------------------------*/

TpStmt *tp_stmt_let(TaipanArena *arena, TpSourceLoc loc, bool is_link,
                    const char *name, TpType *type, TpExpr *init,
                    bool or_return, TpExpr *or_return_value) {
    TpStmt *s = (TpStmt *)arena_allocz(arena, sizeof(TpStmt), 8);
    if (s) {
        s->kind = TP_STMT_LET; s->loc = loc;
        s->data.let_.is_link = is_link;
        s->data.let_.or_return = or_return;
        s->data.let_.name = name;
        s->data.let_.type = type;
        s->data.let_.init = init;
        s->data.let_.or_return_value = or_return_value;
    }
    return s;
}

TpStmt *tp_stmt_assign(TaipanArena *arena, TpSourceLoc loc,
                       TpExpr *lhs, TpExpr *rhs) {
    TpStmt *s = (TpStmt *)arena_allocz(arena, sizeof(TpStmt), 8);
    if (s) {
        s->kind = TP_STMT_ASSIGN; s->loc = loc;
        s->data.assign_.lhs = lhs;
        s->data.assign_.rhs = rhs;
    }
    return s;
}

TpStmt *tp_stmt_expr(TaipanArena *arena, TpSourceLoc loc, TpExpr *expr) {
    TpStmt *s = (TpStmt *)arena_allocz(arena, sizeof(TpStmt), 8);
    if (s) { s->kind = TP_STMT_EXPR; s->loc = loc; s->data.expr = expr; }
    return s;
}

TpStmt *tp_stmt_return(TaipanArena *arena, TpSourceLoc loc,
                       TpExpr *value, bool has_value) {
    TpStmt *s = (TpStmt *)arena_allocz(arena, sizeof(TpStmt), 8);
    if (s) {
        s->kind = TP_STMT_RETURN; s->loc = loc;
        s->data.ret.value = value;
        s->data.ret.has_value = has_value;
    }
    return s;
}

TpStmt *tp_stmt_when(TaipanArena *arena, TpSourceLoc loc,
                     TpExpr *cond, TpStmt *then_branch, TpStmt *otherwise) {
    TpStmt *s = (TpStmt *)arena_allocz(arena, sizeof(TpStmt), 8);
    if (s) {
        s->kind = TP_STMT_WHEN; s->loc = loc;
        s->data.when.cond = cond;
        s->data.when.then_branch = then_branch;
        s->data.when.otherwise = otherwise;
    }
    return s;
}

TpStmt *tp_stmt_while(TaipanArena *arena, TpSourceLoc loc,
                      TpExpr *cond, TpStmt *body) {
    TpStmt *s = (TpStmt *)arena_allocz(arena, sizeof(TpStmt), 8);
    if (s) {
        s->kind = TP_STMT_WHILE; s->loc = loc;
        s->data.while_.cond = cond;
        s->data.while_.body = body;
    }
    return s;
}

TpStmt *tp_stmt_try(TaipanArena *arena, TpSourceLoc loc,
                    TpStmt *try_block, const char *catch_var,
                    TpStmt *catch_block) {
    TpStmt *s = (TpStmt *)arena_allocz(arena, sizeof(TpStmt), 8);
    if (s) {
        s->kind = TP_STMT_TRY; s->loc = loc;
        s->data.try_.try_block = try_block;
        s->data.try_.catch_var = catch_var;
        s->data.try_.catch_block = catch_block;
    }
    return s;
}

TpStmt *tp_stmt_throw(TaipanArena *arena, TpSourceLoc loc, TpExpr *expr) {
    TpStmt *s = (TpStmt *)arena_allocz(arena, sizeof(TpStmt), 8);
    if (s) { s->kind = TP_STMT_THROW; s->loc = loc; s->data.throw_expr = expr; }
    return s;
}

TpStmt *tp_stmt_link_assign(TaipanArena *arena, TpSourceLoc loc,
                            TpExpr *lhs, TpExpr *rhs) {
    TpStmt *s = (TpStmt *)arena_allocz(arena, sizeof(TpStmt), 8);
    if (s) {
        s->kind = TP_STMT_LINK_ASSIGN; s->loc = loc;
        s->data.link_assign.lhs = lhs;
        s->data.link_assign.rhs = rhs;
    }
    return s;
}

TpStmt *tp_stmt_queue(TaipanArena *arena, TpSourceLoc loc,
                      TpQueueScope scope, TpStmt *body) {
    TpStmt *s = (TpStmt *)arena_allocz(arena, sizeof(TpStmt), 8);
    if (s) {
        s->kind = TP_STMT_QUEUE; s->loc = loc;
        s->data.queue_.scope = scope;
        s->data.queue_.body = body;
    }
    return s;
}

TpStmt *tp_stmt_asm(TaipanArena *arena, TpSourceLoc loc, const char *body) {
    TpStmt *s = (TpStmt *)arena_allocz(arena, sizeof(TpStmt), 8);
    if (s) { s->kind = TP_STMT_ASM; s->loc = loc; s->data.asm_.body = body; }
    return s;
}

TpStmt *tp_stmt_block(TaipanArena *arena, TpSourceLoc loc,
                      TpStmt **stmts, size_t count) {
    TpStmt *s = (TpStmt *)arena_allocz(arena, sizeof(TpStmt), 8);
    if (s) {
        s->kind = TP_STMT_BLOCK; s->loc = loc;
        s->data.block.stmts = stmts;
        s->data.block.count = count;
    }
    return s;
}

/*--------------------------------------------------------------------------
 * Declarations
 *------------------------------------------------------------------------*/

TpDecl *tp_decl_fn(TaipanArena *arena, TpSourceLoc loc, bool is_pub,
                   bool is_extern, const char *name, TpParam *params,
                   size_t param_count, TpType *ret_type, bool ret_has_error,
                   const char *ret_error_name, TpStmt *body) {
    TpDecl *d = (TpDecl *)arena_allocz(arena, sizeof(TpDecl), 8);
    if (d) {
        d->kind = TP_DECL_FN; d->loc = loc;
        d->is_pub = is_pub; d->is_extern = is_extern;
        d->data.fn.name = name;
        d->data.fn.params = params;
        d->data.fn.param_count = param_count;
        d->data.fn.ret_type = ret_type;
        d->data.fn.ret_has_error = ret_has_error;
        d->data.fn.ret_error_name = ret_error_name;
        d->data.fn.body = body;
    }
    return d;
}

TpDecl *tp_decl_class(TaipanArena *arena, TpSourceLoc loc, bool is_pub,
                      const char *name, TpField *fields, size_t field_count) {
    TpDecl *d = (TpDecl *)arena_allocz(arena, sizeof(TpDecl), 8);
    if (d) {
        d->kind = TP_DECL_CLASS; d->loc = loc;
        d->is_pub = is_pub;
        d->data.class_.name = name;
        d->data.class_.fields = fields;
        d->data.class_.field_count = field_count;
    }
    return d;
}

TpDecl *tp_decl_extern(TaipanArena *arena, TpSourceLoc loc,
                       TpDecl *fns, size_t fn_count) {
    TpDecl *d = (TpDecl *)arena_allocz(arena, sizeof(TpDecl), 8);
    if (d) {
        d->kind = TP_DECL_EXTERN; d->loc = loc;
        d->data.extern_.fns = fns;
        d->data.extern_.fn_count = fn_count;
    }
    return d;
}

TpDecl *tp_decl_var(TaipanArena *arena, TpSourceLoc loc, bool is_pub,
                    const char *name, TpType *type, TpExpr *init) {
    TpDecl *d = (TpDecl *)arena_allocz(arena, sizeof(TpDecl), 8);
    if (d) {
        d->kind = TP_DECL_VAR; d->loc = loc;
        d->is_pub = is_pub;
        d->data.var.name = name;
        d->data.var.type = type;
        d->data.var.init = init;
    }
    return d;
}

TpDecl *tp_decl_import(TaipanArena *arena, TpSourceLoc loc,
                       const char *module) {
    TpDecl *d = (TpDecl *)arena_allocz(arena, sizeof(TpDecl), 8);
    if (d) {
        d->kind = TP_DECL_IMPORT; d->loc = loc;
        d->data.import_.module = module;
    }
    return d;
}

TpParam *tp_param_create(TaipanArena *arena, TpSourceLoc loc,
                         const char *name, TpType *type, bool is_link) {
    TpParam *p = (TpParam *)arena_allocz(arena, sizeof(TpParam), 8);
    if (p) {
        p->name = name; p->loc = loc;
        p->type = type; p->is_link = is_link;
    }
    return p;
}

TpField *tp_field_create(TaipanArena *arena, TpSourceLoc loc,
                         const char *name, TpType *type, bool is_pub) {
    TpField *f = (TpField *)arena_allocz(arena, sizeof(TpField), 8);
    if (f) {
        f->name = name; f->loc = loc;
        f->type = type; f->is_pub = is_pub;
    }
    return f;
}
