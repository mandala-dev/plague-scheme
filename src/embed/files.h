#ifndef PSCM_FILES_H
#define PSCM_FILES_H
#include "eval.h"

enum { SOURCE_MAX = 65536 };

typedef struct {
    char *filename;
    char source[SOURCE_MAX + 2];
} file_resolver_t;

int pscm_load_relative(void *context, const char *from, const char *path,
                       const char **filename, const char **source);
int pscm_load_library_file(void *context, const char *from, scm_val name,
                           const char **filename, const char **source);
#endif
