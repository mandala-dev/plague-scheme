#include "runtime/types.h"
#include "runtime/prims.h"
#include <stdio.h>


// Main body
static void _run_main(void) {
    scm_val _result;

    scm_val _t0;
    scm_val _t1;
    _t1 = scm_from_fixnum(1LL);
    scm_val _t2;
    _t2 = scm_from_fixnum(2LL);
    _t0 = scm_num_eq(_t1, _t2);
    if (scm_is_truthy(_t0)) {
        _result = scm_from_fixnum(10LL);
    } else {
        scm_val _t3;
        scm_val _t4;
        _t4 = scm_from_fixnum(2LL);
        scm_val _t5;
        _t5 = scm_from_fixnum(2LL);
        _t3 = scm_num_eq(_t4, _t5);
        if (scm_is_truthy(_t3)) {
            _result = scm_from_fixnum(20LL);
        } else {
            _result = scm_from_fixnum(30LL);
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
