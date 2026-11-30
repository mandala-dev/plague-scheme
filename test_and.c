#include "runtime/types.h"
#include "runtime/prims.h"
#include <stdio.h>


// Main body
static void _run_main(void) {
    scm_val _result;

    scm_val _t0;
    _t0 = SCM_TRUE;
    if (scm_is_truthy(_t0)) {
        scm_val _t1;
        _t1 = SCM_TRUE;
        if (scm_is_truthy(_t1)) {
            _result = SCM_TRUE;
        } else {
            _result = SCM_FALSE;
        }
    } else {
        _result = SCM_FALSE;
    }

    scm_print(_result);
    printf("\n");
}

int main(void) {
    scm_init();
    _run_main();
    scm_shutdown();
    return 0;
}
