#ifndef TAIPAN_PARSER_H
#define TAIPAN_PARSER_H

/*
 * parser.h — Zero-backtracking LL(1) recursive descent parser (Taipan 0.1)
 */

#include "lexer.h"
#include "ast.h"

#include <stdbool.h>

/* Parse a full translation unit from `lx` into `out_module` (arena-allocated).
 * Returns true on success, false on syntax error (diagnostics emitted). */
bool tp_parse_module(TpLexer *lx, TaipanArena *arena, TpModule **out_module);

/* Pretty-print the AST (debug). */
void tp_ast_dump(const TpModule *mod, int indent);

#endif /* TAIPAN_PARSER_H */
