#include "lexer.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/*--------------------------------------------------------------------------
 * CPUID detection for SIMD (SSE4.2 / AVX2)
 *------------------------------------------------------------------------*/

static bool cpuid_has_avx2(void) {
    /* CPUID leaf 1: ECX bit 28 = AVX, leaf 7: EBX bit 5 = AVX2 */
    unsigned int eax, ebx, ecx, edx;
    eax = 1;
    __asm__ __volatile__("cpuid"
                         : "=a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx)
                         : "a"(eax));
    bool has_avx = (ecx >> 28) & 1u;
    if (!has_avx) return false;
    eax = 7; ecx = 0;
    __asm__ __volatile__("cpuid"
                         : "=a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx)
                         : "a"(eax), "c"(ecx));
    return (ebx >> 5) & 1u; /* AVX2 */
}

/*--------------------------------------------------------------------------
 * Keyword table (sorted for potential binary search; linear is fine here)
 *------------------------------------------------------------------------*/

typedef struct { const char *word; TpTokKind kind; } Keyword;

static const Keyword g_keywords[] = {
    {"and", TP_TOK_AND}, {"asm", TP_TOK_ASM}, {"catch", TP_TOK_CATCH},
    {"class", TP_TOK_CLASS}, {"clobber", TP_TOK_CLOBBER}, {"else", TP_TOK_OTHERWISE},
    {"export", TP_TOK_EXPORT}, {"extern", TP_TOK_EXTERN}, {"false", TP_TOK_FALSE},
    {"fn", TP_TOK_FN}, {"for", TP_TOK_OTHERWISE}, /* reserved-ish */
    {"if", TP_TOK_WHEN}, /* `when` maps to if/when */
    {"import", TP_TOK_IMPORT}, {"in", TP_TOK_IN}, {"let", TP_TOK_LET},
    {"link", TP_TOK_LINK}, {"medium", TP_TOK_MEDIUM}, {"not", TP_TOK_NOT},
    {"null", TP_TOK_NULL}, {"or", TP_TOK_OR}, {"otherwise", TP_TOK_OTHERWISE},
    {"out", TP_TOK_OUT}, {"persistent", TP_TOK_PERSISTENT}, {"priv", TP_TOK_PRIV},
    {"promote", TP_TOK_PROMOTE}, {"pub", TP_TOK_PUB}, {"queue", TP_TOK_QUEUE},
    {"raw", TP_TOK_RAW}, {"return", TP_TOK_RETURN}, {"self", TP_TOK_SELF},
    {"short", TP_TOK_SHORT}, {"throw", TP_TOK_THROW}, {"true", TP_TOK_TRUE},
    {"try", TP_TOK_TRY}, {"u8", TP_TOK_U8}, {"u32", TP_TOK_U32}, {"u64", TP_TOK_U64},
    {"i32", TP_TOK_I32}, {"i64", TP_TOK_I64}, {"f64", TP_TOK_F64},
    {"bool", TP_TOK_BOOL}, {"void", TP_TOK_VOID}, {"when", TP_TOK_WHEN},
    {"while", TP_TOK_WHILE},
};

#define N_KEYWORDS (sizeof(g_keywords) / sizeof(g_keywords[0]))

TpTokKind tp_lookup_keyword(const char *start, size_t len) {
    for (size_t i = 0; i < N_KEYWORDS; i++) {
        if (strlen(g_keywords[i].word) == len &&
            memcmp(start, g_keywords[i].word, len) == 0) {
            return g_keywords[i].kind;
        }
    }
    return TP_TOK_IDENT;
}

const char *tp_tok_kind_name(TpTokKind kind) {
    switch (kind) {
        case TP_TOK_LPAREN: return "("; case TP_TOK_RPAREN: return ")";
        case TP_TOK_LBRACE: return "{"; case TP_TOK_RBRACE: return "}";
        case TP_TOK_LBRACKET: return "["; case TP_TOK_RBRACKET: return "]";
        case TP_TOK_COMMA: return ","; case TP_TOK_DOT: return ".";
        case TP_TOK_SEMI: return ";"; case TP_TOK_COLON: return ":";
        case TP_TOK_ASSIGN: return "="; case TP_TOK_LINK_ASSIGN: return ":=";
        case TP_TOK_ARROW: return "->"; case TP_TOK_BRANCH: return "=>";
        case TP_TOK_ERROR_SIG: return "!";
        case TP_TOK_EQ: return "=="; case TP_TOK_NEQ: return "!=";
        case TP_TOK_LT: return "<"; case TP_TOK_GT: return ">";
        case TP_TOK_LTE: return "<="; case TP_TOK_GTE: return ">=";
        case TP_TOK_PLUS: return "+"; case TP_TOK_MINUS: return "-";
        case TP_TOK_STAR: return "*"; case TP_TOK_SLASH: return "/";
        case TP_TOK_PERCENT: return "%"; case TP_TOK_AMP: return "&";
        case TP_TOK_PIPE: return "|"; case TP_TOK_CARET: return "^";
        case TP_TOK_TILDE: return "~"; case TP_TOK_BANG: return "!";
        case TP_TOK_SHL: return "<<"; case TP_TOK_SHR: return ">>";
        case TP_TOK_INT: return "integer"; case TP_TOK_FLOAT: return "float";
        case TP_TOK_STRING: return "string"; case TP_TOK_CHAR: return "char";
        case TP_TOK_IDENT: return "identifier";
        case TP_TOK_TRUE: return "true"; case TP_TOK_FALSE: return "false";
        case TP_TOK_NULL: return "null";
        case TP_TOK_IMPORT: return "import"; case TP_TOK_CLASS: return "class";
        case TP_TOK_FN: return "fn"; case TP_TOK_LET: return "let";
        case TP_TOK_PUB: return "pub"; case TP_TOK_PRIV: return "priv";
        case TP_TOK_SELF: return "self"; case TP_TOK_EXTERN: return "extern";
        case TP_TOK_EXPORT: return "export";
        case TP_TOK_QUEUE: return "queue"; case TP_TOK_SHORT: return "short";
        case TP_TOK_MEDIUM: return "medium"; case TP_TOK_PERSISTENT: return "persistent";
        case TP_TOK_PROMOTE: return "promote"; case TP_TOK_LINK: return "link";
        case TP_TOK_RAW: return "raw";
        case TP_TOK_WHEN: return "when"; case TP_TOK_OTHERWISE: return "otherwise";
        case TP_TOK_WHILE: return "while"; case TP_TOK_RETURN: return "return";
        case TP_TOK_TRY: return "try"; case TP_TOK_CATCH: return "catch";
        case TP_TOK_THROW: return "throw"; case TP_TOK_AND: return "and";
        case TP_TOK_OR: return "or"; case TP_TOK_NOT: return "not";
        case TP_TOK_ASM: return "asm"; case TP_TOK_IN: return "in";
        case TP_TOK_OUT: return "out"; case TP_TOK_CLOBBER: return "clobber";
        case TP_TOK_U8: return "u8"; case TP_TOK_U32: return "u32"; case TP_TOK_U64: return "u64";
        case TP_TOK_I32: return "i32"; case TP_TOK_I64: return "i64"; case TP_TOK_F64: return "f64";
        case TP_TOK_BOOL: return "bool"; case TP_TOK_VOID: return "void";
        case TP_TOK_EOF: return "end of file";
        default: return "unknown";
    }
}

/*--------------------------------------------------------------------------
 * Lexer
 *------------------------------------------------------------------------*/

TpLexer *tp_lexer_create(TaipanArena *arena, const char *file,
                         const char *source) {
    TpLexer *lx = (TpLexer *)arena_allocz(arena, sizeof(TpLexer), 8);
    if (!lx) return NULL;
    lx->arena = arena;
    lx->file  = file;
    lx->ptr   = source;
    lx->end   = source + (source ? strlen(source) : 0);
    lx->base  = source;
    lx->loc.file = file;
    lx->loc.line = 1;
    lx->loc.column = 1;
    lx->simd_available = cpuid_has_avx2();
    lx->highlight_mode = false;
    return lx;
}

static void lx_advance(TpLexer *lx, size_t n) {
    for (size_t i = 0; i < n; i++) {
        if (lx->ptr >= lx->end) break;
        if (*lx->ptr == '\n') {
            lx->loc.line++;
            lx->loc.column = 1;
        } else {
            lx->loc.column++;
        }
        lx->ptr++;
    }
}

static bool lx_is_ident_start(char c) {
    return (c == '_') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

static bool lx_is_ident_char(char c) {
    return lx_is_ident_start(c) || (c >= '0' && c <= '9');
}

static bool lx_is_space(char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\v' || c == '\f';
}

static void lx_skip_ws_and_comments(TpLexer *lx) {
    for (;;) {
        while (lx->ptr < lx->end && lx_is_space(*lx->ptr)) {
            lx_advance(lx, 1);
        }
        /* comment: // line or C-style block */
        if (lx->ptr + 1 < lx->end && lx->ptr[0] == '/' && lx->ptr[1] == '/') {
            while (lx->ptr < lx->end && *lx->ptr != '\n') lx_advance(lx, 1);
            continue;
        }
        if (lx->ptr + 1 < lx->end && lx->ptr[0] == '/' && lx->ptr[1] == '*') {
            lx_advance(lx, 2);
            while (lx->ptr + 1 < lx->end &&
                   !(lx->ptr[0] == '*' && lx->ptr[1] == '/')) {
                lx_advance(lx, 1);
            }
            if (lx->ptr + 1 < lx->end) lx_advance(lx, 2); /* consume */
            continue;
        }
        break;
    }
}

static TpToken lx_make_tok(TpLexer *lx, TpTokKind kind, const char *start,
                           size_t len, TpSourceLoc start_loc) {
    (void)lx;
    TpToken t;
    memset(&t, 0, sizeof(t));
    t.kind = kind;
    t.start = start;
    t.len = len;
    t.loc = start_loc;
    return t;
}

static TpToken lx_read_number(TpLexer *lx, const char *start, TpSourceLoc loc) {
    bool is_float = false;
    const char *p = lx->ptr;
    while (p < lx->end && ((*p >= '0' && *p <= '9') || *p == '.')) {
        if (*p == '.') is_float = true;
        p++;
    }
    size_t len = (size_t)(p - lx->ptr);
    lx_advance(lx, len);
    const char *text = lx->ptr - len;
    if (is_float) {
        char buf[64];
        size_t n = len < sizeof(buf) - 1 ? len : sizeof(buf) - 1;
        memcpy(buf, text, n);
        buf[n] = '\0';
        double v = strtod(buf, NULL);
        TpToken t = lx_make_tok(lx, TP_TOK_FLOAT, start, len, loc);
        t.float_val = v;
        return t;
    } else {
        char buf[32];
        size_t n = len < sizeof(buf) - 1 ? len : sizeof(buf) - 1;
        memcpy(buf, text, n);
        buf[n] = '\0';
        long long v = strtoll(buf, NULL, 10);
        TpToken t = lx_make_tok(lx, TP_TOK_INT, start, len, loc);
        t.int_val = v;
        return t;
    }
}

static TpToken lx_read_string(TpLexer *lx, const char *start, TpSourceLoc loc) {
    /* start points at opening quote; lx->ptr just after it */
    const char *p = lx->ptr;
    while (p < lx->end && *p != '"') {
        if (*p == '\\' && p + 1 < lx->end) p++; /* skip escaped */
        p++;
    }
    size_t content_len = (size_t)(p - lx->ptr); /* p at closing quote or end */
    bool closed = (p < lx->end);
    if (closed) p++; /* consume closing quote */
    lx_advance(lx, (size_t)(p - lx->ptr)); /* advance to after closing quote/end */
    /* text = start (opening quote); content lives at text[1..content_len] */
    const char *text = start;
    if (content_len > (size_t)(lx->end - start))
        content_len = (size_t)(lx->end - start);
    /* unescape into arena */
    TaipanArena *a = lx->arena;
    char *buf = (char *)arena_alloc(a, content_len + 1, 1);
    size_t j = 0;
    for (size_t i = 0; i < content_len; i++) {
        char c = text[1 + i];
        if (c == '\\' && i + 1 < content_len) {
            char e = text[1 + i + 1];
            switch (e) {
                case 'n': buf[j++] = '\n'; i++; break;
                case 't': buf[j++] = '\t'; i++; break;
                case 'r': buf[j++] = '\r'; i++; break;
                case '"': buf[j++] = '"'; i++; break;
                case '\\': buf[j++] = '\\'; i++; break;
                default: buf[j++] = c; break;
            }
        } else {
            buf[j++] = c;
        }
    }
    buf[j] = '\0';
    TpToken t = lx_make_tok(lx, TP_TOK_STRING, start, (size_t)(lx->ptr - start), loc);
    t.str_val = buf;
    return t;
}

bool tp_lexer_next(TpLexer *lx, TpToken *tok) {
    if (!lx || !tok) return false;
    lx_skip_ws_and_comments(lx);
    if (lx->ptr < lx->base || lx->ptr > lx->end) {
        tp_diag_error("TP-E1000", &(TpSourceLoc){lx->file, lx->loc.line, lx->loc.column},
                      "lexer internal: scan position out of bounds", "file may contain invalid bytes");
        *tok = lx_make_tok(lx, TP_TOK_EOF, lx->ptr, 0, lx->loc);
        return false;
    }
    if (lx->ptr >= lx->end) {
        *tok = lx_make_tok(lx, TP_TOK_EOF, lx->ptr, 0, lx->loc);
        return false;
    }
    const char *start = lx->ptr;
    TpSourceLoc loc = lx->loc;
    char c = *lx->ptr;

    /* identifier / keyword */
    if (lx_is_ident_start(c)) {
        const char *p = lx->ptr + 1;
        while (p < lx->end && lx_is_ident_char(*p)) p++;
        lx_advance(lx, (size_t)(p - lx->ptr));
        const char *text = start;
        size_t len = (size_t)(lx->ptr - start);
        TpTokKind kind = tp_lookup_keyword(text, len);
        *tok = lx_make_tok(lx, kind, start, len, loc);
        return true;
    }

    /* number */
    if (c >= '0' && c <= '9') {
        *tok = lx_read_number(lx, start, loc);
        return true;
    }

    /* string */
    if (c == '"') {
        lx_advance(lx, 1); /* consume opening quote */
        *tok = lx_read_string(lx, start, loc);
        return true;
    }

    /* char literal */
    if (c == '\'') {
        lx_advance(lx, 1);
        char val = (lx->ptr < lx->end) ? *lx->ptr : '\0';
        if (val == '\\' && lx->ptr + 1 < lx->end) {
            lx_advance(lx, 1);
            char e = *lx->ptr;
            switch (e) {
                case 'n': val = '\n'; break;
                case 't': val = '\t'; break;
                case 'r': val = '\r'; break;
                case '\'': val = '\''; break;
                case '\\': val = '\\'; break;
                default: val = e; break;
            }
            lx_advance(lx, 1);
        } else {
            lx_advance(lx, 1);
        }
        if (lx->ptr < lx->end && *lx->ptr == '\'') lx_advance(lx, 1);
        TpToken t = lx_make_tok(lx, TP_TOK_CHAR, start, (size_t)(lx->ptr - start), loc);
        t.int_val = (int64_t)(unsigned char)val;
        *tok = t;
        return true;
    }

    /* two-char operators first */
    if (lx->ptr >= lx->base && lx->ptr + 1 < lx->end) {
        char c2 = lx->ptr[1];
        /* := */
        if (c == ':' && c2 == '=') { lx_advance(lx, 2);
            *tok = lx_make_tok(lx, TP_TOK_LINK_ASSIGN, start, 2, loc); return true; }
        /* -> */
        if (c == '-' && c2 == '>') { lx_advance(lx, 2);
            *tok = lx_make_tok(lx, TP_TOK_ARROW, start, 2, loc); return true; }
        /* => */
        if (c == '=' && c2 == '>') { lx_advance(lx, 2);
            *tok = lx_make_tok(lx, TP_TOK_BRANCH, start, 2, loc); return true; }
        /* == */
        if (c == '=' && c2 == '=') { lx_advance(lx, 2);
            *tok = lx_make_tok(lx, TP_TOK_EQ, start, 2, loc); return true; }
        /* != */
        if (c == '!' && c2 == '=') { lx_advance(lx, 2);
            *tok = lx_make_tok(lx, TP_TOK_NEQ, start, 2, loc); return true; }
        /* <= */
        if (c == '<' && c2 == '=') { lx_advance(lx, 2);
            *tok = lx_make_tok(lx, TP_TOK_LTE, start, 2, loc); return true; }
        /* >= */
        if (c == '>' && c2 == '=') { lx_advance(lx, 2);
            *tok = lx_make_tok(lx, TP_TOK_GTE, start, 2, loc); return true; }
        /* << */
        if (c == '<' && c2 == '<') { lx_advance(lx, 2);
            *tok = lx_make_tok(lx, TP_TOK_SHL, start, 2, loc); return true; }
        /* >> */
        if (c == '>' && c2 == '>') { lx_advance(lx, 2);
            *tok = lx_make_tok(lx, TP_TOK_SHR, start, 2, loc); return true; }
        /* && */
        if (c == '&' && c2 == '&') { lx_advance(lx, 2);
            *tok = lx_make_tok(lx, TP_TOK_AMP, start, 2, loc); return true; }
        /* || */
        if (c == '|' && c2 == '|') { lx_advance(lx, 2);
            *tok = lx_make_tok(lx, TP_TOK_PIPE, start, 2, loc); return true; }
    }

    /* single-char */
    lx_advance(lx, 1);
    switch (c) {
        case '(': *tok = lx_make_tok(lx, TP_TOK_LPAREN, start, 1, loc); break;
        case ')': *tok = lx_make_tok(lx, TP_TOK_RPAREN, start, 1, loc); break;
        case '{': *tok = lx_make_tok(lx, TP_TOK_LBRACE, start, 1, loc); break;
        case '}': *tok = lx_make_tok(lx, TP_TOK_RBRACE, start, 1, loc); break;
        case '[': *tok = lx_make_tok(lx, TP_TOK_LBRACKET, start, 1, loc); break;
        case ']': *tok = lx_make_tok(lx, TP_TOK_RBRACKET, start, 1, loc); break;
        case ',': *tok = lx_make_tok(lx, TP_TOK_COMMA, start, 1, loc); break;
        case '.': *tok = lx_make_tok(lx, TP_TOK_DOT, start, 1, loc); break;
        case ';': *tok = lx_make_tok(lx, TP_TOK_SEMI, start, 1, loc); break;
        case ':': *tok = lx_make_tok(lx, TP_TOK_COLON, start, 1, loc); break;
        case '=': *tok = lx_make_tok(lx, TP_TOK_ASSIGN, start, 1, loc); break;
        case '!': *tok = lx_make_tok(lx, TP_TOK_ERROR_SIG, start, 1, loc); break;
        case '<': *tok = lx_make_tok(lx, TP_TOK_LT, start, 1, loc); break;
        case '>': *tok = lx_make_tok(lx, TP_TOK_GT, start, 1, loc); break;
        case '+': *tok = lx_make_tok(lx, TP_TOK_PLUS, start, 1, loc); break;
        case '-': *tok = lx_make_tok(lx, TP_TOK_MINUS, start, 1, loc); break;
        case '*': *tok = lx_make_tok(lx, TP_TOK_STAR, start, 1, loc); break;
        case '/': *tok = lx_make_tok(lx, TP_TOK_SLASH, start, 1, loc); break;
        case '%': *tok = lx_make_tok(lx, TP_TOK_PERCENT, start, 1, loc); break;
        case '&': *tok = lx_make_tok(lx, TP_TOK_AMP, start, 1, loc); break;
        case '|': *tok = lx_make_tok(lx, TP_TOK_PIPE, start, 1, loc); break;
        case '^': *tok = lx_make_tok(lx, TP_TOK_CARET, start, 1, loc); break;
        case '~': *tok = lx_make_tok(lx, TP_TOK_TILDE, start, 1, loc); break;
        default: {
            tp_diag_error("TP-E1001", &loc,
                "unexpected character", "check for typos or invalid symbols");
            *tok = lx_make_tok(lx, TP_TOK_EOF, start, 1, loc);
            break;
        }
    }
    return true;
}

bool tp_lexer_peek(TpLexer *lx, TpToken *tok) {
    /* Save state, lex one, restore. */
    const char *saved_ptr = lx->ptr;
    TpSourceLoc saved_loc = lx->loc;
    bool r = tp_lexer_next(lx, tok);
    lx->ptr = saved_ptr;
    lx->loc = saved_loc;
    return r;
}

const char *tp_lexer_cur_ptr(TpLexer *lx) {
    return lx ? lx->ptr : NULL;
}

void tp_lexer_advance_to(TpLexer *lx, const char *target) {
    if (!lx || !target) return;
    if (target < lx->base) target = lx->base;
    if (target > lx->end) target = lx->end;
    lx->ptr = target;
    /* recompute line/column from base to target */
    lx->loc.line = 1;
    lx->loc.column = 1;
    for (const char *q = lx->base; q < lx->ptr; q++) {
        if (*q == '\n') { lx->loc.line++; lx->loc.column = 1; }
        else lx->loc.column++;
    }
}

void tp_lexer_highlight(TpLexer *lx) {
    lx->highlight_mode = true;
    /* Re-lex and emit ANSI highlighted source to stdout. */
    TpToken tok;
    bool first = true;
    const char *prev_end = NULL;
    const char *KW = "\x1b[1;34m";   /* bold blue */
    const char *TYP = "\x1b[1;32m";  /* bold green */
    const char *STR = "\x1b[36m";    /* cyan */
    const char *NUM = "\x1b[33m";    /* yellow */
    const char *OP  = "\x1b[1;31m";  /* bold red */
    const char *ID  = "\x1b[0m";     /* default */
    const char *RST = "\x1b[0m";

    while (tp_lexer_next(lx, &tok)) {
        /* Emit the original source text between the previous token and this
         * one (preserving whitespace and newlines exactly as written). */
        if (!first) {
            fwrite(prev_end, 1, (size_t)(tok.start - prev_end), stdout);
        }
        first = false;
        const char *color = ID;
        switch (tok.kind) {
            case TP_TOK_IMPORT: case TP_TOK_CLASS: case TP_TOK_FN:
            case TP_TOK_LET: case TP_TOK_PUB: case TP_TOK_PRIV:
            case TP_TOK_SELF: case TP_TOK_EXTERN: case TP_TOK_EXPORT:
            case TP_TOK_QUEUE: case TP_TOK_SHORT: case TP_TOK_MEDIUM:
            case TP_TOK_PERSISTENT: case TP_TOK_PROMOTE: case TP_TOK_LINK:
            case TP_TOK_WHEN: case TP_TOK_OTHERWISE: case TP_TOK_WHILE:
            case TP_TOK_RETURN: case TP_TOK_TRY: case TP_TOK_CATCH:
            case TP_TOK_THROW: case TP_TOK_AND: case TP_TOK_OR:
            case TP_TOK_NOT: case TP_TOK_TRUE: case TP_TOK_FALSE:
            case TP_TOK_NULL: case TP_TOK_ASM: case TP_TOK_IN:
            case TP_TOK_OUT: case TP_TOK_CLOBBER: case TP_TOK_RAW:
            case TP_TOK_BOOL: case TP_TOK_VOID: color = KW; break;
            case TP_TOK_U8: case TP_TOK_U32: case TP_TOK_U64:
            case TP_TOK_I32: case TP_TOK_I64: case TP_TOK_F64:
                color = TYP; break;
            case TP_TOK_STRING: case TP_TOK_CHAR: color = STR; break;
            case TP_TOK_INT: case TP_TOK_FLOAT: color = NUM; break;
            case TP_TOK_ASSIGN: case TP_TOK_LINK_ASSIGN: case TP_TOK_ARROW:
            case TP_TOK_BRANCH: case TP_TOK_ERROR_SIG: case TP_TOK_EQ:
            case TP_TOK_NEQ: case TP_TOK_LT: case TP_TOK_GT:
            case TP_TOK_LTE: case TP_TOK_GTE: case TP_TOK_PLUS:
            case TP_TOK_MINUS: case TP_TOK_STAR: case TP_TOK_SLASH:
            case TP_TOK_PERCENT: case TP_TOK_AMP: case TP_TOK_PIPE:
            case TP_TOK_CARET: case TP_TOK_TILDE: case TP_TOK_BANG:
            case TP_TOK_SHL: case TP_TOK_SHR: color = OP; break;
            default: break;
        }
        printf("%s%.*s%s", color, (int)tok.len, tok.start, RST);
        prev_end = tok.start + tok.len;
    }
    printf("\n");
    /* reset lexer to start for potential re-use */
    lx->ptr = (lx->file ? "" : ""); /* not fully reset; highlight is one-shot */
}
