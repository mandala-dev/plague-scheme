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
        _t1 = scm_from_fixnum(1LL);
        scm_val _t2;
        _t2 = scm_from_fixnum(2LL);
        _result = scm_add_n(2, _t1, _t2);
        scm_val _t3;
        _t3 = scm_from_fixnum(3LL);
        scm_val _t4;
        _t4 = scm_from_fixnum(4LL);
        _result = scm_add_n(2, _t3, _t4);
        scm_val _t5;
        _t5 = scm_from_fixnum(5LL);
        scm_val _t6;
        _t6 = scm_from_fixnum(6LL);
        _result = scm_mul_n(2, _t5, _t6);
    } else {
        _result = SCM_VOID;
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
