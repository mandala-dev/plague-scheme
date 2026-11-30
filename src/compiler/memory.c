#include "memory.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void *compiler_zalloc(size_t size) {
    void *ptr = calloc(1, size);
    if (!ptr) {
        fprintf(stderr, "Out of memory\n");
        exit(1);
    }
    return ptr;
}

char *compiler_copy_string(const char *source, size_t length) {
    char *copy = compiler_zalloc(length + 1);
    memcpy(copy, source, length);
    copy[length] = '\0';
    return copy;
}

char *compiler_strdup(const char *source) {
    return compiler_copy_string(source, strlen(source));
}
