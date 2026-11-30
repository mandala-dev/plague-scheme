#include "runtime/types.h"
#include "runtime/prims.h"
#include <stdio.h>

int main(void) {
    scm_init();
    scm_val _result;

    scm_val _t0;
    _t0 = scm_make_string("List operations: ", 17);
    _result = scm_display(_t0);
    _result = scm_newline();
    scm_val _t1;
    scm_val _t2;
    _t2 = scm_from_fixnum(1LL);
    scm_val _t3;
    scm_val _t4;
    _t4 = scm_from_fixnum(2LL);
    scm_val _t5;
    _t5 = SCM_NIL;
    _t3 = scm_cons(_t4, _t5);
    _t1 = scm_cons(_t2, _t3);
    _result = scm_car(_t1);

    // Print final result
    scm_print(_result);
    printf("\n");

    scm_shutdown();
    return 0;
}
