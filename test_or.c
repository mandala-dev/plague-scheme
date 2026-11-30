#include "runtime/types.h"
#include "runtime/prims.h"
#include <stdio.h>


// Main body
static void _run_main(void) {
    scm_val _result;

    scm_val _t0;
    _t0 = SCM_FALSE;
    scm_val _t1;
    _t1 = _t0;
    if (scm_is_truthy(_t1)) {
        _result = _t0;
    } else {
        scm_val _t2;
        _t2 = SCM_FALSE;
        scm_val _t3;
        _t3 = _t2;
        if (scm_is_truthy(_t3)) {
            _result = _t2;
        } else {
            scm_val _t4;
            _t4 = scm_from_fixnum(42LL);
            scm_val _t5;
            _t5 = _t4;
            if (scm_is_truthy(_t5)) {
                _result = _t4;
            } else {
                _result = scm_from_fixnum(100LL);
            }
        }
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
