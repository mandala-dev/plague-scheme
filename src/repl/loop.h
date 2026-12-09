#ifndef PSCM_REPL_LOOP_H
#define PSCM_REPL_LOOP_H
#include "embed/eval.h"

/* buffer has room for SOURCE_MAX + 2 bytes. */
pscm_status pscm_repl_loop(pscm_vm *vm, char *buffer, pscm_error *error);
#endif
