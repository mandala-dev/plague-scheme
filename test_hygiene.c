#include "runtime/types.h"
#include "runtime/prims.h"
#include <stdio.h>


// Main body
static void _run_main(void) {
    scm_val _result;

    scm_val _t0;
    _t0 = scm_from_fixnum(999LL);
    scm_val _t1;
    _t1 = SCM_FALSE;
    scm_val _t2;
    _t2 = _t1;
    if (scm_is_truthy(_t2)) {
        _result = _t1;
    } else {
        _result = _t0;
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
