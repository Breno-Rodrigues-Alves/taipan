#include "parser.h"
#include "ast.h"

#include <string.h>
#include <stdio.h>

/*--------------------------------------------------------------------------
 * Parser state
 *------------------------------------------------------------------------*/

typedef struct {
    TpLexer    *lx;
    TaipanArena *arena;
    TpToken     cur;
    bool        has_cur;
    bool        eof;
} TpParser;

static void parser_next(TpParser *p) {
    if (p->eof) { p->has_cur = false; return; }
    if (!tp_lexer_next(p->lx, &p->cur)) {
        p->eof = true;
        p->has_cur = false;
    } else {
        p->has_cur = true;
    }
}

static void parser_init(TpParser *p, TpLexer *lx, TaipanArena *arena) {
    p->lx = lx;
    p->arena = arena;
    p->has_cur = false;
    p->eof = false;
    parser_next(p);
}

static bool parser_at(TpParser *p, TpTokKind k) {
    return p->has_cur && p->cur.kind == k;
}

static bool parser_consume(TpParser *p, TpTokKind k, TpToken *out) {
    if (!p->has_cur || p->cur.kind != k) return false;
    if (out) *out = p->cur;
    parser_next(p);
    return true;
}

static TpSourceLoc cur_loc(TpParser *p) {
    if (p->has_cur) return p->cur.loc;
    return (TpSourceLoc){NULL, 0, 0};
}

static TpToken parser_expect(TpParser *p, TpTokKind k, const char *what) {
    TpSourceLoc loc = cur_loc(p);
    if (!p->has_cur || p->cur.kind != k) {
        const char *got = (p->has_cur && !p->eof) ? tp_tok_kind_name(p->cur.kind) : "end of file";
        tp_diag_error("TP-E1002", &loc, what, got);
        TpToken bad; memset(&bad, 0, sizeof(bad));
        bad.kind = k; bad.loc = loc;
        return bad;
    }
    TpToken tok = p->cur;
    parser_next(p);
    return tok;
}

/*--------------------------------------------------------------------------
 * Types
 *------------------------------------------------------------------------*/

static TpType *parse_type(TpParser *p) {
    TaipanArena *a = p->arena;
    bool is_link = false;
    if (parser_at(p, TP_TOK_LINK)) { is_link = true; parser_next(p); }

    /* '*' prefix: pointer(s) */
    int ptr_count = 0;
    while (parser_at(p, TP_TOK_STAR)) { ptr_count++; parser_next(p); }

    TpToken *t = p->has_cur ? &p->cur : NULL;
    TpSourceLoc loc = t ? t->loc : (TpSourceLoc){NULL,0,0};
    if (!t) {
        tp_diag_error("TP-E1003", &loc, "expected type", "provide a type annotation");
        return tp_type_named(a, "void");
    }

    TpTypeKind kind;
    const char *name = NULL;
    size_t tlen = 0;
    switch (t->kind) {
        case TP_TOK_U8:   kind = TP_TYPE_U8; break;
        case TP_TOK_U32:  kind = TP_TYPE_U32; break;
        case TP_TOK_U64:  kind = TP_TYPE_U64; break;
        case TP_TOK_I32:  kind = TP_TYPE_I32; break;
        case TP_TOK_I64:  kind = TP_TYPE_I64; break;
        case TP_TOK_F64:  kind = TP_TYPE_F64; break;
        case TP_TOK_BOOL: kind = TP_TYPE_BOOL; break;
        case TP_TOK_VOID: kind = TP_TYPE_VOID; break;
        case TP_TOK_RAW:  kind = TP_TYPE_RAW; break;
        case TP_TOK_IDENT: kind = TP_TYPE_NAMED; name = t->start; tlen = t->len; break;
        default:
            tp_diag_error("TP-E1003", &t->loc, "expected type",
                          tp_tok_kind_name(t->kind));
            parser_next(p);
            return tp_type_named(a, "void");
    }
    parser_next(p);

    TpType *pt = tp_type_create(a, kind);
    if (kind == TP_TYPE_NAMED) pt->name = arena_strndup(a, name, tlen);

    /* apply pointer prefix(es) */
    while (ptr_count-- > 0) pt = tp_type_ptr(a, pt);

    /* no trailing '*' suffix in Taipan; '*' is prefix only */
    if (is_link) return tp_type_link(a, pt);
    return pt;
}

static TpParam *parse_param(TpParser *p) {
    TaipanArena *a = p->arena;
    TpToken *t = p->has_cur ? &p->cur : NULL;
    TpSourceLoc loc = t ? t->loc : (TpSourceLoc){NULL,0,0};
    bool is_link = false;
    if (parser_at(p, TP_TOK_LINK)) { is_link = true; parser_next(p); t = p->has_cur ? &p->cur : NULL; loc = t ? t->loc : loc; }
    if (!t || t->kind != TP_TOK_IDENT) {
        tp_diag_error("TP-E1004", &loc, "expected parameter name", "name the parameter");
        if (t) parser_next(p);
        return tp_param_create(a, loc, "?", tp_type_named(a,"void"), false);
    }
    char *name = arena_strndup(a, t->start, t->len);
    TpSourceLoc nloc = t->loc;
    parser_next(p);
    parser_expect(p, TP_TOK_COLON, "expected ':' after parameter name");
    TpType *type = parse_type(p);
    return tp_param_create(a, nloc, name, type, is_link);
}

/*--------------------------------------------------------------------------
 * Expressions (precedence climbing)
 *------------------------------------------------------------------------*/

typedef enum {
    PC_OR, PC_AND, PC_CMP, PC_SUM, PC_PROD, PC_UNARY, PC_POSTFIX, PC_PRIMARY
} Prec;

static int prec_of(TpTokKind k) {
    switch (k) {
        case TP_TOK_OR:   return PC_OR;
        case TP_TOK_AND:  return PC_AND;
        case TP_TOK_EQ: case TP_TOK_NEQ:
        case TP_TOK_LT: case TP_TOK_GT:
        case TP_TOK_LTE: case TP_TOK_GTE: return PC_CMP;
        case TP_TOK_PLUS: case TP_TOK_MINUS: return PC_SUM;
        case TP_TOK_STAR: case TP_TOK_SLASH: case TP_TOK_PERCENT: return PC_PROD;
        default: return -1;
    }
}

static TpExpr *parse_primary(TpParser *p);
static TpExpr *parse_expr_prec(TpParser *p, Prec min_prec);

static TpExpr *parse_postfix(TpParser *p, TpExpr *expr) {
    TaipanArena *a = p->arena;
    for (;;) {
        TpToken *t = p->has_cur ? &p->cur : NULL;
        if (!t) break;
        if (t->kind == TP_TOK_LPAREN) {
            parser_next(p);
            /* args: fixed cap array */
            TpExpr *argsbuf[8];
            TpExpr **args = argsbuf;
            size_t nargs = 0, cap = 8;
            if (!parser_at(p, TP_TOK_RPAREN)) {
                for (;;) {
                    if (nargs == cap) {
                        cap *= 2;
                        args = (TpExpr**)arena_alloc(a, cap*sizeof(TpExpr*), 8);
                        memcpy(args, argsbuf, 8*sizeof(TpExpr*));
                    }
                    args[nargs++] = parse_expr_prec(p, PC_PRIMARY);
                    if (!parser_consume(p, TP_TOK_COMMA, NULL)) break;
                }
            }
            parser_expect(p, TP_TOK_RPAREN, "expected ')' after call arguments");
            TpExpr *call = tp_expr_call(a, expr->loc, expr, args, nargs);
            expr = call;
            continue;
        }
        if (t->kind == TP_TOK_DOT || t->kind == TP_TOK_ARROW) {
            bool is_link_arrow = (t->kind == TP_TOK_ARROW);
            parser_next(p);
            TpToken *ft = p->has_cur ? &p->cur : NULL;
            if (!ft || ft->kind != TP_TOK_IDENT) {
                tp_diag_error("TP-E1005", ft ? &ft->loc : &t->loc,
                              "expected field name after '.' or '->'",
                              "name the member");
                if (ft) parser_next(p);
                break;
            }
            char *fname = arena_strndup(a, ft->start, ft->len);
            parser_next(p);
            expr = tp_expr_member(a, expr->loc, expr, fname, is_link_arrow);
            continue;
        }
        break;
    }
    return expr;
}

static TpExpr *parse_primary(TpParser *p) {
    TaipanArena *a = p->arena;
    TpToken *t = p->has_cur ? &p->cur : NULL;
    if (!t) {
        tp_diag_error("TP-E1006", &(TpSourceLoc){NULL,0,0},
                      "unexpected end of expression", "provide an expression");
        return tp_expr_int(a, (TpSourceLoc){NULL,0,0}, 0);
    }
    TpSourceLoc loc = t->loc;
    switch (t->kind) {
        case TP_TOK_INT: {
            int64_t v = t->int_val; parser_next(p);
            return tp_expr_int(a, loc, v);
        }
        case TP_TOK_FLOAT: {
            double v = t->float_val; parser_next(p);
            return tp_expr_float(a, loc, v);
        }
        case TP_TOK_STRING: {
            const char *v = t->str_val; parser_next(p);
            return tp_expr_string(a, loc, v);
        }
        case TP_TOK_CHAR: {
            int64_t v = t->int_val; parser_next(p);
            return tp_expr_int(a, loc, v);
        }
        case TP_TOK_TRUE: { parser_next(p); return tp_expr_bool(a, loc, true); }
        case TP_TOK_FALSE: { parser_next(p); return tp_expr_bool(a, loc, false); }
        case TP_TOK_NULL: { parser_next(p); return tp_expr_null(a, loc); }
        case TP_TOK_SELF: { parser_next(p); return tp_expr_self(a, loc); }
        case TP_TOK_IDENT: {
            char *name = arena_strndup(a, t->start, t->len);
            TpSourceLoc nloc = t->loc;
            parser_next(p);
            return tp_expr_ident(a, nloc, name);
        }
        case TP_TOK_LPAREN: {
            parser_next(p);
            TpExpr *e = parse_expr_prec(p, PC_PRIMARY);
            parser_expect(p, TP_TOK_RPAREN, "expected ')'");
            return e;
        }
        default:
            tp_diag_error("TP-E1007", &loc, "unexpected token in expression",
                          tp_tok_kind_name(t->kind));
            parser_next(p);
            return tp_expr_int(a, loc, 0);
    }
}

static TpExpr *parse_expr_prec(TpParser *p, Prec min_prec) {
    TaipanArena *a = p->arena;
    TpToken *t = p->has_cur ? &p->cur : NULL;
    TpSourceLoc loc = t ? t->loc : (TpSourceLoc){NULL,0,0};

    TpExpr *expr;
    if (t && (t->kind == TP_TOK_MINUS || t->kind == TP_TOK_PLUS ||
              t->kind == TP_TOK_BANG || t->kind == TP_TOK_TILDE ||
              t->kind == TP_TOK_NOT)) {
        const char *op;
        switch (t->kind) {
            case TP_TOK_MINUS: op = "-"; break;
            case TP_TOK_PLUS:  op = "+"; break;
            case TP_TOK_BANG:  op = "!"; break;
            case TP_TOK_TILDE: op = "~"; break;
            case TP_TOK_NOT:   op = "not"; break;
            default: op = "?"; break;
        }
        parser_next(p);
        TpExpr *operand = parse_expr_prec(p, PC_UNARY);
        expr = tp_expr_unary(a, loc, op, operand);
    } else {
        expr = parse_primary(p);
        expr = parse_postfix(p, expr);
    }

    for (;;) {
        TpToken *ct = p->has_cur ? &p->cur : NULL;
        if (!ct) break;
        int prec = prec_of(ct->kind);
        if (prec < 0 || prec < (int)min_prec) break;
        const char *op = tp_tok_kind_name(ct->kind);
        parser_next(p);
        TpExpr *rhs = parse_expr_prec(p, (Prec)(prec + 1));
        expr = tp_expr_binary(a, expr->loc, expr, op, rhs);
    }
    return expr;
}

static TpExpr *parse_expr(TpParser *p) {
    return parse_expr_prec(p, PC_OR); /* weakest infix precedence first */
}

/*--------------------------------------------------------------------------
 * Statements
 *------------------------------------------------------------------------*/

static TpStmt *parse_stmt(TpParser *p);

static TpStmt *parse_block(TpParser *p) {
    TaipanArena *a = p->arena;
    TpToken *t = p->has_cur ? &p->cur : NULL;
    TpSourceLoc loc = t ? t->loc : (TpSourceLoc){NULL,0,0};
    parser_expect(p, TP_TOK_LBRACE, "expected '{'");
    TpStmt **stmts = (TpStmt**)arena_alloc(a, 8*sizeof(TpStmt*), 8);
    size_t count = 0, cap = 8;
    while (!parser_at(p, TP_TOK_RBRACE) && !p->eof) {
        if (count == cap) {
            cap *= 2;
            TpStmt **np = (TpStmt**)arena_alloc(a, cap*sizeof(TpStmt*), 8);
            memcpy(np, stmts, count*sizeof(TpStmt*));
            stmts = np;
        }
        stmts[count++] = parse_stmt(p);
    }
    parser_expect(p, TP_TOK_RBRACE, "expected '}' to close block");
    return tp_stmt_block(a, loc, stmts, count);
}

static TpStmt *parse_stmt(TpParser *p) {
    TaipanArena *a = p->arena;
    TpToken *t = p->has_cur ? &p->cur : NULL;
    if (!t) return tp_stmt_block(a, (TpSourceLoc){NULL,0,0}, NULL, 0);
    TpSourceLoc loc = t->loc;

    switch (t->kind) {
        case TP_TOK_LET: {
            parser_next(p);
            bool is_link = false;
            if (parser_at(p, TP_TOK_LINK)) { is_link = true; parser_next(p); }
            TpToken *nt = p->has_cur ? &p->cur : NULL;
            if (!nt || nt->kind != TP_TOK_IDENT) {
                tp_diag_error("TP-E1008", nt ? &nt->loc : &loc,
                              "expected name after 'let'", "name the variable");
                if (nt) parser_next(p);
                static const char anon[] = "x";
                nt = &(TpToken){.kind=TP_TOK_IDENT,.start=anon};
            }
            char *name = arena_strndup(a, nt->start, nt->len);
            parser_next(p);
            TpType *type = NULL;
            if (parser_at(p, TP_TOK_COLON)) { parser_next(p); type = parse_type(p); }
            bool has_init = parser_consume(p, TP_TOK_ASSIGN, NULL);
            TpExpr *init = NULL;
            bool or_return = false;
            TpExpr *or_ret = NULL;
            if (has_init) {
                /* Parse the initializer with `or` (weakest) left out so that
                 * an `or return` guard is recognized at the statement level. */
                init = parse_expr_prec(p, PC_AND);
                if (parser_at(p, TP_TOK_OR)) {
                    parser_next(p);
                    TpToken *rt = p->has_cur ? &p->cur : NULL;
                    if (rt && rt->kind == TP_TOK_RETURN) {
                        parser_next(p);
                        or_ret = parse_expr(p);
                        or_return = true;
                    } else {
                        tp_diag_error("TP-E1015", rt ? &rt->loc : &loc,
                                      "expected 'return' after 'or' in let guard",
                                      "use 'let x = init or return val'");
                    }
                }
            }
            parser_consume(p, TP_TOK_SEMI, NULL);
            return tp_stmt_let(a, loc, is_link, name, type, init,
                               or_return, or_ret);
        }
        case TP_TOK_RETURN: {
            parser_next(p);
            bool has_value = false;
            TpExpr *value = NULL;
            if (!parser_at(p, TP_TOK_SEMI)) {
                value = parse_expr(p);
                has_value = true;
            }
            parser_consume(p, TP_TOK_SEMI, NULL);
            return tp_stmt_return(a, loc, value, has_value);
        }
        case TP_TOK_WHEN: {
            parser_next(p);
            TpExpr *cond = parse_expr(p);
            if (parser_at(p, TP_TOK_BRANCH)) parser_next(p); /* optional => */
            TpStmt *then_branch = parse_block(p);
            TpStmt *otherwise = NULL;
            if (parser_at(p, TP_TOK_OTHERWISE)) {
                parser_next(p);
                if (parser_at(p, TP_TOK_LBRACE)) {
                    otherwise = parse_block(p);
                } else if (parser_at(p, TP_TOK_WHEN)) {
                    otherwise = parse_stmt(p);
                } else {
                    tp_diag_error("TP-E1009", &loc,
                                  "expected '{' after 'otherwise'",
                                  "provide an otherwise block");
                }
            }
            return tp_stmt_when(a, loc, cond, then_branch, otherwise);
        }
        case TP_TOK_WHILE: {
            parser_next(p);
            TpExpr *cond = parse_expr(p);
            TpStmt *body = parse_block(p);
            return tp_stmt_while(a, loc, cond, body);
        }
        case TP_TOK_TRY: {
            parser_next(p);
            TpStmt *try_block = parse_block(p);
            const char *catch_var = NULL;
            TpStmt *catch_block = NULL;
            if (parser_at(p, TP_TOK_CATCH)) {
                parser_next(p);
                TpToken *ct = p->has_cur ? &p->cur : NULL;
                if (ct && ct->kind == TP_TOK_IDENT) {
                    catch_var = arena_strndup(a, ct->start, ct->len);
                    parser_next(p);
                }
                catch_block = parse_block(p);
            }
            return tp_stmt_try(a, loc, try_block, catch_var, catch_block);
        }
        case TP_TOK_THROW: {
            parser_next(p);
            TpExpr *expr = parse_expr(p);
            parser_consume(p, TP_TOK_SEMI, NULL);
            return tp_stmt_throw(a, loc, expr);
        }
        case TP_TOK_ASM: {
            parser_next(p);
            parser_expect(p, TP_TOK_LPAREN, "expected '(' after asm");
            parser_expect(p, TP_TOK_IDENT, "expected asm architecture");
            parser_expect(p, TP_TOK_RPAREN, "expected ')' after asm arch");
            /* Body starts right after the '{' (ptr already advanced past it). */
            const char *body_start = tp_lexer_cur_ptr(p->lx);
            parser_expect(p, TP_TOK_LBRACE, "expected '{' for asm body");
            /* Capture raw body text up to the matching '}'. */
            int depth = 1;
            const char *q = body_start;
            while (q < p->lx->end && depth > 0) {
                if (*q == '{') depth++;
                else if (*q == '}') depth--;
                q++;
            }
            size_t body_len = (size_t)((q - 1) - body_start);
            char *body = arena_strndup(a, body_start, body_len);
            tp_lexer_advance_to(p->lx, q); /* move past '}' */
            parser_next(p);                /* refresh p->cur from new position */
            parser_consume(p, TP_TOK_SEMI, NULL);
            return tp_stmt_asm(a, loc, body);
        }
        case TP_TOK_QUEUE: {
            parser_next(p);
            TpQueueScope scope = TP_Q_SCOPE_SHORT;
            TpToken *qt = p->has_cur ? &p->cur : NULL;
            if (qt && (qt->kind == TP_TOK_SHORT ||
                       qt->kind == TP_TOK_MEDIUM ||
                       qt->kind == TP_TOK_PERSISTENT)) {
                if (qt->kind == TP_TOK_SHORT) scope = TP_Q_SCOPE_SHORT;
                else if (qt->kind == TP_TOK_MEDIUM) scope = TP_Q_SCOPE_MEDIUM;
                else scope = TP_Q_SCOPE_PERSISTENT;
                parser_next(p);
            } else {
                tp_diag_error("TP-E1014", &loc,
                              "expected 'short'/'medium'/'persistent' after 'queue'",
                              "specify a queue tier");
            }
            TpStmt *body = parse_block(p);
            return tp_stmt_queue(a, loc, scope, body);
        }
        case TP_TOK_LBRACE:
            return parse_block(p);
        default: {
            TpExpr *expr = parse_expr(p);
            if (parser_at(p, TP_TOK_ASSIGN)) {
                /* Assignment: `place = expr` (ident or member place). */
                parser_next(p); /* '=' */
                TpExpr *rhs = parse_expr(p);
                parser_consume(p, TP_TOK_SEMI, NULL);
                return tp_stmt_assign(a, loc, expr, rhs);
            }
            if (parser_at(p, TP_TOK_LINK_ASSIGN)) {
                parser_next(p);
                TpExpr *rhs = parse_expr(p);
                parser_consume(p, TP_TOK_SEMI, NULL);
                return tp_stmt_link_assign(a, loc, expr, rhs);
            }
            parser_consume(p, TP_TOK_SEMI, NULL);
            return tp_stmt_expr(a, loc, expr);
        }
    }
}

/*--------------------------------------------------------------------------
 * Declarations
 *------------------------------------------------------------------------*/

static TpDecl *parse_fn_decl(TpParser *p, bool is_pub, bool is_extern,
                             TpSourceLoc loc) {
    TaipanArena *a = p->arena;
    parser_next(p); /* fn */
    TpToken *nt = p->has_cur ? &p->cur : NULL;
    if (!nt || nt->kind != TP_TOK_IDENT) {
        tp_diag_error("TP-E1010", nt ? &nt->loc : &loc,
                      "expected function name after 'fn'", "name the function");
        if (nt) parser_next(p);
        static const char anon[] = "anon";
        nt = &(TpToken){.kind=TP_TOK_IDENT,.start=anon};
    }
    char *name = arena_strndup(a, nt->start, nt->len);
    parser_next(p);

    parser_expect(p, TP_TOK_LPAREN, "expected '(' after function name");
    TpParam *params = (TpParam*)arena_alloc(a, 4*sizeof(TpParam), 8);
    size_t nparam = 0, cap = 4;
    if (!parser_at(p, TP_TOK_RPAREN)) {
        for (;;) {
            if (nparam == cap) {
                cap *= 2;
                TpParam *np = (TpParam*)arena_alloc(a, cap*sizeof(TpParam), 8);
                memcpy(np, params, nparam*sizeof(TpParam));
                params = np;
            }
            params[nparam++] = *parse_param(p);
            if (!parser_consume(p, TP_TOK_COMMA, NULL)) break;
        }
    }
    parser_expect(p, TP_TOK_RPAREN, "expected ')' after parameters");

    TpType *ret_type = tp_type_named(a, "void");
    bool ret_has_error = false;
    char *err_name = NULL;
    if (parser_at(p, TP_TOK_ARROW)) {
        parser_next(p);
        ret_type = parse_type(p);
    }
    if (parser_at(p, TP_TOK_ERROR_SIG)) {
        parser_next(p);
        ret_has_error = true;
        TpToken *et = p->has_cur ? &p->cur : NULL;
        if (et && et->kind == TP_TOK_IDENT) {
            err_name = arena_strndup(a, et->start, et->len);
            parser_next(p);
        }
    }

    TpStmt *body = NULL;
    if (!is_extern && parser_at(p, TP_TOK_LBRACE)) {
        body = parse_block(p);
    } else if (is_extern) {
        /* extern fn: no body; ';' is optional in this prototype */
        parser_consume(p, TP_TOK_SEMI, NULL);
    } else {
        tp_diag_error("TP-E1011", &loc, "expected function body",
                      "provide a block or declare with extern");
    }
    return tp_decl_fn(a, loc, is_pub, is_extern, name, params, nparam,
                      ret_type, ret_has_error, err_name, body);
}

static TpDecl *parse_class_decl(TpParser *p, bool is_pub, TpSourceLoc loc) {
    TaipanArena *a = p->arena;
    parser_next(p); /* class */
    TpToken *nt = p->has_cur ? &p->cur : NULL;
    if (!nt || nt->kind != TP_TOK_IDENT) {
        tp_diag_error("TP-E1012", nt ? &nt->loc : &loc,
                      "expected class name after 'class'", "name the class");
        if (nt) parser_next(p);
        static const char anon[] = "Anon";
        nt = &(TpToken){.kind=TP_TOK_IDENT,.start=anon};
    }
    char *name = arena_strndup(a, nt->start, nt->len);
    parser_next(p);
    parser_expect(p, TP_TOK_LBRACE, "expected '{' after class name");
    TpField *fields = (TpField*)arena_alloc(a, 4*sizeof(TpField), 8);
    size_t nfield = 0, cap = 4;
    while (!parser_at(p, TP_TOK_RBRACE) && !p->eof) {
        bool fpub = true;
        if (parser_at(p, TP_TOK_PRIV)) { fpub = false; parser_next(p); }
        else if (parser_at(p, TP_TOK_PUB)) { parser_next(p); }
        TpToken *ft = p->has_cur ? &p->cur : NULL;
        if (!ft || ft->kind != TP_TOK_IDENT) break;
        char *fname = arena_strndup(a, ft->start, ft->len);
        TpSourceLoc floc = ft->loc;
        parser_next(p);
        parser_expect(p, TP_TOK_COLON, "expected ':' after field name");
        TpType *ftype = parse_type(p);
        if (nfield == cap) {
            cap *= 2;
            TpField *np = (TpField*)arena_alloc(a, cap*sizeof(TpField), 8);
            memcpy(np, fields, nfield*sizeof(TpField));
            fields = np;
        }
        fields[nfield++] = *tp_field_create(a, floc, fname, ftype, fpub);
        parser_consume(p, TP_TOK_SEMI, NULL);
        parser_consume(p, TP_TOK_COMMA, NULL);
    }
    parser_expect(p, TP_TOK_RBRACE, "expected '}' to close class");
    return tp_decl_class(a, loc, is_pub, name, fields, nfield);
}

static TpDecl *parse_decl(TpParser *p) {
    TaipanArena *a = p->arena;
    TpToken *t = p->has_cur ? &p->cur : NULL;
    if (!t) return NULL;
    TpSourceLoc loc = t->loc;
    bool is_pub = false;
    if (t->kind == TP_TOK_PUB) { is_pub = true; parser_next(p); t = p->has_cur ? &p->cur : NULL; }
    if (t && t->kind == TP_TOK_PRIV) { parser_next(p); t = p->has_cur ? &p->cur : NULL; }
    if (t && t->kind == TP_TOK_EXPORT) { is_pub = true; parser_next(p); t = p->has_cur ? &p->cur : NULL; }

    if (!t) return NULL;
    switch (t->kind) {
        case TP_TOK_FN:
            return parse_fn_decl(p, is_pub, false, loc);
        case TP_TOK_CLASS:
            return parse_class_decl(p, is_pub, loc);
        case TP_TOK_EXTERN: {
            parser_next(p);
            TpToken *strt = p->has_cur ? &p->cur : NULL;
            if (strt && strt->kind == TP_TOK_STRING) parser_next(p);
            parser_expect(p, TP_TOK_LBRACE, "expected '{' after extern \"C\"");
            TpDecl *fns = (TpDecl*)arena_alloc(a, 4*sizeof(TpDecl), 8);
            size_t nfn = 0, cap = 4;
            while (!parser_at(p, TP_TOK_RBRACE) && !p->eof) {
                if (nfn == cap) {
                    cap *= 2;
                    TpDecl *np = (TpDecl*)arena_alloc(a, cap*sizeof(TpDecl), 8);
                    memcpy(np, fns, nfn*sizeof(TpDecl));
                    fns = np;
                }
                fns[nfn++] = *parse_fn_decl(p, is_pub, true, loc);
            }
            parser_expect(p, TP_TOK_RBRACE, "expected '}' to close extern block");
            return tp_decl_extern(a, loc, fns, nfn);
        }
        case TP_TOK_LET: {
            TpStmt *s = parse_stmt(p);
            return tp_decl_var(a, loc, is_pub, s->data.let_.name,
                               s->data.let_.type, s->data.let_.init);
        }
        case TP_TOK_IMPORT: {
            parser_next(p); /* import */
            TpToken *mt = p->has_cur ? &p->cur : NULL;
            if (!mt || mt->kind != TP_TOK_IDENT) {
                tp_diag_error("TP-E1016", mt ? &mt->loc : &loc,
                              "expected module name after 'import'",
                              "e.g. 'import io'");
                if (mt) parser_next(p);
                static const char anon[] = "io";
                mt = &(TpToken){.kind=TP_TOK_IDENT,.start=anon};
            }
            char *module = arena_strndup(a, mt->start, mt->len);
            parser_next(p);
            /* support dotted paths: import foo.bar.baz */
            while (parser_consume(p, TP_TOK_DOT, NULL)) {
                TpToken *pt = p->has_cur ? &p->cur : NULL;
                if (!pt || pt->kind != TP_TOK_IDENT) {
                    tp_diag_error("TP-E1017", pt ? &pt->loc : &loc,
                                  "expected identifier after '.' in import",
                                  "provide a module path component");
                    if (pt) parser_next(p);
                    break;
                }
                /* For v0.1 we keep only the top-level module name. */
                parser_next(p);
            }
            return tp_decl_import(a, loc, module);
        }
        default:
            tp_diag_error("TP-E1013", &loc,
                          "unexpected top-level declaration",
                          "expected fn, class, extern, or let");
            parser_next(p);
            return NULL;
    }
}

bool tp_parse_module(TpLexer *lx, TaipanArena *arena, TpModule **out_module) {
    TpParser p;
    parser_init(&p, lx, arena);
    TpModule *mod = tp_module_create(arena);
    size_t cap = 16;
    mod->decls = (TpDecl**)arena_alloc(arena, cap*sizeof(TpDecl*), 8);
    while (!p.eof) {
        TpDecl *d = parse_decl(&p);
        if (d) {
            if (mod->decl_count == cap) {
                cap *= 2;
                TpDecl **np = (TpDecl**)arena_alloc(arena, cap*sizeof(TpDecl*), 8);
                memcpy(np, mod->decls, mod->decl_count*sizeof(TpDecl*));
                mod->decls = np;
            }
            mod->decls[mod->decl_count++] = d;
        }
    }
    *out_module = mod;
    return true;
}

void tp_ast_dump(const TpModule *mod, int indent) {
    for (size_t i = 0; i < mod->decl_count; i++) {
        const TpDecl *d = mod->decls[i];
        for (int k = 0; k < indent; k++) putchar(' ');
        if (d->kind == TP_DECL_FN) {
            printf("fn %s (%zu params) -> kind%d\n",
                   d->data.fn.name, d->data.fn.param_count,
                   (int)d->data.fn.ret_type->kind);
        } else if (d->kind == TP_DECL_CLASS) {
            printf("class %s (%zu fields)\n", d->data.class_.name, d->data.class_.field_count);
        } else if (d->kind == TP_DECL_EXTERN) {
            printf("extern block (%zu fns)\n", d->data.extern_.fn_count);
        } else if (d->kind == TP_DECL_IMPORT) {
            printf("import %s\n", d->data.import_.module ? d->data.import_.module : "?");
        } else {
            printf("var %s\n", d->data.var.name ? d->data.var.name : "?");
        }
    }
}
