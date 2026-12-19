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
#include <libgen.h>
#include <sys/stat.h>
#include <sys/types.h>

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
    printf("Taipan Compiler (taipanc) v0.2.0\n");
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
    printf("  --emit-asm     Keep the generated .asm file\n");
    printf("  --keep-temps   Keep all intermediate files (.asm, .o)\n");
    printf("  --help         Show this help\n");
}

/*--------------------------------------------------------------------------
 * Compile pipeline
 *------------------------------------------------------------------------*/

typedef struct {
    bool explain;
    bool highlight;
    bool debug;
    bool emit_asm;
    bool keep_temps;
    bool check_only;
    const char *input;
    const char *output;
} Cli;

/* Resolve the QMM runtime static library path.
 * Search order: ./libtaipan_rt.a, /usr/local/lib/libtaipan_rt.a, /usr/lib/libtaipan_rt.a */
static const char *resolve_librt(void) {
    static const char *candidates[] = {
        "./libtaipan_rt.a",
        "/usr/local/lib/libtaipan_rt.a",
        "/usr/lib/libtaipan_rt.a",
    };
    for (size_t i = 0; i < sizeof(candidates) / sizeof(candidates[0]); i++) {
        struct stat st;
        if (stat(candidates[i], &st) == 0)
            return candidates[i];
    }
    return NULL;
}

/* Build a temp path: /tmp/taipan_<pid>_<basename>.<ext> */
static void temp_path(char *buf, size_t bufsz, pid_t pid,
                      const char *basename, const char *ext) {
    snprintf(buf, bufsz, "/tmp/taipan_%d_%s.%s", (int)pid, basename, ext);
}

static int compile_pipeline(Cli *cli) {
    TaipanArena *arena = arena_create(1 << 22);
    tp_diag_init(cli->explain, cli->highlight);

    pid_t pid = getpid();
    char basename_buf[256];
    /* Extract basename from input path for temp file naming. */
    const char *slash = strrchr(cli->input, '/');
    const char *base = slash ? slash + 1 : cli->input;
    /* Strip .tp extension if present. */
    size_t blen = strlen(base);
    if (blen > 3 && strcmp(base + blen - 3, ".tp") == 0) {
        snprintf(basename_buf, sizeof(basename_buf), "%.*s",
                 (int)(blen - 3), base);
    } else {
        snprintf(basename_buf, sizeof(basename_buf), "%s", base);
    }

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

    /* Determine intermediate file paths in /tmp by default. */
    char asm_path_buf[512];
    char obj_path_buf[512];
    char qmm_obj_path_buf[512];

    if (cli->emit_asm || cli->keep_temps) {
        /* User wants to keep temps: emit next to the output binary (or CWD). */
        if (cli->output) {
            snprintf(asm_path_buf, sizeof(asm_path_buf), "%s.asm", cli->output);
            snprintf(obj_path_buf, sizeof(obj_path_buf), "%s.o", cli->output);
        } else {
            snprintf(asm_path_buf, sizeof(asm_path_buf),
                     "/tmp/opencode/%s.asm", basename_buf);
            snprintf(obj_path_buf, sizeof(obj_path_buf),
                     "/tmp/opencode/%s.o", basename_buf);
        }
    } else {
        /* Default: use /tmp/taipan_<pid>_<basename>.* temp files. */
        temp_path(asm_path_buf, sizeof(asm_path_buf), pid,
                  basename_buf, "asm");
        temp_path(obj_path_buf, sizeof(obj_path_buf), pid,
                  basename_buf, "o");
    }
    temp_path(qmm_obj_path_buf, sizeof(qmm_obj_path_buf), pid,
              "qmm_core", "o");

    /* Codegen: emit NASM assembly with the original .tp source path for DWARF. */
    if (tp_codegen_emit_module(mod, asm_path_buf, cli->input) != 0) {
        tp_diag_summary();
        return 1;
    }

    /* Resolve libtaipan_rt.a: ./libtaipan_rt.a, /usr/local/lib/, /usr/lib/ */
    const char *librt_path = resolve_librt();
    const char *qmm_link_arg = NULL;
    if (librt_path) {
        /* Use prebuilt static archive directly; no need to assemble qmm_core.s */
        qmm_link_arg = librt_path;
    } else {
        /* Fall back to assembling runtime/qmm_core.s from the source tree */
        char qmm_asm_cmd[1024];
        snprintf(qmm_asm_cmd, sizeof(qmm_asm_cmd),
                 "nasm -f elf64 -g -F dwarf runtime/qmm_core.s -o %s",
                 qmm_obj_path_buf);
        if (run_cmd(qmm_asm_cmd) != 0) {
            tp_diag_error("TP-E4000", NULL, "QMM runtime assembly failed",
                          "runtime/qmm_core.s");
            return 1;
        }
        qmm_link_arg = qmm_obj_path_buf;
    }

    /* Assemble the generated Taipan asm. */
    char nasm_cmd[1024];
    snprintf(nasm_cmd, sizeof(nasm_cmd),
             "nasm -f elf64 -g -F dwarf -Werror %s -o %s",
             asm_path_buf, obj_path_buf);
    if (run_cmd(nasm_cmd) != 0) {
        tp_diag_error("TP-E4001", NULL, "nasm assembly failed", asm_path_buf);
        return 1;
    }

    /* Link. */
    char link_cmd[1024];
    const char *bin = cli->output ? cli->output : "/tmp/opencode/taipan_out";
    snprintf(link_cmd, sizeof(link_cmd),
             "clang -no-pie %s %s -o %s -lc", obj_path_buf, qmm_link_arg, bin);
    if (run_cmd(link_cmd) != 0) {
        tp_diag_error("TP-E4002", NULL, "link failed", bin);
        return 1;
    }

    /* Clean up temp intermediates unless user asked to keep them.
     * (Only unlink the assembled qmm object if we built it ourselves.) */
    if (!cli->emit_asm && !cli->keep_temps) {
        unlink(asm_path_buf);
        unlink(obj_path_buf);
        if (!librt_path)
            unlink(qmm_obj_path_buf);
    }

    int s = tp_diag_summary();
    if (s == 0)
        printf("[taipanc] built %s\n", bin);
    return s;
}

/*--------------------------------------------------------------------------
 * main
 *------------------------------------------------------------------------*/

int main(int argc, char **argv) {
    Cli cli = { false, false, false, false, false, false, NULL, NULL };

    int i = 1;
    while (i < argc) {
        const char *a = argv[i];
        if (strcmp(a, "--help") == 0 || strcmp(a, "-h") == 0) {
            print_usage(); return 0;
        } else if (strcmp(a, "--version") == 0 || strcmp(a, "-V") == 0) {
            printf("Taipan 0.2.0 (x86_64-linux-gnu)\n");
            return 0;
        } else if (strcmp(a, "--explain") == 0) {
            cli.explain = true;
        } else if (strcmp(a, "--highlight") == 0) {
            cli.highlight = true;
        } else if (strcmp(a, "--emit-asm") == 0) {
            cli.emit_asm = true;
        } else if (strcmp(a, "--keep-temps") == 0) {
            cli.keep_temps = true;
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
