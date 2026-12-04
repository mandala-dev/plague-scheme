#ifndef PSCM_MODULE_IMAGE_H
#define PSCM_MODULE_IMAGE_H
#include "parser.h"

/* Data the generated VM needs to import a statically compiled library. */
typedef struct module_slot {
    struct module_slot *next;
    const char *name;
    const char *key;
} module_slot_t;

typedef struct module_key {
    struct module_key *next;
    size_t index;
    const char *key;
} module_key_t;

typedef struct module_syntax {
    struct module_syntax *next;
    const char *name;
    module_key_t *keys;
} module_syntax_t;

typedef struct module_image {
    struct module_image *next;
    char *declaration;
    char *filename;
    const ast_node_t *source;
    module_slot_t *slots;
    module_syntax_t *syntax;
} module_image_t;
#endif
