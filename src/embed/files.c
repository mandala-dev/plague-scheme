#include "files.h"
#include "runtime/prims.h"
#include <stdlib.h>
#include <string.h>

int pscm_load_relative(void *context, const char *from, const char *path,
                         const char **filename, const char **source) {
    file_resolver_t *files = context;
    size_t dir = 0;
    for (size_t i = 0; from[i]; i++) {
        if (from[i] == '/'
#ifdef _WIN32
            || from[i] == '\\'
#endif
            ) dir = i + 1;
    }
    if (*path == '/'
#ifdef _WIN32
        || *path == '\\' || (*path && path[1] == ':')
#endif
        ) dir = 0;
    size_t n = strlen(path) + 1;
    char *full = malloc(dir + n);
    if (!full) return 0;
    memcpy(full, from, dir);
    memcpy(full + dir, path, n);
    FILE *stream = fopen(full, "rb");
    if (!stream) { free(full); return 0; }
    size_t size = fread(files->source, 1, SOURCE_MAX + 1, stream);
    int ok = !ferror(stream) && size <= SOURCE_MAX && !memchr(files->source, 0, size);
    fclose(stream);
    if (!ok) { free(full); return 0; }
    files->source[size] = 0;
    free(files->filename);
    files->filename = full;
    *filename = full;
    *source = files->source;
    return 1;
}

int pscm_load_library_file(void *context, const char *from, scm_val name,
                             const char **filename, const char **source) {
    // Map each name component to one directory or basename.
    char *path = malloc(SOURCE_MAX + 1);
    if (!path) return 0;
    size_t used = 0;
    int ok = 0;
    for (; scm_is_pair(name); name = scm_cdr(name)) {
        scm_val part = scm_car(name);
        const char *text;
        char number[32];
        if (scm_is_fixnum(part)) {
            snprintf(number, sizeof(number), "%lld", (long long)scm_to_fixnum(part));
            text = number;
        } else if (scm_is_bigint(part)) {
            scm_string_t *s = scm_to_ptr(scm_number_to_string(part));
            text = s->data;
        } else if (scm_is_symbol(part)) {
            scm_symbol_t *symbol = scm_to_ptr(part);
            if (memchr(symbol->name, 0, symbol->length)) goto done;
            text = symbol->name;
        } else goto done;
        size_t n = strlen(text);
        if (!n || !strcmp(text, ".") || !strcmp(text, "..") || strpbrk(text, "/\\:") ||
            used + n + 5 > SOURCE_MAX) goto done;
        if (used) path[used++] = '/';
        memcpy(path + used, text, n);
        used += n;
    }
    memcpy(path + used, ".sld", 5);
    ok = pscm_load_relative(context, from, path, filename, source);
done:
    free(path);
    return ok;
}
