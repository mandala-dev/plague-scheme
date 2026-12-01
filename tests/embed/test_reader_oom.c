#include "embed/eval.h"
#include <stdlib.h>
#include <string.h>

// Link a fault-injected build of the actual parser into this host. Track only
// the allocations made by the selected submission, including realloc growth.
static void *live[512];
static size_t used, attempt, fail_at;

static void remember(void *p) {
    if (p && fail_at) {
        if (used == sizeof(live) / sizeof(*live)) abort();
        live[used++] = p;
    }
}

static size_t find_block(void *p) {
    for (size_t i = 0; i < used; i++)
        if (p == live[i]) return i;
    return used;
}

static void *reader_calloc(size_t count, size_t size) {
    if (fail_at && ++attempt == fail_at) return NULL;
    void *p = calloc(count, size);
    remember(p);
    return p;
}

static void *reader_realloc(void *old, size_t size) {
    if (fail_at && ++attempt == fail_at) return NULL;
    size_t i = find_block(old);
    void *p = realloc(old, size);
    if (p && i < used) live[i] = p;
    else remember(p);
    return p;
}

static void reader_free(void *p) {
    size_t i = find_block(p);
    if (i < used) live[i] = live[--used];
    free(p);
}

#define calloc reader_calloc
#define realloc reader_realloc
#define free reader_free
#include "../../src/compiler/parser.c"
#undef calloc
#undef realloc
#undef free

#define CHECK(expr) do { if (!(expr)) { fprintf(stderr, "line %d, allocation %zu: %s (%s)\n", \
    __LINE__, attempt, #expr, error.message); return 1; } } while (0)

int main(void) {
    pscm_error error = {0};
    pscm_vm *vm = pscm_vm_create(NULL, &error);
    CHECK(vm);
    scm_val value, read, read_error;
    CHECK(pscm_eval(vm, "init", "(import (scheme base) (scheme read))"
                    "(lambda () 37)", &value, &error) == PSCM_OK);
    pscm_handle *saved = pscm_retain(vm, value);
    CHECK(saved && pscm_lookup(vm, "read", &read, &error));
    CHECK(pscm_lookup(vm, "read-error?", &read_error, &error));
    const char *datum = "#!fold-case #;#1=(unused . #1#) '#(#1=(A . #1#) #1# "
                        "|x\\x0;y| \"text\" 3/7 #t #\\a 4611686018427387904 "
                        "#u8(1 2 3 4 5 6 7 8 9) () (x y . z))";
    for (int port = 0; port <= 1; port++) {
        for (size_t n = 1; ; n++) {
            scm_val input;
            if (port) {
                char source[512] = "(open-input-string \"";
                size_t len = strlen(source);
                for (const char *p = datum; *p; p++) {
                    if (*p == '\\' || *p == '"') source[len++] = '\\';
                    source[len++] = *p;
                }
                memcpy(source + len, "\")", 3);
                CHECK(pscm_eval(vm, "port", source, &input, &error) == PSCM_OK);
            }
            attempt = 0;
            fail_at = n;
            int ok = port ? pscm_call(vm, read, 1, &input, &value, &error)
                          : pscm_eval(vm, "reader-oom", datum, &value, &error) == PSCM_OK;
            fail_at = 0;
            if (!ok) {
                CHECK(error.status == PSCM_ERROR && strstr(error.message, "out of memory"));
                if (port) {
                    scm_val raised = error.condition;
                    CHECK(error.has_condition && pscm_call(vm, read_error, 1, &raised, &value, &error));
                    CHECK(value == SCM_TRUE);
                }
            }
            CHECK(pscm_vm_collect(vm) && used == 0);
            CHECK(pscm_call(vm, pscm_value(saved), 0, NULL, &value, &error));
            CHECK(value == scm_from_fixnum(37));
            if (ok) { CHECK(attempt + 1 == n && n > 30); break; }
        }
    }
    pscm_release(saved);
    pscm_vm_destroy(vm);
    return 0;
}
