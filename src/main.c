#include "arena.h"
#include "diag.h"
#include "lexer.h"
#include "parser.h"
#include "ast.h"
#include "safety_qmm.h"
#include "codegen.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
#include <unistd.h>

/*--------------------------------------------------------------------------
 * Helpers
 *------------------------------------------------------------------------*/

static char *read_file(TaipanArena *arena, const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz < 0) { fclose(f); return NULL; }
    char *buf = (char *)arena_alloc(arena, (size_t)sz + 1, 1);
    if (!buf) { fclose(f); return NULL; }
    size_t rd = fread(buf, 1, (size_t)sz, f);
    buf[rd] = '\0';
    fclose(f);
    return buf;
}

static int run_cmd(const char *cmd) {
    return system(cmd);
}

/*--------------------------------------------------------------------------
 * completion scripts
 *------------------------------------------------------------------------*/

static const char *completion_bash =
"# bash completion for taipanc\n"
"_taipan_completions() {\n"
"  local cur opts\n"
"  cur=\"${COMP_WORDS[COMP_CWORD]}\"\n"
"  opts=\"build run check completions --explain --highlight -g --help\"\n"
"  COMPREPLY=( $(compgen -W \"${opts}\" -- ${cur}) )\n"
"}\n"
"complete -F _taipan_completions taipanc\n";

static const char *completion_zsh =
"# zsh completion for taipanc\n"
"#compdef taipanc\n"
"_taipan() {\n"
"  local -a commands\n"
"  commands=(build run check completions)\n"
"  _describe 'taipan command' commands\n"
"}\n";

static const char *completion_fish =
"# fish completion for taipanc\n"
"complete -c taipanc -f -a 'build run check completions --explain --highlight -g'\n";

static void print_completions(const char *shell) {
    if (strcmp(shell, "bash") == 0) printf("%s", completion_bash);
    else if (strcmp(shell, "zsh") == 0) printf("%s", completion_zsh);
    else if (strcmp(shell, "fish") == 0) printf("%s", completion_fish);
    else {
        printf("Unknown shell: %s (use bash|zsh|fish)\n", shell);
        exit(1);
    }
}

static void print_usage(void) {
    printf("Taipan Compiler (taipanc) v0.1\n");
    printf("Usage: taipanc <command> [options] <file.tp>\n");
    printf("\nCommands:\n");
    printf("  build <file.tp> -o <out>    Compile .tp to a native executable\n");
    printf("  run   <file.tp>             Compile and execute\n");
    printf("  check <file.tp>             Type/safety check only (no emit)\n");
    printf("  completions <bash|zsh|fish> Print shell completion script\n");
    printf("\nOptions:\n");
    printf("  --explain      Enable pedagogical logic mentor insights\n");
    printf("  --highlight    Print ANSI-highlighted source\n");
    printf("  -g             Emit debug info (DWARF)\n");
    printf("  --help         Show this help\n");
}

/*--------------------------------------------------------------------------
 * Compile pipeline
 *------------------------------------------------------------------------*/

typedef struct {
    bool explain;
    bool highlight;
    bool debug;
    bool check_only;
    const char *input;
    const char *output;
} Cli;

static int compile_pipeline(Cli *cli) {
    TaipanArena *arena = arena_create(1 << 22);
    tp_diag_init(cli->explain, cli->highlight);

    char *source = read_file(arena, cli->input);
    if (!source) {
        tp_diag_error("TP-E3001", NULL, "cannot read input file", cli->input);
        return 1;
    }

    TpLexer *lx = tp_lexer_create(arena, cli->input, source);

    if (cli->highlight) {
        tp_lexer_highlight(lx);
        int s = tp_diag_summary();
        return s;
    }

    TpModule *mod = NULL;
    if (!tp_parse_module(lx, arena, &mod)) {
        tp_diag_summary();
        return 1;
    }
    /* Abort if any syntax errors were emitted during parsing. */
    if (tp_diag_error_count() > 0) {
        tp_diag_summary();
        return 1;
    }

    /* Safety / escape analysis */
    {
        TpSafetyCtx sctx;
        tp_safety_init(&sctx, arena, TP_Q_SCOPE_PERSISTENT);
        for (size_t i = 0; i < mod->decl_count; i++) {
            if (mod->decls[i]->kind == TP_DECL_FN)
                tp_safety_check_fn(&sctx, mod->decls[i]);
        }
    }
    /* Abort if any safety/QMM errors were emitted. */
    if (tp_diag_error_count() > 0) {
        tp_diag_summary();
        return 1;
    }

    if (cli->check_only) {
        int s = tp_diag_summary();
        if (s == 0) printf("[OK] %s: no errors\n", cli->input);
        return s;
    }

    /* Codegen */
    const char *asm_path = cli->output ? cli->output : "/tmp/opencode/taipan_out.asm";
    /* if output is a binary name, derive asm path */
    char asm_buf[512];
    if (cli->output && strstr(cli->output, ".asm") == NULL) {
        snprintf(asm_buf, sizeof(asm_buf), "%s.asm", cli->output);
    } else {
        snprintf(asm_buf, sizeof(asm_buf), "%s", asm_path);
    }
    const char *emit_path = cli->output ? asm_buf : asm_path;

    if (tp_codegen_emit_module(mod, emit_path) != 0) {
        tp_diag_summary();
        return 1;
    }

    /* Assemble the QMM runtime */
    char qmm_obj_buf[512];
    snprintf(qmm_obj_buf, sizeof(qmm_obj_buf), "/tmp/opencode/qmm_core.o");
    char qmm_asm_cmd[1024];
    snprintf(qmm_asm_cmd, sizeof(qmm_asm_cmd),
             "nasm -f elf64 -g -F dwarf /home/breno/taipan-0.1/runtime/qmm_core.s -o %s",
             qmm_obj_buf);
    if (run_cmd(qmm_asm_cmd) != 0) {
        tp_diag_error("TP-E4000", NULL, "QMM runtime assembly failed",
                      "/home/breno/taipan-0.1/runtime/qmm_core.s");
        return 1;
    }

    /* Assemble the generated Taipan asm */
    char obj_buf[512];
    snprintf(obj_buf, sizeof(obj_buf), "%s.o",
             cli->output ? cli->output : "taipan_out");

    char nasm_cmd[1024];
    snprintf(nasm_cmd, sizeof(nasm_cmd),
             "nasm -f elf64 -g -F dwarf -Werror %s -o %s", emit_path, obj_buf);
    if (run_cmd(nasm_cmd) != 0) {
        tp_diag_error("TP-E4001", NULL, "nasm assembly failed", emit_path);
        return 1;
    }

    const char *bin = cli->output ? cli->output : "/tmp/opencode/taipan_out";
    char link_cmd[1024];
    snprintf(link_cmd, sizeof(link_cmd),
             "clang -no-pie %s %s -o %s -lc", obj_buf, qmm_obj_buf, bin);
    if (run_cmd(link_cmd) != 0) {
        tp_diag_error("TP-E4002", NULL, "link failed", bin);
        return 1;
    }

    int s = tp_diag_summary();
    printf("[taipanc] built %s\n", bin);
    return s;
}

/*--------------------------------------------------------------------------
 * main
 *------------------------------------------------------------------------*/

int main(int argc, char **argv) {
    Cli cli = { false, false, false, false, NULL, NULL };

    int i = 1;
    while (i < argc) {
        const char *a = argv[i];
        if (strcmp(a, "--help") == 0 || strcmp(a, "-h") == 0) {
            print_usage(); return 0;
        } else if (strcmp(a, "--version") == 0 || strcmp(a, "-V") == 0) {
            printf("Taipan 0.1.0 (x86_64-linux-gnu)\n");
            return 0;
        } else if (strcmp(a, "--explain") == 0) {
            cli.explain = true;
        } else if (strcmp(a, "--highlight") == 0) {
            cli.highlight = true;
        } else if (strcmp(a, "-g") == 0) {
            cli.debug = true;
        } else if (strcmp(a, "-o") == 0 && i + 1 < argc) {
            cli.output = argv[++i];
        } else if (strcmp(a, "build") == 0) {
            if (i + 1 < argc) cli.input = argv[++i];
            cli.check_only = false;
        } else if (strcmp(a, "run") == 0) {
            if (i + 1 < argc) cli.input = argv[++i];
            cli.check_only = false;
        } else if (strcmp(a, "check") == 0) {
            if (i + 1 < argc) cli.input = argv[++i];
            cli.check_only = true;
        } else if (strcmp(a, "completions") == 0) {
            if (i + 1 < argc) {
                print_completions(argv[++i]);
                return 0;
            }
            print_usage(); return 1;
        } else if (a[0] == '-') {
            printf("Unknown option: %s\n", a);
            return 1;
        } else {
            cli.input = a;
        }
        i++;
    }

    if (!cli.input) {
        print_usage();
        return 1;
    }

    int rc = compile_pipeline(&cli);

    if (!cli.check_only && rc == 0 && strcmp(argv[1], "run") == 0) {
        const char *bin = cli.output ? cli.output : "/tmp/opencode/taipan_out";
        rc = run_cmd(bin);
    }

    return rc;
}
