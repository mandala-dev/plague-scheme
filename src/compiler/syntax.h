#ifndef PSCM_SYNTAX_H
#define PSCM_SYNTAX_H
#include "parser.h"

// Expanded pairs borrow syntax from both the invocation and the transformer.
// Keep those inputs and the expansion storage alive through use of the result.
typedef struct syntax_storage {
    struct syntax_block *blocks;
    size_t bytes;
} syntax_storage_t;
void syntax_clear(syntax_storage_t *storage);

typedef struct {
    void *context;
    const char *(*introduce)(void *, ast_node_t *);
    int (*same_identifier)(void *, ast_node_t *, ast_node_t *);
    int (*auxiliary)(void *, ast_node_t *, const char *);
} syntax_context_t;

void syntax_identifiers(ast_node_t *datum, void (*visit)(void *, ast_node_t *), void *context);
const char *syntax_validate(ast_node_t *transformer);
ast_node_t *syntax_apply(syntax_storage_t *storage, syntax_context_t context,
                         ast_node_t *transformer, ast_node_t *input, const char **error);
#endif
