#include "library.h"
#include <string.h>

static const struct { const char *name, *exports; } libraries[] = {
#include "embed/exports.inc"
};

int is_define_library(ast_node_t *form) {
    return ast_symbol_named(ast_car(form), "define-library");
}

int is_builtin_library(char **name, size_t count) {
    if (count != 2 || strcmp(name[0], "scheme")) return 0;
    for (size_t i = 0; i < sizeof(libraries) / sizeof(*libraries); i++)
        if (!strcmp(libraries[i].name, name[1])) return 1;
    return 0;
}

int compiler_standard_identifier(const char *id) {
    size_t n = strlen(id);
    for (size_t i = 0; i < sizeof(libraries) / sizeof(*libraries); i++) {
        const char *names = libraries[i].exports;
        for (const char *p = names; *p; ) {
            size_t length = strcspn(p, " ");
            if (n == length && !memcmp(id, p, n)) return 1;
            p += length;
            if (*p) p++;
        }
    }
    return 0;
}
