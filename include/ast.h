#ifndef TAIPAN_AST_H
#define TAIPAN_AST_H

/*
 * ast.h — LL(1) Abstract Syntax Tree node definitions (Taipan 0.1)
 *
 * All nodes are allocated from the static Arena (arena.c). The AST is a
 * single-ownership, arena-backed tree: no free() of individual nodes.
 */

#include "arena.h"
#include "diag.h"

#include <stddef.h>
#include <stdbool.h>
#include <stdint.h>

/*--------------------------------------------------------------------------
 * Queue scope (QMM lifetime tiers), used by AST queue statements
 *------------------------------------------------------------------------*/

typedef enum {
    TP_Q_SCOPE_SHORT,      /* `queue short { }` */
    TP_Q_SCOPE_MEDIUM,     /* `queue medium { }` */
    TP_Q_SCOPE_PERSISTENT, /* `queue persistent { }` / module level */
    TP_Q_SCOPE_NONE,       /* no queue context */
} TpQueueScope;

/*--------------------------------------------------------------------------
 * Types
 *------------------------------------------------------------------------*/

typedef enum {
    TP_TYPE_VOID,
    TP_TYPE_BOOL,
    TP_TYPE_U8,
    TP_TYPE_U32,
    TP_TYPE_U64,
    TP_TYPE_I32,
    TP_TYPE_I64,
    TP_TYPE_F64,
    TP_TYPE_RAW,        /* `raw` — opaque byte */
    TP_TYPE_PTR,        /* `*T` */
    TP_TYPE_LINK,       /* `link T` */
    TP_TYPE_NAMED,      /* user-defined class/type name */
    TP_TYPE_FN,         /* function type */
} TpTypeKind;

typedef struct TpType TpType;
typedef struct TpExpr   TpExpr;
typedef struct TpStmt   TpStmt;
typedef struct TpDecl   TpDecl;
typedef struct TpParam  TpParam;
typedef struct TpField  TpField;

struct TpType {
    TpTypeKind kind;
    TpType    *elem;         /* for PTR / LINK / FN */
    const char *name;        /* for NAMED */
    /* Function type: params + return (for fn types / error signatures) */
    TpParam   *fn_params;
    size_t     fn_param_count;
    TpType    *fn_ret;
    bool       fn_has_error; /* `! Err` signature */
    const char *fn_error_name;
};

/*--------------------------------------------------------------------------
 * Expressions
 *------------------------------------------------------------------------*/

typedef enum {
    TP_EXPR_LIT_INT,
    TP_EXPR_LIT_FLOAT,
    TP_EXPR_LIT_BOOL,
    TP_EXPR_LIT_STRING,
    TP_EXPR_LIT_NULL,
    TP_EXPR_IDENT,
    TP_EXPR_SELF,
    TP_EXPR_BINARY,
    TP_EXPR_UNARY,
    TP_EXPR_CALL,
    TP_EXPR_MEMBER,     /* a.b  or  a->b (link cursor) */
    TP_EXPR_LINK_CURSOR,/* cursor->next  (the `->` on a link) */
    TP_EXPR_ASM,        /* inline asm block (value-producing) */
    TP_EXPR_OR_GUARD,   /* `a or b` — short-circuit logical-or with fallback */
    TP_EXPR_PROMOTE,    /* `promote(x)` */
} TpExprKind;

struct TpExpr {
    TpExprKind kind;
    TpType    *type;        /* inferred/declared type */
    TpSourceLoc loc;

    union {
        /* literals */
        int64_t  int_val;
        double   float_val;
        bool     bool_val;
        const char *str_val;

        /* ident / self */
        const char *name;

        /* binary */
        struct { TpExpr *left; const char *op; TpExpr *right; } binary;

        /* unary */
        struct { const char *op; TpExpr *operand; } unary;

        /* call */
        struct { TpExpr *callee; TpExpr **args; size_t arg_count; } call;

        /* member */
        struct { TpExpr *object; const char *field; bool is_link_arrow; } member;

        /* asm block (expression) */
        struct { /* filled by codegen */ void *asm_info; } asm_expr;

        /* or-guard */
        struct { TpExpr *left; TpExpr *right; } or_guard;

        /* promote */
        struct { TpExpr *operand; } promote;
    } data;
};

/*--------------------------------------------------------------------------
 * Statements
 *------------------------------------------------------------------------*/

typedef enum {
    TP_STMT_LET,
    TP_STMT_EXPR,
    TP_STMT_RETURN,
    TP_STMT_WHEN,        /* when / otherwise */
    TP_STMT_WHILE,
    TP_STMT_TRY,         /* try / catch / throw */
    TP_STMT_THROW,
    TP_STMT_ASM,         /* standalone inline asm */
    TP_STMT_LINK_ASSIGN, /* `cursor := found.next` */
    TP_STMT_ASSIGN,      /* `cursor = cursor->next` (plain assignment) */
    TP_STMT_BLOCK,       /* { ... } */
    TP_STMT_QUEUE,       /* `queue short/medium/persistent { }` */
} TpStmtKind;

struct TpStmt {
    TpStmtKind kind;
    TpSourceLoc loc;

    union {
        /* let */
        struct {
            bool is_link;       /* `let x = ...` vs `let cursor = head` (link) */
            bool or_return;     /* `let x = init or return val` guard */
            const char *name;
            TpType *type;       /* may be NULL (infer) */
            TpExpr *init;
            TpExpr *or_return_value;
        } let_;

        /* expr stmt */
        TpExpr *expr;

        /* return */
        struct {
            TpExpr *value;      /* may be NULL */
            bool   has_value;
        } ret;

        /* when: condition + then block + otherwise block */
        struct {
            TpExpr  *cond;
            TpStmt  *then_branch;
            TpStmt  *otherwise; /* NULL if absent */
        } when;

        /* while */
        struct {
            TpExpr *cond;
            TpStmt *body;
        } while_;

        /* try / catch */
        struct {
            TpStmt *try_block;
            const char *catch_var;  /* NULL if `catch` without binding */
            TpStmt *catch_block;
        } try_;

        /* throw */
        TpExpr *throw_expr;

        /* link assign: `lhs := rhs` */
        struct {
            TpExpr *lhs;   /* a link-typed place */
            TpExpr *rhs;
        } link_assign;

        /* plain assign */
        struct {
            TpExpr *lhs;   /* variable place (ident) */
            TpExpr *rhs;
        } assign_;

        /* asm block (statement) */
        struct {
            const char *body; /* raw asm body text */
        } asm_;

        /* block */
        struct {
            TpStmt **stmts;
            size_t   count;
        } block;

        /* queue */
        struct {
            TpQueueScope scope;
            TpStmt       *body;
        } queue_;
    } data;
};

/*--------------------------------------------------------------------------
 * Parameters & Fields
 *------------------------------------------------------------------------*/

struct TpParam {
    const char *name;
    TpType     *type;
    bool        is_link;   /* `link T` param */
    TpSourceLoc loc;
};

struct TpField {
    const char *name;
    TpType     *type;
    bool        is_pub;
    TpSourceLoc loc;
};

/*--------------------------------------------------------------------------
 * Declarations
 *------------------------------------------------------------------------*/

typedef enum {
    TP_DECL_FN,
    TP_DECL_CLASS,
    TP_DECL_EXTERN,     /* extern "C" { ... } */
    TP_DECL_VAR,        /* top-level let */
    TP_DECL_IMPORT,     /* import <module> */
} TpDeclKind;

struct TpDecl {
    TpDeclKind kind;
    TpSourceLoc loc;
    bool        is_pub;
    bool        is_extern;   /* declared inside extern "C" */

    union {
        /* fn */
        struct {
            const char *name;
            TpParam   *params;
            size_t     param_count;
            TpType    *ret_type;
            bool       ret_has_error;
            const char *ret_error_name;
            TpStmt    *body;     /* NULL for extern declarations */
        } fn;

        /* class */
        struct {
            const char *name;
            TpField   *fields;
            size_t     field_count;
        } class_;

        /* extern block: list of fn decls */
        struct {
            TpDecl   *fns;
            size_t    fn_count;
        } extern_;

        /* var */
        struct {
            const char *name;
            TpType     *type;
            TpExpr     *init;
        } var;

        /* import */
        struct {
            const char *module;   /* module name, e.g. "io" */
        } import_;
    } data;
};

/*--------------------------------------------------------------------------
 * Module (translation unit)
 *------------------------------------------------------------------------*/

typedef struct {
    TpDecl **decls;
    size_t   decl_count;
    TpSourceLoc loc;
} TpModule;

/*--------------------------------------------------------------------------
 * Constructor helpers (arena-allocated)
 *------------------------------------------------------------------------*/

TpModule *tp_module_create(TaipanArena *arena);

TpType  *tp_type_create(TaipanArena *arena, TpTypeKind kind);
TpType  *tp_type_ptr(TaipanArena *arena, TpType *elem);
TpType  *tp_type_link(TaipanArena *arena, TpType *elem);
TpType  *tp_type_named(TaipanArena *arena, const char *name);

TpExpr  *tp_expr_int(TaipanArena *arena, TpSourceLoc loc, int64_t v);
TpExpr  *tp_expr_float(TaipanArena *arena, TpSourceLoc loc, double v);
TpExpr  *tp_expr_bool(TaipanArena *arena, TpSourceLoc loc, bool v);
TpExpr  *tp_expr_string(TaipanArena *arena, TpSourceLoc loc, const char *v);
TpExpr  *tp_expr_null(TaipanArena *arena, TpSourceLoc loc);
TpExpr  *tp_expr_ident(TaipanArena *arena, TpSourceLoc loc, const char *name);
TpExpr  *tp_expr_self(TaipanArena *arena, TpSourceLoc loc);
TpExpr  *tp_expr_binary(TaipanArena *arena, TpSourceLoc loc,
                        TpExpr *left, const char *op, TpExpr *right);
TpExpr  *tp_expr_unary(TaipanArena *arena, TpSourceLoc loc,
                       const char *op, TpExpr *operand);
TpExpr  *tp_expr_call(TaipanArena *arena, TpSourceLoc loc,
                      TpExpr *callee, TpExpr **args, size_t arg_count);
TpExpr  *tp_expr_member(TaipanArena *arena, TpSourceLoc loc,
                        TpExpr *object, const char *field, bool is_link_arrow);
TpExpr  *tp_expr_or_guard(TaipanArena *arena, TpSourceLoc loc,
                          TpExpr *left, TpExpr *right);
TpExpr  *tp_expr_promote(TaipanArena *arena, TpSourceLoc loc, TpExpr *operand);

TpStmt  *tp_stmt_let(TaipanArena *arena, TpSourceLoc loc, bool is_link,
                     const char *name, TpType *type, TpExpr *init,
                     bool or_return, TpExpr *or_return_value);
TpStmt  *tp_stmt_expr(TaipanArena *arena, TpSourceLoc loc, TpExpr *expr);
TpStmt  *tp_stmt_return(TaipanArena *arena, TpSourceLoc loc,
                        TpExpr *value, bool has_value);
TpStmt  *tp_stmt_when(TaipanArena *arena, TpSourceLoc loc,
                      TpExpr *cond, TpStmt *then_branch, TpStmt *otherwise);
TpStmt  *tp_stmt_while(TaipanArena *arena, TpSourceLoc loc,
                       TpExpr *cond, TpStmt *body);
TpStmt  *tp_stmt_try(TaipanArena *arena, TpSourceLoc loc,
                     TpStmt *try_block, const char *catch_var, TpStmt *catch_block);
TpStmt  *tp_stmt_throw(TaipanArena *arena, TpSourceLoc loc, TpExpr *expr);
TpStmt  *tp_stmt_link_assign(TaipanArena *arena, TpSourceLoc loc,
                             TpExpr *lhs, TpExpr *rhs);
TpStmt  *tp_stmt_assign(TaipanArena *arena, TpSourceLoc loc,
                        TpExpr *lhs, TpExpr *rhs);
TpStmt  *tp_stmt_asm(TaipanArena *arena, TpSourceLoc loc, const char *body);
TpStmt  *tp_stmt_queue(TaipanArena *arena, TpSourceLoc loc,
                       TpQueueScope scope, TpStmt *body);
TpStmt  *tp_stmt_block(TaipanArena *arena, TpSourceLoc loc,
                       TpStmt **stmts, size_t count);

TpDecl  *tp_decl_fn(TaipanArena *arena, TpSourceLoc loc, bool is_pub, bool is_extern,
                    const char *name, TpParam *params, size_t param_count,
                    TpType *ret_type, bool ret_has_error,
                    const char *ret_error_name, TpStmt *body);
TpDecl  *tp_decl_class(TaipanArena *arena, TpSourceLoc loc, bool is_pub,
                       const char *name, TpField *fields, size_t field_count);
TpDecl  *tp_decl_extern(TaipanArena *arena, TpSourceLoc loc,
                        TpDecl *fns, size_t fn_count);
TpDecl  *tp_decl_var(TaipanArena *arena, TpSourceLoc loc, bool is_pub,
                     const char *name, TpType *type, TpExpr *init);
TpDecl  *tp_decl_import(TaipanArena *arena, TpSourceLoc loc,
                        const char *module);

TpParam *tp_param_create(TaipanArena *arena, TpSourceLoc loc,
                         const char *name, TpType *type, bool is_link);
TpField *tp_field_create(TaipanArena *arena, TpSourceLoc loc,
                         const char *name, TpType *type, bool is_pub);

#endif /* TAIPAN_AST_H */
