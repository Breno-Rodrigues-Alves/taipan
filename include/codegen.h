#ifndef TAIPAN_CODEGEN_H
#define TAIPAN_CODEGEN_H

/*
 * codegen.h — x86_64 NASM Assembly + DWARF emitter interface
 *
 * Emits valid NASM x86_64 assembly following the System V AMD64 ABI, with
 * DWARF .file and .loc directives for source-level debugging in LLDB.
 * Output is linked against runtime/qmm_core.s and libc.
 */

#include "ast.h"
#include "diag.h"

#include <stdbool.h>
#include <stddef.h>

/* Emit NASM assembly for `mod` into `out_path`. `source_file` is the original
 * .tp source path, used for DWARF line-number info. Returns 0 on success. */
int tp_codegen_emit_module(const TpModule *mod, const char *out_path,
                           const char *source_file);

/* Emit a standalone object file (.o) suitable for linking with ld/cc. */
int tp_codegen_emit_object(const TpModule *mod, const char *out_path,
                           const char *source_file);

/* Enable/Disable DWARF .file/.loc emission. */
void tp_codegen_set_dwarf(bool enabled);

/* Set the source file path used for DWARF debug info. */
void tp_codegen_set_source_file(const char *source_file);

#endif /* TAIPAN_CODEGEN_H */
