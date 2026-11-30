#include "runtime/types.h"
#include "runtime/prims.h"
#include <stdio.h>

int main(void) {
    scm_init();
    scm_val _result;

    scm_val _t0;
    scm_val _t1;
    scm_val _t2;
    _t2 = scm_from_fixnum(3LL);
    scm_val _t3;
    _t3 = scm_from_fixnum(4LL);
    _t1 = scm_mul_n(2, _t2, _t3);
    scm_val _t4;
    _t4 = scm_from_fixnum(10LL);
    _t0 = scm_num_gt(_t1, _t4);
    if (scm_is_truthy(_t0)) {
        scm_val _t5;
        _t5 = scm_from_fixnum(100LL);
        scm_val _t6;
        scm_val _t7;
        _t7 = scm_from_fixnum(50LL);
        scm_val _t8;
        _t8 = scm_from_fixnum(25LL);
        _t6 = scm_sub_n(2, _t7, _t8);
        _result = scm_add_n(2, _t5, _t6);
    } else {
        _result = scm_from_fixnum(0LL);
    }

    // Print final result
    scm_print(_result);
    printf("\n");

    scm_shutdown();
    return 0;
}
