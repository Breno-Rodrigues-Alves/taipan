#ifndef TAIPAN_LEXER_H
#define TAIPAN_LEXER_H

/*
 * lexer.h — Token definitions and lexer state (Taipan 0.1)
 *
 * C17 lexer with optional SIMD (SSE4.2/AVX2 via CPUID) whitespace &
 * comment scanning. Falls back to pure C17 when SIMD is unavailable.
 * Also provides ANSI `--highlight` output.
 */

#include "arena.h"
#include "diag.h"

#include <stddef.h>
#include <stdbool.h>
#include <stdint.h>

typedef enum {
    /* single-char */
    TP_TOK_LPAREN, TP_TOK_RPAREN,
    TP_TOK_LBRACE, TP_TOK_RBRACE,
    TP_TOK_LBRACKET, TP_TOK_RBRACKET,
    TP_TOK_COMMA, TP_TOK_DOT, TP_TOK_SEMI, TP_TOK_COLON,
    /* operators */
    TP_TOK_ASSIGN,          /* = */
    TP_TOK_LINK_ASSIGN,     /* := */
    TP_TOK_ARROW,           /* -> */
    TP_TOK_BRANCH,          /* => */
    TP_TOK_ERROR_SIG,       /* ! */
    TP_TOK_EQ,              /* == */
    TP_TOK_NEQ,             /* != */
    TP_TOK_LT, TP_TOK_GT, TP_TOK_LTE, TP_TOK_GTE,
    TP_TOK_PLUS, TP_TOK_MINUS, TP_TOK_STAR, TP_TOK_SLASH, TP_TOK_PERCENT,
    TP_TOK_AMP, TP_TOK_PIPE, TP_TOK_CARET, TP_TOK_TILDE, TP_TOK_BANG,
    TP_TOK_SHL, TP_TOK_SHR,
    /* literals */
    TP_TOK_INT, TP_TOK_FLOAT, TP_TOK_STRING, TP_TOK_CHAR,
    /* keywords / idents */
    TP_TOK_IDENT,
    TP_TOK_TRUE, TP_TOK_FALSE, TP_TOK_NULL,
    /* structure */
    TP_TOK_IMPORT, TP_TOK_CLASS, TP_TOK_FN, TP_TOK_LET,
    TP_TOK_PUB, TP_TOK_PRIV, TP_TOK_SELF, TP_TOK_EXTERN, TP_TOK_EXPORT,
    /* memory (QMM) & links */
    TP_TOK_QUEUE, TP_TOK_SHORT, TP_TOK_MEDIUM, TP_TOK_PERSISTENT,
    TP_TOK_PROMOTE, TP_TOK_LINK, TP_TOK_RAW,
    /* control & logic */
    TP_TOK_WHEN, TP_TOK_OTHERWISE, TP_TOK_WHILE,
    TP_TOK_RETURN, TP_TOK_TRY, TP_TOK_CATCH, TP_TOK_THROW,
    TP_TOK_AND, TP_TOK_OR, TP_TOK_NOT,
    /* low-level & types */
    TP_TOK_ASM, TP_TOK_IN, TP_TOK_OUT, TP_TOK_CLOBBER,
    TP_TOK_U8, TP_TOK_U32, TP_TOK_U64,
    TP_TOK_I32, TP_TOK_I64, TP_TOK_F64,
    TP_TOK_BOOL, TP_TOK_VOID,
    /* end */
    TP_TOK_EOF,
} TpTokKind;

typedef struct {
    TpTokKind kind;
    const char *start;   /* source pointer (arena-owned file text) */
    size_t     len;      /* byte length of token */
    TpSourceLoc loc;     /* start location */
    /* literal values */
    int64_t    int_val;
    double     float_val;
    bool       bool_val;
    const char *str_val; /* arena-owned */
} TpToken;

typedef struct {
    TaipanArena *arena;
    const char *file;          /* arena-owned */
    const char *base;          /* start of source buffer (bounds check) */
    const char *ptr;           /* current scan position */
    const char *end;           /* end of source */
    TpSourceLoc loc;           /* current location */
    bool        simd_available;/* CPUID-reported AVX2/SSE4.2 */
    bool        highlight_mode;
} TpLexer;

/* Create a lexer over `source` (arena-owned, must outlive the lexer). */
TpLexer *tp_lexer_create(TaipanArena *arena, const char *file,
                         const char *source);

/* Lex the next token into `tok`. Returns false at EOF / on error
 * (error is emitted via tp_diag_emit). */
bool tp_lexer_next(TpLexer *lx, TpToken *tok);

/* Peek at the next token without consuming. */
bool tp_lexer_peek(TpLexer *lx, TpToken *tok);

/* Return the current scan position. */
const char *tp_lexer_cur_ptr(TpLexer *lx);

/* Advance the scan position to `target` (must lie within [base, end]). */
void tp_lexer_advance_to(TpLexer *lx, const char *target);

/* Produce ANSI-highlighted copy of the source (--highlight). */
void tp_lexer_highlight(TpLexer *lx);

/* Human-readable token kind name (for diagnostics). */
const char *tp_tok_kind_name(TpTokKind kind);

/* Keyword lookup: returns matching keyword kind or TP_TOK_IDENT. */
TpTokKind tp_lookup_keyword(const char *start, size_t len);

#endif /* TAIPAN_LEXER_H */
