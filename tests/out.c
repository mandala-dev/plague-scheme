#include "runtime/types.h"
#include "runtime/prims.h"
#include <stdio.h>

static scm_val _g_count_down;

static scm_val _lambda_0(scm_val _closure, scm_val _k, scm_val _arg0);

static scm_val _lambda_0(scm_val _closure, scm_val _k, scm_val _arg0) {
    scm_val _result;
    scm_val _t1;
    scm_val _t2;
    _t2 = _arg0;
    scm_val _t3;
    _t3 = scm_from_fixnum(0LL);
    _t1 = scm_num_eq(_t2, _t3);
    if (scm_is_truthy(_t1)) {
        _result = scm_from_fixnum(0LL);
        return scm_bounce(_k, _result);
    } else {
        scm_val _t4;
        scm_val _t5;
        _t5 = _arg0;
        scm_val _t6;
        _t6 = scm_from_fixnum(1LL);
        _t4 = scm_sub_n(2, _t5, _t6);
        _result = scm_bounce_n(_g_count_down, 2, _k, _t4);
        return _result;
    }
}

// Main body
static void _run_main(void) {
    scm_val _result;

    _g_count_down = scm_make_closure(_lambda_0, 0);
    _result = SCM_VOID;
    scm_val _t0;
    _t0 = scm_from_fixnum(10LL);
    _result = scm_call(_g_count_down, 1, _t0);

    scm_print(_result);
    printf("\n");
}

int main(void) {
    scm_init();
    _run_main();
    scm_shutdown();
    return 0;
}
