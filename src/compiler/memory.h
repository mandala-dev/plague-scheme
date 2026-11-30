#ifndef PSCM_COMPILER_MEMORY_H
#define PSCM_COMPILER_MEMORY_H

#include <stddef.h>

void *compiler_zalloc(size_t size);
char *compiler_copy_string(const char *source, size_t length);
char *compiler_strdup(const char *source);

#endif
