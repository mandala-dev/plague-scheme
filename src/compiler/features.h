#ifndef PSCM_FEATURES_H
#define PSCM_FEATURES_H
#include "parser.h"

typedef int (*library_available_fn)(void *, ast_node_t *name);
// Return the borrowed body of the first matching clause; NULL with no error
// means no clause matched.
ast_node_t *select_features(ast_node_t *clauses, library_available_fn available, void *context,
                            const char **error);
#endif
