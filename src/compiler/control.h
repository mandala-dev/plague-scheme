#ifndef PSCM_COMPILER_CONTROL_H
#define PSCM_COMPILER_CONTROL_H
#include "macros.h"

// Return a new program array when pending calls need explicit continuations.
ast_node_t **lower_control(macro_env_t *env, ast_node_t **forms, size_t *count);
#endif
