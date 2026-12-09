#include "loop.h"
#include "embed/files.h"
#include "runtime/prims.h"
#include <string.h>
#ifdef _WIN32
#include <io.h>
#define interactive_input() _isatty(_fileno(stdin))
#else
#include <unistd.h>
#define interactive_input() isatty(STDIN_FILENO)
#endif

pscm_status pscm_repl_loop(pscm_vm *vm, char *buffer, pscm_error *error) {
    size_t size = 0;
    int tty = interactive_input();
    for (;;) {
        if (tty) { fputs(size ? "... " : "> ", stdout); fflush(stdout); }
        if (!fgets(buffer + size, (int)(SOURCE_MAX + 2 - size), stdin)) {
            if (size) fprintf(stderr, "%s\n", error->message);
            return !size && !ferror(stdin) ? PSCM_OK : PSCM_ERROR;
        }
        size += strlen(buffer + size);
        if (size > SOURCE_MAX) {
            fprintf(stderr, "<stdin>: source exceeds 64 KiB\n");
            return PSCM_ERROR;
        }
        scm_val value;
        pscm_status status = pscm_eval(vm, "<stdin>", buffer, &value, error);
        if (status == PSCM_INCOMPLETE) continue;
        if (status == PSCM_EXIT || status == PSCM_EMERGENCY_EXIT) return status;
        if (status == PSCM_ERROR) fprintf(stderr, "%s\n", error->message);
        else {
            size_t count = scm_values_count(value);
            for (size_t i = 0; i < count; i++) {
                scm_val item;
                scm_values_ref(value, i, &item);
                if (item != SCM_VOID) { pscm_write_value(stdout, item); fputc('\n', stdout); }
            }
        }
        pscm_vm_collect(vm);
        size = 0;
    }
}
