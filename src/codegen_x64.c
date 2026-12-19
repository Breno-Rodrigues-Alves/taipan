#include "codegen.h"

#include <stdio.h>
#include <string.h>
#include <stdarg.h>

/*
 * codegen_x64.c — x86_64 NASM emitter (System V AMD64 ABI) with DWARF.
 *
 * Emits NASM assembly text for a TpModule. Expressions compile to "result in
 * rax". Locals live in fixed stack slots. `queue` blocks call the QMM runtime
 * (tp_qmm_enter / tp_qmm_exit). Inline asm blocks are emitted verbatim.
 */

/*--------------------------------------------------------------------------
 * Emission buffer (arena-backed growable string)
 *------------------------------------------------------------------------*/

typedef struct {
    TaipanArena *arena;
    char        *buf;
    size_t       len;
    size_t       cap;
} Emit;

static void emit_init(Emit *e, TaipanArena *arena) {
    e->arena = arena;
    e->cap   = 4096;
    e->buf   = (char *)arena_alloc(arena, e->cap, 1);
    e->len   = 0;
    e->buf[0] = '\0';
}

static void emit_putc(Emit *e, char c) {
    if (e->len + 1 >= e->cap) {
        e->cap *= 2;
        char *nb = (char *)arena_alloc(e->arena, e->cap, 1);
        memcpy(nb, e->buf, e->len);
        e->buf = nb;
    }
    e->buf[e->len++] = c;
    e->buf[e->len] = '\0';
}

static void emit_puts(Emit *e, const char *s) {
    while (*s) emit_putc(e, *s++);
}

static void emit_fmt(Emit *e, const char *fmt, ...) {
    char tmp[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(tmp, sizeof(tmp), fmt, ap);
    va_end(ap);
    emit_puts(e, tmp);
}

/*--------------------------------------------------------------------------
 * Codegen context
 *------------------------------------------------------------------------*/

typedef struct {
    const char *name;
    TpType     *type;
    int         offset;
    int         size;
} CgField;

typedef struct {
    const char *name;
    CgField    *fields;
    size_t      count;
    int         size;
} CgClass;

typedef struct {
    Emit         e;
    const TpModule *mod;
    int          label_seq;
    bool         dwarf;
    int          source_line;
    const char  *source_file;
    /* class field layouts (built from module class declarations) */
    CgClass     *classes;
    size_t       n_classes;
    size_t       cap_classes;
    /* true if `import io` is present (enables built-in io.print/io.println) */
    bool         io_imported;
    /* stack slot holding the QMM queue handle during a `queue` block */
    int          qmm_handle_offset;
    /* current function locals */
    const char **loc_names;
    int          *loc_offsets;
    bool        *loc_is_class;
    size_t       loc_count;
    size_t       loc_cap;
    int          next_stack_offset;
    /* collected string literals for .rodata */
    const char **str_lits;
    size_t       n_str_lits;
    size_t       cap_str_lits;
    /* Peephole optimizer: last two emitted instructions for pattern matching */
    char        *last_insn1;
    char        *last_insn2;
} Cg;

static int cg_next_label(Cg *cg) { return cg->label_seq++; }

/* forward declaration */
static int cg_class_size(Cg *cg, const char *name);

static void cg_dwarf_loc(Cg *cg, const TpSourceLoc *loc) {
    if (!cg->dwarf || !loc || !loc->file) return;
    int line = (int)loc->line;
    if (line == cg->source_line) return;
    cg->source_line = line;
    /* NASM %line directive: %line <line>+<column> "<filename>"
     * Generates DWARF .debug_line entries that LLDB can resolve. */
    emit_fmt(&cg->e, "%%line %d+0 \"%s\"\n", line, loc->file);
}

static void cg_dwarf_file(Cg *cg, const char *file) {
    if (!cg->dwarf || !file) return;
    emit_fmt(&cg->e, "%%line 1+0 \"%s\"\n", file);
}

static int cg_local_offset(Cg *cg, const char *name) {
    for (size_t i = 0; i < cg->loc_count; i++)
        if (strcmp(cg->loc_names[i], name) == 0) return cg->loc_offsets[i];
    return 0;
}

static int cg_local_is_class(Cg *cg, const char *name) {
    for (size_t i = 0; i < cg->loc_count; i++)
        if (strcmp(cg->loc_names[i], name) == 0) return cg->loc_is_class[i];
    return 0;
}

static int cg_alloc_local(Cg *cg, const char *name, int size, bool is_class) {
    for (size_t i = 0; i < cg->loc_count; i++)
        if (strcmp(cg->loc_names[i], name) == 0) return cg->loc_offsets[i];
    if (cg->loc_count == cg->loc_cap) {
        size_t nc = cg->loc_cap ? cg->loc_cap * 2 : 8;
        const char **nn = (const char **)arena_alloc(cg->e.arena,
            nc * sizeof(const char *), 8);
        int *no = (int *)arena_alloc(cg->e.arena, nc * sizeof(int), 8);
        bool *nc2 = (bool *)arena_alloc(cg->e.arena, nc * sizeof(bool), 8);
        if (cg->loc_names) {
            memcpy(nn, cg->loc_names, cg->loc_count * sizeof(const char *));
            memcpy(no, cg->loc_offsets, cg->loc_count * sizeof(int));
            memcpy(nc2, cg->loc_is_class, cg->loc_count * sizeof(bool));
        }
        cg->loc_names = nn; cg->loc_offsets = no; cg->loc_is_class = nc2;
        cg->loc_cap = nc;
    }
    cg->next_stack_offset -= size;
    int off = cg->next_stack_offset;
    cg->loc_names[cg->loc_count] = name;
    cg->loc_offsets[cg->loc_count] = off;
    cg->loc_is_class[cg->loc_count] = is_class;
    cg->loc_count++;
    return off;
}

static int cg_string_index(Cg *cg, const char *val) {
    for (size_t i = 0; i < cg->n_str_lits; i++)
        if (strcmp(cg->str_lits[i], val) == 0) return (int)i;
    if (cg->n_str_lits == cg->cap_str_lits) {
        size_t nc = cg->cap_str_lits ? cg->cap_str_lits * 2 : 8;
        const char **nn = (const char **)arena_alloc(cg->e.arena,
            nc * sizeof(const char *), 8);
        if (cg->str_lits)
            memcpy(nn, cg->str_lits, cg->n_str_lits * sizeof(const char *));
        cg->str_lits = nn;
        cg->cap_str_lits = nc;
    }
    cg->str_lits[cg->n_str_lits] = val;
    return (int)cg->n_str_lits++;
}

static void cg_collect_strings_expr(Cg *cg, TpExpr *e) {
    if (!e) return;
    if (e->kind == TP_EXPR_LIT_STRING) { (void)cg_string_index(cg, e->data.str_val); return; }
    switch (e->kind) {
        case TP_EXPR_BINARY:
            cg_collect_strings_expr(cg, e->data.binary.left);
            cg_collect_strings_expr(cg, e->data.binary.right);
            break;
        case TP_EXPR_UNARY:
            cg_collect_strings_expr(cg, e->data.unary.operand);
            break;
        case TP_EXPR_CALL:
            cg_collect_strings_expr(cg, e->data.call.callee);
            for (size_t i = 0; i < e->data.call.arg_count; i++)
                cg_collect_strings_expr(cg, e->data.call.args[i]);
            break;
        case TP_EXPR_MEMBER:
            cg_collect_strings_expr(cg, e->data.member.object);
            break;
        case TP_EXPR_OR_GUARD:
            cg_collect_strings_expr(cg, e->data.or_guard.left);
            cg_collect_strings_expr(cg, e->data.or_guard.right);
            break;
        case TP_EXPR_PROMOTE:
            cg_collect_strings_expr(cg, e->data.promote.operand);
            break;
        default: break;
    }
}

static void cg_collect_strings_stmt(Cg *cg, TpStmt *s) {
    if (!s) return;
    switch (s->kind) {
        case TP_STMT_LET:
            cg_collect_strings_expr(cg, s->data.let_.init);
            break;
        case TP_STMT_EXPR:
            cg_collect_strings_expr(cg, s->data.expr);
            break;
        case TP_STMT_RETURN:
            cg_collect_strings_expr(cg, s->data.ret.value);
            break;
        case TP_STMT_WHEN:
            cg_collect_strings_expr(cg, s->data.when.cond);
            cg_collect_strings_stmt(cg, s->data.when.then_branch);
            cg_collect_strings_stmt(cg, s->data.when.otherwise);
            break;
        case TP_STMT_WHILE:
            cg_collect_strings_expr(cg, s->data.while_.cond);
            cg_collect_strings_stmt(cg, s->data.while_.body);
            break;
        case TP_STMT_TRY:
            cg_collect_strings_stmt(cg, s->data.try_.try_block);
            cg_collect_strings_stmt(cg, s->data.try_.catch_block);
            break;
        case TP_STMT_THROW:
            cg_collect_strings_expr(cg, s->data.throw_expr);
            break;
        case TP_STMT_LINK_ASSIGN:
            cg_collect_strings_expr(cg, s->data.link_assign.lhs);
            cg_collect_strings_expr(cg, s->data.link_assign.rhs);
            break;
        case TP_STMT_ASSIGN:
            cg_collect_strings_expr(cg, s->data.assign_.lhs);
            cg_collect_strings_expr(cg, s->data.assign_.rhs);
            break;
        case TP_STMT_BLOCK:
            for (size_t i = 0; i < s->data.block.count; i++)
                cg_collect_strings_stmt(cg, s->data.block.stmts[i]);
            break;
        case TP_STMT_QUEUE:
            cg_collect_strings_stmt(cg, s->data.queue_.body);
            break;
        case TP_STMT_ASM:
            break;
        default: break;
    }
}

static void cg_collect_strings_module(Cg *cg, const TpModule *mod) {
    for (size_t i = 0; i < mod->decl_count; i++) {
        const TpDecl *d = mod->decls[i];
        if (d->kind == TP_DECL_VAR)
            cg_collect_strings_expr(cg, d->data.var.init);
        else if (d->kind == TP_DECL_FN)
            cg_collect_strings_stmt(cg, d->data.fn.body);
    }
}

/*--------------------------------------------------------------------------
 * Expression -> rax
 *------------------------------------------------------------------------*/

static int cg_type_size(Cg *cg, TpType *t) {
    (void)cg;
    if (!t) return 8;
    switch (t->kind) {
        case TP_TYPE_U8: return 1;
        case TP_TYPE_U32: return 4;
        case TP_TYPE_I32: return 4;
        case TP_TYPE_U64: case TP_TYPE_I64: case TP_TYPE_F64: return 8;
        case TP_TYPE_PTR: case TP_TYPE_LINK: return 8;
        case TP_TYPE_NAMED: {
            /* class-typed values are references (addresses): 8 bytes. */
            return 8;
        }
        default: return 8;
    }
}

/* Return the byte size of a class type by name, or 0 if unknown. */
static int cg_class_size(Cg *cg, const char *name) {
    for (size_t i = 0; i < cg->n_classes; i++)
        if (strcmp(cg->classes[i].name, name) == 0) return cg->classes[i].size;
    return 0;
}

/* Return the byte offset of a field within a class, or -1 if unknown.
 * If `field_type_out` is non-NULL, set it to the field's type. */
static int cg_field_offset(Cg *cg, const char *class_name, const char *field_name,
                           TpType **field_type_out) {
    for (size_t i = 0; i < cg->n_classes; i++) {
        if (strcmp(cg->classes[i].name, class_name) != 0) continue;
        for (size_t j = 0; j < cg->classes[i].count; j++) {
            if (strcmp(cg->classes[i].fields[j].name, field_name) == 0) {
                if (field_type_out) *field_type_out = cg->classes[i].fields[j].type;
                return cg->classes[i].fields[j].offset;
            }
        }
    }
    return -1;
}

static void cg_expr(Cg *cg, TpExpr *e);

static void cg_load_var(Cg *cg, const char *name) {
    int off = cg_local_offset(cg, name);
    if (cg_local_is_class(cg, name))
        emit_fmt(&cg->e, "\tlea rax, [rbp%+d]\n", off);   /* class: address of storage */
    else
        emit_fmt(&cg->e, "\tmov rax, [rbp%+d]\n", off);   /* scalar/link: load value */
}

static void cg_store_var(Cg *cg, const char *name, int size) {
    int off = cg_local_offset(cg, name);
    if (size == 1) emit_fmt(&cg->e, "\tmov [rbp%+d], al\n", off);
    else if (size == 4) emit_fmt(&cg->e, "\tmov [rbp%+d], eax\n", off);
    else emit_fmt(&cg->e, "\tmov [rbp%+d], rax\n", off);
}

static void cg_expr(Cg *cg, TpExpr *e) {
    if (!e) return;
    cg_dwarf_loc(cg, &e->loc);

    switch (e->kind) {
        case TP_EXPR_LIT_INT:
            emit_fmt(&cg->e, "\tmov rax, %lld\n", (long long)e->data.int_val);
            break;
        case TP_EXPR_LIT_FLOAT:
            emit_puts(&cg->e, "\txor rax, rax\n"); /* TODO: float const */
            break;
        case TP_EXPR_LIT_BOOL:
            emit_fmt(&cg->e, "\tmov rax, %d\n", e->data.bool_val ? 1 : 0);
            break;
        case TP_EXPR_LIT_NULL:
            emit_puts(&cg->e, "\txor rax, rax\n");
            break;
        case TP_EXPR_LIT_STRING: {
            int si = cg_string_index(cg, e->data.str_val);
            emit_fmt(&cg->e, "\tlea rax, [rel str%d]\n", si);
            break;
        }
        case TP_EXPR_IDENT: {
            cg_load_var(cg, e->data.name);
            break;
        }
        case TP_EXPR_SELF:
            emit_puts(&cg->e, "\tmov rax, rdi\n");
            break;
        case TP_EXPR_BINARY: {
            TpExpr *l = e->data.binary.left;
            TpExpr *r = e->data.binary.right;
            const char *op = e->data.binary.op;
            cg_expr(cg, l);
            /* left operand is now in rax; push it, evaluate right, then pop
               the left into rbx and combine (per-operator branches pop rbx). */
            emit_puts(&cg->e, "\tpush rax\n");
            cg_expr(cg, r);
            if (strcmp(op, "+")==0) { emit_puts(&cg->e, "\tpop rbx\n"); emit_puts(&cg->e, "\tadd rax, rbx\n"); }
            else if (strcmp(op, "-")==0) { emit_puts(&cg->e, "\tpop r10\n"); emit_puts(&cg->e, "\tsub rax, r10\n"); }
            else if (strcmp(op, "*")==0) { emit_puts(&cg->e, "\tpop r10\n"); emit_puts(&cg->e, "\timul rax, r10\n"); }
            else if (strcmp(op, "/")==0) {
                emit_puts(&cg->e, "\tmov r10, rax\n");
                emit_puts(&cg->e, "\tpop rax\n");
                emit_puts(&cg->e, "\tcqo\n");
                emit_puts(&cg->e, "\tidiv r10\n");
            } else if (strcmp(op, "==")==0) {
                emit_puts(&cg->e, "\tpop r10\n");
                emit_puts(&cg->e, "\tcmp rax, r10\n");
                emit_puts(&cg->e, "\tsete al\n\tmovzx rax, al\n");
            } else if (strcmp(op, "!=")==0) {
                emit_puts(&cg->e, "\tpop r10\n");
                emit_puts(&cg->e, "\tcmp rax, r10\n");
                emit_puts(&cg->e, "\tsetne al\n\tmovzx rax, al\n");
            } else if (strcmp(op, "<")==0) {
                emit_puts(&cg->e, "\tpop r10\n");
                emit_puts(&cg->e, "\tcmp r10, rax\n");
                emit_puts(&cg->e, "\tsetl al\n\tmovzx rax, al\n");
            } else if (strcmp(op, ">")==0) {
                emit_puts(&cg->e, "\tpop r10\n");
                emit_puts(&cg->e, "\tcmp r10, rax\n");
                emit_puts(&cg->e, "\tsetg al\n\tmovzx rax, al\n");
            } else if (strcmp(op, "<=")==0) {
                emit_puts(&cg->e, "\tpop r10\n");
                emit_puts(&cg->e, "\tcmp r10, rax\n");
                emit_puts(&cg->e, "\tsetle al\n\tmovzx rax, al\n");
            } else if (strcmp(op, ">=")==0) {
                emit_puts(&cg->e, "\tpop r10\n");
                emit_puts(&cg->e, "\tcmp r10, rax\n");
                emit_puts(&cg->e, "\tsetge al\n\tmovzx rax, al\n");
            } else if (strcmp(op, "and")==0 || strcmp(op, "&&")==0) {
                emit_puts(&cg->e, "\tpop r10\n\tand rax, r10\n");
            } else if (strcmp(op, "or")==0 || strcmp(op, "||")==0) {
                emit_puts(&cg->e, "\tpop r10\n\tor rax, r10\n");
            }
            break;
        }
        case TP_EXPR_UNARY: {
            const char *op = e->data.unary.op;
            cg_expr(cg, e->data.unary.operand);
            if (strcmp(op, "-")==0) emit_puts(&cg->e, "\tneg rax\n");
            else if (strcmp(op, "!")==0 || strcmp(op, "not")==0) {
                emit_puts(&cg->e, "\ttest rax, rax\n\tsetz al\n\tmovzx rax, al\n");
            }
            break;
        }
        case TP_EXPR_CALL: {
            /* Built-in io module: io.print(str) / io.println(str) */
            if (e->data.call.callee->kind == TP_EXPR_MEMBER) {
                TpExpr *obj = e->data.call.callee->data.member.object;
                if (obj->kind == TP_EXPR_IDENT &&
                    strcmp(obj->data.name, "io") == 0) {
                    const char *field = e->data.call.callee->data.member.field;
                    if (strcmp(field, "print") == 0 ||
                        strcmp(field, "println") == 0) {
                        if (e->data.call.arg_count > 0)
                            cg_expr(cg, e->data.call.args[0]);
                        else
                            emit_puts(&cg->e, "\txor rax, rax\n");
                        emit_puts(&cg->e, "\tmov rdi, rax\n");
                        emit_puts(&cg->e, "\tcall puts\n");
                        break;
                    }
                }
            }
            const char *regs6[] = {"rdi","rsi","rdx","rcx","r8","r9"};
            for (size_t i = 0; i < e->data.call.arg_count; i++) {
                cg_expr(cg, e->data.call.args[i]);
                emit_fmt(&cg->e, "\tmov %s, rax\n", regs6[i]);
            }
            if (e->data.call.callee->kind == TP_EXPR_IDENT) {
                emit_fmt(&cg->e, "\tcall %s\n", e->data.call.callee->data.name);
            } else {
                cg_expr(cg, e->data.call.callee);
                emit_puts(&cg->e, "\tcall rax\n");
            }
            break;
        }
        case TP_EXPR_MEMBER: {
            cg_expr(cg, e->data.member.object);
            /* Resolve the field offset within the object's class layout. */
            const char *class_name = NULL;
            TpType *ot = e->data.member.object ? e->data.member.object->type : NULL;
            if (ot) {
                if (ot->kind == TP_TYPE_NAMED) class_name = ot->name;
                else if (ot->kind == TP_TYPE_LINK || ot->kind == TP_TYPE_PTR)
                    class_name = ot->elem && ot->elem->kind == TP_TYPE_NAMED
                        ? ot->elem->name : NULL;
            }
            int off = -1;
            if (class_name)
                off = cg_field_offset(cg, class_name, e->data.member.field, NULL);
            if (off >= 0) {
                emit_fmt(&cg->e, "\tadd rax, %d\n", off);
                emit_puts(&cg->e, "\tmov rax, [rax]\n");
            } else {
                /* fallback: single deref */
                emit_puts(&cg->e, "\tmov rax, [rax]\n");
            }
            break;
        }
        case TP_EXPR_OR_GUARD: {
            int end = cg_next_label(cg);
            cg_expr(cg, e->data.or_guard.left);
            emit_puts(&cg->e, "\ttest rax, rax\n");
            emit_fmt(&cg->e, "\tjnz L_or_end_%d\n", end);
            cg_expr(cg, e->data.or_guard.right);
            emit_fmt(&cg->e, "L_or_end_%d:\n", end);
            break;
        }
        case TP_EXPR_PROMOTE:
            cg_expr(cg, e->data.promote.operand);
            break;
        default:
            emit_puts(&cg->e, "\txor rax, rax\n");
            break;
    }
}

/*--------------------------------------------------------------------------
 * Statements
 *------------------------------------------------------------------------*/

static void cg_stmt(Cg *cg, TpStmt *s);

static void cg_queue_enter(Cg *cg, TpQueueScope scope);
static void cg_queue_exit(Cg *cg);

static void cg_block(Cg *cg, TpStmt *block) {
    if (!block) return;
    if (block->kind == TP_STMT_BLOCK) {
        for (size_t i = 0; i < block->data.block.count; i++)
            cg_stmt(cg, block->data.block.stmts[i]);
    } else {
        cg_stmt(cg, block);
    }
}

static void cg_stmt(Cg *cg, TpStmt *s);

static bool is_valid_reg(const char *reg);
static bool is_stack_pointer(const char *reg);

/* Emit a typed inline asm block. Understands `in(REG) VAR`, `out(REG) VAR`,
 * `clobber REG` directives and raw x86_64 instructions. Validates registers
 * and clobbers, emitting [TP-E201] on invalid usage. */
static void cg_emit_asm_block(Cg *cg, const char *body, const TpSourceLoc *loc) {
    typedef struct { const char *reg; const char *var; } Out;
    Out outs[8];
    size_t nout = 0;
    char line[256];
    const char *p = body;
    while (*p) {
        size_t i = 0;
        while (*p && *p != '\n' && i < sizeof(line) - 1) line[i++] = *p++;
        if (*p == '\n') p++;
        line[i] = '\0';
        char *s = line;
        while (*s == ' ' || *s == '\t') s++;
        if (*s == '\0') continue;
        if (s[0] == '/' && s[1] == '/') continue;
        char reg[16], var[64];
        if (sscanf(s, "in(%15[^)]) %63s", reg, var) == 2) {
            if (!is_valid_reg(reg)) {
                tp_diag_error("TP-E201", loc,
                    "Invalid register in asm 'in()' directive",
                    "Use a valid x86_64 register (rax, rbx, rcx, rdx, rsi, rdi, rbp, r8-r15, etc.)");
                continue;
            }
            if (is_stack_pointer(reg)) {
                tp_diag_error("TP-E201", loc,
                    "Stack pointer (rsp) cannot be used as an asm input register",
                    "Use a general-purpose register instead of rsp");
                continue;
            }
            int off = cg_local_offset(cg, var);
            emit_fmt(&cg->e, "\tmov %s, [rbp%+d]\n", reg, off);
            continue;
        }
        if (sscanf(s, "out(%15[^)]) %63s", reg, var) == 2) {
            if (!is_valid_reg(reg)) {
                tp_diag_error("TP-E201", loc,
                    "Invalid register in asm 'out()' directive",
                    "Use a valid x86_64 register");
                continue;
            }
            if (is_stack_pointer(reg)) {
                tp_diag_error("TP-E201", loc,
                    "Stack pointer (rsp) cannot be used as an asm output register",
                    "Use a general-purpose register instead of rsp");
                continue;
            }
            if (nout < sizeof(outs) / sizeof(outs[0])) {
                outs[nout].reg = arena_strndup(cg->e.arena, reg, strlen(reg));
                outs[nout].var = arena_strndup(cg->e.arena, var, strlen(var));
                nout++;
            }
            continue;
        }
        if (sscanf(s, "clobber %15s", reg) == 1) {
            if (!is_valid_reg(reg)) {
                tp_diag_error("TP-E201", loc,
                    "Invalid register in asm 'clobber' directive",
                    "Use a valid x86_64 register");
                continue;
            }
            if (is_stack_pointer(reg)) {
                tp_diag_error("TP-E201", loc,
                    "Stack pointer (rsp) cannot be listed as a clobbered register",
                    "Do not clobber rsp; it would corrupt the stack frame");
                continue;
            }
            continue;
        }
        /* raw instruction, emit verbatim */
        emit_fmt(&cg->e, "\t%s\n", s);
    }
    for (size_t i = 0; i < nout; i++) {
        int off = cg_local_offset(cg, outs[i].var);
        emit_fmt(&cg->e, "\tmov [rbp%+d], %s\n", off, outs[i].reg);
    }
}

static void cg_stmt(Cg *cg, TpStmt *s) {
    if (!s) return;
    cg_dwarf_loc(cg, &s->loc);

    switch (s->kind) {
        case TP_STMT_LET: {
            bool is_class = (s->data.let_.type &&
                             s->data.let_.type->kind == TP_TYPE_NAMED);
            int size = is_class ? cg_class_size(cg, s->data.let_.type->name)
                                : cg_type_size(cg, s->data.let_.type);
            cg_alloc_local(cg, s->data.let_.name, size, is_class);
            if (s->data.let_.init) {
                cg_expr(cg, s->data.let_.init);
                cg_store_var(cg, s->data.let_.name, size);
            } else if (!is_class) {
                /* class locals keep uninitialized storage; address via lea. */
                emit_puts(&cg->e, "\txor rax, rax\n");
                cg_store_var(cg, s->data.let_.name, size);
            }
            if (s->data.let_.or_return && s->data.let_.or_return_value) {
                int skip = cg_next_label(cg);
                emit_puts(&cg->e, "\ttest rax, rax\n");
                emit_fmt(&cg->e, "\tjnz L_or_skip_%d\n", skip);
                cg_expr(cg, s->data.let_.or_return_value);
                emit_puts(&cg->e, "\tmov rsp, rbp\n\tpop rbp\n\tret\n");
                emit_fmt(&cg->e, "L_or_skip_%d:\n", skip);
            }
            break;
        }
        case TP_STMT_ASSIGN: {
            if (s->data.assign_.lhs->kind == TP_EXPR_IDENT) {
                cg_expr(cg, s->data.assign_.rhs);
                cg_store_var(cg, s->data.assign_.lhs->data.name, 8);
            } else if (s->data.assign_.lhs->kind == TP_EXPR_MEMBER) {
                TpExpr *obj = s->data.assign_.lhs->data.member.object;
                const char *class_name = NULL;
                TpType *ot = obj ? obj->type : NULL;
                if (ot) {
                    if (ot->kind == TP_TYPE_NAMED) class_name = ot->name;
                    else if (ot->kind == TP_TYPE_LINK || ot->kind == TP_TYPE_PTR)
                        class_name = ot->elem && ot->elem->kind == TP_TYPE_NAMED
                            ? ot->elem->name : NULL;
                }
                int off = -1;
                if (class_name)
                    off = cg_field_offset(cg, class_name, s->data.assign_.lhs->data.member.field, NULL);
                if (off < 0) off = 0;
                cg_expr(cg, obj);                 /* rax = object addr */
                emit_puts(&cg->e, "\tpush rax\n");
                emit_fmt(&cg->e, "\tadd rax, %d\n", off);   /* rax = field addr */
                emit_puts(&cg->e, "\tpush rax\n");
                cg_expr(cg, s->data.assign_.rhs);            /* rax = rhs */
                emit_puts(&cg->e, "\tmov rbx, rax\n");
                emit_puts(&cg->e, "\tpop rax\n");            /* rax = field addr */
                emit_puts(&cg->e, "\tmov [rax], rbx\n");     /* *field = rhs */
            }
            break;
        }
        case TP_STMT_EXPR:
            cg_expr(cg, s->data.expr);
            break;
        case TP_STMT_RETURN: {
            if (s->data.ret.has_value && s->data.ret.value)
                cg_expr(cg, s->data.ret.value);
            else
                emit_puts(&cg->e, "\txor rax, rax\n");
            emit_puts(&cg->e, "\tmov rsp, rbp\n\tpop rbp\n\tret\n");
            break;
        }
        case TP_STMT_WHEN: {
            int end = cg_next_label(cg);
            cg_expr(cg, s->data.when.cond);
            emit_puts(&cg->e, "\ttest rax, rax\n");
            emit_fmt(&cg->e, "\tjz L_when_end_%d\n", end);
            cg_stmt(cg, s->data.when.then_branch);
            emit_fmt(&cg->e, "L_when_end_%d:\n", end);
            if (s->data.when.otherwise) {
                int oend = cg_next_label(cg);
                cg_expr(cg, s->data.when.cond);
                emit_puts(&cg->e, "\ttest rax, rax\n");
                emit_fmt(&cg->e, "\tjnz L_when_oend_%d\n", oend);
                cg_stmt(cg, s->data.when.otherwise);
                emit_fmt(&cg->e, "L_when_oend_%d:\n", oend);
            }
            break;
        }
        case TP_STMT_WHILE: {
            int start = cg_next_label(cg);
            int end = cg_next_label(cg);
            emit_fmt(&cg->e, "L_while_start_%d:\n", start);
            cg_expr(cg, s->data.while_.cond);
            emit_puts(&cg->e, "\ttest rax, rax\n");
            emit_fmt(&cg->e, "\tjz L_while_end_%d\n", end);
            cg_stmt(cg, s->data.while_.body);
            emit_fmt(&cg->e, "\tjmp L_while_start_%d\n", start);
            emit_fmt(&cg->e, "L_while_end_%d:\n", end);
            break;
        }
        case TP_STMT_TRY:
            cg_stmt(cg, s->data.try_.try_block);
            if (s->data.try_.catch_block) cg_stmt(cg, s->data.try_.catch_block);
            break;
        case TP_STMT_THROW: {
            cg_expr(cg, s->data.throw_expr);
            emit_puts(&cg->e, "\tmov rdi, rax\n\tcall _tp_throw\n");
            break;
        }
        case TP_STMT_LINK_ASSIGN: {
            cg_expr(cg, s->data.link_assign.rhs);      /* rax = rhs value/addr */
            if (s->data.link_assign.lhs->kind == TP_EXPR_IDENT) {
                cg_store_var(cg, s->data.link_assign.lhs->data.name, 8);
            } else if (s->data.link_assign.lhs->kind == TP_EXPR_MEMBER) {
                TpExpr *obj = s->data.link_assign.lhs->data.member.object;
                const char *class_name = NULL;
                TpType *ot = obj ? obj->type : NULL;
                if (ot) {
                    if (ot->kind == TP_TYPE_NAMED) class_name = ot->name;
                    else if (ot->kind == TP_TYPE_LINK || ot->kind == TP_TYPE_PTR)
                        class_name = ot->elem && ot->elem->kind == TP_TYPE_NAMED
                            ? ot->elem->name : NULL;
                }
                int off = -1;
                if (class_name)
                    off = cg_field_offset(cg, class_name,
                                          s->data.link_assign.lhs->data.member.field, NULL);
                if (off < 0) off = 0;
                emit_puts(&cg->e, "\tpush rax\n");           /* save rhs addr */
                cg_expr(cg, obj);                             /* rax = obj addr */
                emit_fmt(&cg->e, "\tadd rax, %d\n", off);    /* rax = field addr */
                emit_puts(&cg->e, "\tpop rbx\n");            /* rbx = rhs addr */
                emit_puts(&cg->e, "\tmov [rax], rbx\n");     /* *field = rhs addr */
            }
            break;
        }
        case TP_STMT_ASM:
            cg_emit_asm_block(cg, s->data.asm_.body, &s->loc);
            break;
        case TP_STMT_QUEUE: {
            cg_queue_enter(cg, s->data.queue_.scope);
            cg_block(cg, s->data.queue_.body);
            cg_queue_exit(cg);
            break;
        }
        case TP_STMT_BLOCK:
            cg_block(cg, s);
            break;
    }
}

static void cg_queue_enter(Cg *cg, TpQueueScope scope) {
    const char *tier;
    switch (scope) {
        case TP_Q_SCOPE_SHORT: tier = "0"; break;
        case TP_Q_SCOPE_MEDIUM: tier = "1"; break;
        default: tier = "2"; break;
    }
    emit_fmt(&cg->e, "\tmov edi, %s\n", tier);
    emit_puts(&cg->e, "\tcall tp_qmm_enter\n");
    /* store queue handle in a dedicated stack slot (rbx is callee-saved) */
    emit_fmt(&cg->e, "\tmov [rbp%+d], rax\n", cg->qmm_handle_offset);
}

static void cg_queue_exit(Cg *cg) {
    emit_fmt(&cg->e, "\tmov rdi, [rbp%+d]\n", cg->qmm_handle_offset);
    emit_puts(&cg->e, "\tcall tp_qmm_exit\n");
}

/*--------------------------------------------------------------------------
 * Pre-scan: walk the body to allocate all local slots before emitting code,
 * so we can emit a single `sub rsp, frame_size` prologue. cg_alloc_local is
 * idempotent (returns existing offset for a known name), so codegen reuses
 * the same slots.
 *------------------------------------------------------------------------*/

static void cg_scan_locals_stmt(Cg *cg, TpStmt *s);

static void cg_scan_locals_expr(Cg *cg, TpExpr *e) {
    if (!e) return;
    switch (e->kind) {
        case TP_EXPR_BINARY:
            cg_scan_locals_expr(cg, e->data.binary.left);
            cg_scan_locals_expr(cg, e->data.binary.right);
            break;
        case TP_EXPR_UNARY:
            cg_scan_locals_expr(cg, e->data.unary.operand);
            break;
        case TP_EXPR_CALL:
            cg_scan_locals_expr(cg, e->data.call.callee);
            for (size_t i = 0; i < e->data.call.arg_count; i++)
                cg_scan_locals_expr(cg, e->data.call.args[i]);
            break;
        case TP_EXPR_MEMBER:
            cg_scan_locals_expr(cg, e->data.member.object);
            break;
        case TP_EXPR_OR_GUARD:
            cg_scan_locals_expr(cg, e->data.or_guard.left);
            cg_scan_locals_expr(cg, e->data.or_guard.right);
            break;
        case TP_EXPR_PROMOTE:
            cg_scan_locals_expr(cg, e->data.promote.operand);
            break;
        default: break;
    }
}

static void cg_scan_locals_stmt(Cg *cg, TpStmt *s) {
    if (!s) return;
    switch (s->kind) {
        case TP_STMT_LET: {
            bool is_class = (s->data.let_.type &&
                             s->data.let_.type->kind == TP_TYPE_NAMED);
            int size = is_class ? cg_class_size(cg, s->data.let_.type->name)
                                : cg_type_size(cg, s->data.let_.type);
            cg_alloc_local(cg, s->data.let_.name, size, is_class);
            if (s->data.let_.init)
                cg_scan_locals_expr(cg, s->data.let_.init);
            if (s->data.let_.or_return_value)
                cg_scan_locals_expr(cg, s->data.let_.or_return_value);
            break;
        }
        case TP_STMT_ASSIGN:
            cg_scan_locals_expr(cg, s->data.assign_.lhs);
            cg_scan_locals_expr(cg, s->data.assign_.rhs);
            break;
        case TP_STMT_EXPR:
            cg_scan_locals_expr(cg, s->data.expr);
            break;
        case TP_STMT_RETURN:
            cg_scan_locals_expr(cg, s->data.ret.value);
            break;
        case TP_STMT_WHEN:
            cg_scan_locals_expr(cg, s->data.when.cond);
            cg_scan_locals_stmt(cg, s->data.when.then_branch);
            cg_scan_locals_stmt(cg, s->data.when.otherwise);
            break;
        case TP_STMT_WHILE:
            cg_scan_locals_expr(cg, s->data.while_.cond);
            cg_scan_locals_stmt(cg, s->data.while_.body);
            break;
        case TP_STMT_TRY:
            cg_scan_locals_stmt(cg, s->data.try_.try_block);
            cg_scan_locals_stmt(cg, s->data.try_.catch_block);
            break;
        case TP_STMT_THROW:
            cg_scan_locals_expr(cg, s->data.throw_expr);
            break;
        case TP_STMT_LINK_ASSIGN:
            cg_scan_locals_expr(cg, s->data.link_assign.lhs);
            cg_scan_locals_expr(cg, s->data.link_assign.rhs);
            break;
        case TP_STMT_BLOCK:
            for (size_t i = 0; i < s->data.block.count; i++)
                cg_scan_locals_stmt(cg, s->data.block.stmts[i]);
            break;
        case TP_STMT_QUEUE:
            cg_scan_locals_stmt(cg, s->data.queue_.body);
            break;
        case TP_STMT_ASM:
            break;
    }
}

/*--------------------------------------------------------------------------
 * Functions
 *------------------------------------------------------------------------*/

static void cg_fn(Cg *cg, const TpDecl *d) {
    const TpType *rt = d->data.fn.ret_type;
    (void)rt;
    emit_fmt(&cg->e, "\nglobal %s\n", d->data.fn.name);
    if (cg->dwarf) cg_dwarf_file(cg, cg->source_file);
    emit_fmt(&cg->e, "%s:\n", d->data.fn.name);
    emit_puts(&cg->e, "\tpush rbp\n\tmov rbp, rsp\n");

    cg->loc_count = 0;
    cg->next_stack_offset = 0;
    const char *regs6[] = {"rdi","rsi","rdx","rcx","r8","r9"};
    for (size_t i = 0; i < d->data.fn.param_count; i++) {
        TpType *pt = d->data.fn.params[i].type;
        bool pclass = (pt && pt->kind == TP_TYPE_NAMED);
        int psize = pclass ? cg_class_size(cg, pt->name) : cg_type_size(cg, pt);
        cg_alloc_local(cg, d->data.fn.params[i].name, psize, pclass);
        if (i < 6) {
            int off = cg_local_offset(cg, d->data.fn.params[i].name);
            emit_fmt(&cg->e, "\tmov [rbp%+d], %s\n", off, regs6[i]);
        }
    }

    /* Reserve a stack slot for the QMM queue handle during `queue` blocks.
     * rbx is callee-saved and is clobbered by expression codegen, so the
     * handle must live on the stack instead of a register. */
    cg->qmm_handle_offset = cg_alloc_local(cg, ".qmm_handle", 8, false);

    /* Pre-scan body locals so we know the total frame size before emitting
       any stack access. cg_alloc_local is idempotent, so codegen reuses
       these exact slots. */
    cg_scan_locals_stmt(cg, d->data.fn.body);

    int frame_size = -cg->next_stack_offset;
    frame_size = (frame_size + 15) & ~15;   /* 16-byte align */
    if (frame_size > 0)
        emit_fmt(&cg->e, "\tsub rsp, %d\n", frame_size);

    cg_block(cg, d->data.fn.body);

    emit_puts(&cg->e, "\txor rax, rax\n");
    emit_puts(&cg->e, "\tmov rsp, rbp\n\tpop rbp\n\tret\n");
}

/* Build class field layouts from the module's class declarations.
 * Fields are laid out at 8-byte alignment for simplicity. */
static void cg_build_class_layouts(Cg *cg, const TpModule *mod) {
    size_t cap = 8;
    cg->classes = (CgClass *)arena_alloc(cg->e.arena,
        cap * sizeof(CgClass), 8);
    cg->n_classes = 0;
    cg->cap_classes = cap;

    for (size_t i = 0; i < mod->decl_count; i++) {
        const TpDecl *d = mod->decls[i];
        if (d->kind != TP_DECL_CLASS) continue;
        if (cg->n_classes == cg->cap_classes) {
            cg->cap_classes *= 2;
            CgClass *nc = (CgClass *)arena_alloc(cg->e.arena,
                cg->cap_classes * sizeof(CgClass), 8);
            memcpy(nc, cg->classes, cg->n_classes * sizeof(CgClass));
            cg->classes = nc;
        }
        CgClass *cl = &cg->classes[cg->n_classes++];
        cl->name = d->data.class_.name;
        cl->count = d->data.class_.field_count;
        cl->fields = (CgField *)arena_alloc(cg->e.arena,
            cl->count * sizeof(CgField), 8);
        int off = 0;
        for (size_t j = 0; j < cl->count; j++) {
            const TpField *f = &d->data.class_.fields[j];
            int fsz = cg_type_size(cg, f->type);
            /* align field to 8 bytes */
            off = (off + 7) & ~7;
            cl->fields[j].name = f->name;
            cl->fields[j].type = f->type;
            cl->fields[j].offset = off;
            cl->fields[j].size = fsz;
            off += fsz;
        }
        cl->size = off;
    }
}

/*--------------------------------------------------------------------------
 * Valid x86_64 general-purpose registers (for asm block validation)
 *------------------------------------------------------------------------*/

static const char *valid_gprs[] = {
    "rax", "rbx", "rcx", "rdx",
    "rsi", "rdi", "rbp", "rsp",
    "r8",  "r9",  "r10", "r11",
    "r12", "r13", "r14", "r15",
    /* byte/word/dword aliases */
    "al", "bl", "cl", "dl",
    "ah", "bh", "ch", "dh",
    "sil", "dil", "bpl", "spl",
    "r8b", "r9b", "r10b", "r11b", "r12b", "r13b", "r14b", "r15b",
    "ax", "bx", "cx", "dx",
    "si", "di", "bp", "sp",
    "r8w", "r9w", "r10w", "r11w", "r12w", "r13w", "r14w", "r15w",
    "eax", "ebx", "ecx", "edx",
    "esi", "edi", "ebp", "esp",
    "r8d", "r9d", "r10d", "r11d", "r12d", "r13d", "r14d", "r15d",
};

static bool is_valid_reg(const char *reg) {
    for (size_t i = 0; i < sizeof(valid_gprs) / sizeof(valid_gprs[0]); i++)
        if (strcmp(reg, valid_gprs[i]) == 0) return true;
    return false;
}

static bool is_stack_pointer(const char *reg) {
    return strcmp(reg, "rsp") == 0 || strcmp(reg, "sp") == 0 ||
           strcmp(reg, "esp") == 0 || strcmp(reg, "spl") == 0;
}

/*--------------------------------------------------------------------------
 * Peephole optimizer
 *
 * Eliminates:
 *   - redundant consecutive `push reg` / `pop reg` pairs (same register)
 *   - redundant `mov reg, reg` instructions (same source and destination)
 *------------------------------------------------------------------------*/

static bool cg_is_push_pop_pair(const char *a, const char *b) {
    /* Match: "\tpush rax" and "\tpop rax" */
    const char *pa = a;
    const char *pb = b;
    while (*pa == ' ' || *pa == '\t') pa++;
    while (*pb == ' ' || *pb == '\t') pb++;
    if (strncmp(pa, "push ", 5) != 0) return false;
    if (strncmp(pb, "pop ", 4) != 0) return false;
    const char *ra = pa + 5;
    const char *rb = pb + 4;
    char reg_a[16] = {0};
    char reg_b[16] = {0};
    int na = 0, nb = 0;
    while (*ra && *ra != '\n' && *ra != '\r' && na < 15) reg_a[na++] = *ra++;
    while (*rb && *rb != '\n' && *rb != '\r' && nb < 15) reg_b[nb++] = *rb++;
    reg_a[na] = '\0'; reg_b[nb] = '\0';
    return strcmp(reg_a, reg_b) == 0;
}

static bool cg_is_mov_same_reg(const char *insn) {
    const char *p = insn;
    while (*p == ' ' || *p == '\t') p++;
    if (strncmp(p, "mov ", 4) != 0) return false;
    p += 4;
    /* destination register */
    char dst[16] = {0}; char src[16] = {0};
    int nd = 0, ns = 0;
    while (*p && *p != ',' && *p != '\n' && *p != '\r' && nd < 15)
        dst[nd++] = *p++;
    if (*p != ',') return false;
    p++; /* skip ',' */
    while (*p == ' ' || *p == '\t') p++;
    while (*p && *p != '\n' && *p != '\r' && ns < 15)
        src[ns++] = *p++;
    dst[nd] = '\0'; src[ns] = '\0';
    return strcmp(dst, src) == 0;
}

/* Peephole optimizer: eliminates push/pop pairs and mov reg, reg.
 * Processes the buffer line by line, rewriting in place. */
static void cg_peephole_optimize(Emit *e) {
    if (e->len == 0) return;

    char *src = e->buf;
    size_t srclen = e->len;

    /* Split into lines (pointers into the original buffer). */
    #define MAX_LINES 8192
    const char *lines[MAX_LINES];
    size_t line_lens[MAX_LINES];
    size_t nlines = 0;

    size_t pos = 0;
    while (pos < srclen) {
        size_t start = pos;
        while (pos < srclen && src[pos] != '\n') pos++;
        size_t linelen = pos - start;
        if (pos < srclen) pos++; /* skip newline */
        if (linelen == 0) continue;
        lines[nlines] = src + start;
        line_lens[nlines] = linelen;
        nlines++;
        if (nlines >= MAX_LINES) break;
    }

    /* Build output: skip lines matching peephole patterns. */
    size_t out = 0;
    size_t i = 0;
    while (i < nlines) {
        const char *cur = lines[i];

        /* Skip redundant `mov reg, reg`. */
        if (cg_is_mov_same_reg(cur)) {
            i++;
            continue;
        }

        /* Skip redundant `push reg` / `pop reg` pair. */
        if (i + 1 < nlines) {
            if (cg_is_push_pop_pair(cur, lines[i + 1])) {
                i += 2; /* skip both instructions */
                continue;
            }
        }

        /* Copy line to output. */
        size_t curlen = line_lens[i];
        if (out + curlen + 1 > e->cap) break;
        memcpy(e->buf + out, cur, curlen);
        e->buf[out + curlen] = '\n';
        out += curlen + 1;
        i++;
    }

    e->len = out;
    e->buf[out] = '\0';
    #undef MAX_LINES
}

int tp_codegen_emit_module(const TpModule *mod, const char *out_path,
                           const char *source_file) {
    TaipanArena *arena = arena_create(1 << 22);
    Cg cg; memset(&cg, 0, sizeof(cg));
    cg.mod = mod;
    cg.dwarf = true;
    cg.source_file = source_file ? source_file : out_path;
    emit_init(&cg.e, arena);

    /* Collect every string literal so we can emit it to .rodata with a
       stable label (str0, str1, ...). */
    cg_collect_strings_module(&cg, mod);

    /* Build class field layouts for member access codegen. */
    cg_build_class_layouts(&cg, mod);

    /* Detect `import io` to enable built-in io.print/io.println. */
    for (size_t i = 0; i < mod->decl_count; i++) {
        const TpDecl *d = mod->decls[i];
        if (d->kind == TP_DECL_IMPORT &&
            d->data.import_.module &&
            strcmp(d->data.import_.module, "io") == 0) {
            cg.io_imported = true;
            break;
        }
    }

    emit_puts(&cg.e, "\tsection .rodata\n");
    for (size_t i = 0; i < cg.n_str_lits; i++) {
        const char *s = cg.str_lits[i];
        /* emit with simple C escapes for newline/tab/quote/backslash */
        emit_fmt(&cg.e, "str%zu: db ", i);
        for (size_t k = 0; s[k]; k++) {
            char c = s[k];
            if (c == '\n') emit_fmt(&cg.e, "10");
            else if (c == '\t') emit_fmt(&cg.e, "9");
            else if (c == '"') emit_fmt(&cg.e, "34");
            else if (c == '\\') emit_fmt(&cg.e, "92");
            else emit_fmt(&cg.e, "%d", (unsigned char)c);
            emit_putc(&cg.e, ',');
        }
        emit_puts(&cg.e, "0\n");
    }
    emit_puts(&cg.e, "\n\tsection .text\n");

    /* Declare external ("C") functions, including those inside extern blocks. */
    for (size_t i = 0; i < mod->decl_count; i++) {
        const TpDecl *d = mod->decls[i];
        if (d->kind == TP_DECL_FN && d->is_extern)
            emit_fmt(&cg.e, "extern %s\n", d->data.fn.name);
        else if (d->kind == TP_DECL_EXTERN) {
            for (size_t j = 0; j < d->data.extern_.fn_count; j++)
                emit_fmt(&cg.e, "extern %s\n", d->data.extern_.fns[j].data.fn.name);
        }
    }
    /* QMM runtime entry points (used by `queue` blocks). */
    emit_puts(&cg.e, "extern tp_qmm_enter\n");
    emit_puts(&cg.e, "extern tp_qmm_exit\n");

    /* Built-in io module: declare puts for io.print/io.println. */
    if (cg.io_imported)
        emit_puts(&cg.e, "extern puts\n");

    for (size_t i = 0; i < mod->decl_count; i++) {
        const TpDecl *d = mod->decls[i];
        if (d->kind == TP_DECL_IMPORT)
            continue;   /* no code needed for imports */
        if (d->kind == TP_DECL_FN && !d->is_extern)
            cg_fn(&cg, d);
    }

    emit_puts(&cg.e, "\nsection .note.GNU-stack noalloc noexec nowrite progbits\n");

    /* Run peephole optimizations on the emitted assembly. */
    cg_peephole_optimize(&cg.e);

    FILE *f = fopen(out_path, "w");
    if (!f) {
        tp_diag_error("TP-E2001", NULL, "cannot open output file", out_path);
        return 1;
    }
    fputs(cg.e.buf, f);
    fclose(f);
    return 0;
}

int tp_codegen_emit_object(const TpModule *mod, const char *out_path,
                           const char *source_file) {
    return tp_codegen_emit_module(mod, out_path, source_file);
}

void tp_codegen_set_dwarf(bool enabled) {
    (void)enabled;
}

void tp_codegen_set_source_file(const char *source_file) {
    (void)source_file;
}
