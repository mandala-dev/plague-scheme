#include "embed/internal.h"
#include <stdio.h>
#include <string.h>

// Compare the evaluator's actual namespace, including syntax and aliases, with
// the independent Appendix A inventory. Scheme has no environment enumerator.
int main(int argc, char **argv) {
    if (argc != 2)
        return 1;
    FILE *inventory = fopen(argv[1], "r");
    pscm_error error = {0};
    pscm_vm *vm = pscm_vm_create(NULL, &error);
    if (!vm || !inventory)
        return 1;
    char row[256], current[64] = "";
    size_t remaining = 0, rows = 0, libraries = 0;
    environment_t *scope = NULL;
    if (!fgets(row, sizeof(row), inventory))
        return 1;
    while (fgets(row, sizeof(row), inventory)) {
        row[strcspn(row, "\r\n")] = 0;
        char *id = strchr(row, '\t');
        if (!id)
            return 1;
        *id++ = 0;
        if (strcmp(row, current)) {
            if (remaining || strlen(row) >= sizeof(current))
                return 1;
            strcpy(current, row);
            char source[128];
            snprintf(source, sizeof(source), "(environment '(scheme %s))", current);
            scm_val spec;
            if (!pscm_vm_collect(vm) || pscm_eval(vm, "exports", source, &spec, &error) != PSCM_OK) {
                fprintf(stderr, "%s: %s\n", current, error.message);
                return 1;
            }
            scope = pscm_environment_scope(vm, spec);
            for (binding_t *b = scope->bindings; b; b = b->next)
                remaining++;
            libraries++;
        }
        if (!remaining || !pscm_find_binding(scope, id)) {
            fprintf(stderr, "(scheme %s) missing %s\n", current, id);
            return 1;
        }
        remaining--;
        rows++;
    }
    int ok = !ferror(inventory) && !remaining && libraries == 16;
    fclose(inventory);
    pscm_vm_destroy(vm);
    printf("Checked %zu exports across %zu libraries\n", rows, libraries);
    return ok ? 0 : 1;
}
