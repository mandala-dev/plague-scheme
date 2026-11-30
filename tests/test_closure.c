#include "runtime/types.h"
#include "runtime/prims.h"
#include <stdio.h>

static scm_val _g_add5;
static scm_val _g_make_adder;

static scm_val _lambda_1(scm_val _closure, scm_val _arg0);
static scm_val _lambda_0(scm_val _closure, scm_val _arg0);

static scm_val _lambda_0(scm_val _closure, scm_val _arg0) {
    scm_val _result;
    _result = scm_make_closure(_lambda_1, 1);
    ((scm_closure_t *)scm_to_ptr(_result))->free_vars[0] = _arg0;
    return _result;
}

static scm_val _lambda_1(scm_val _closure, scm_val _arg0) {
    scm_val _result;
    scm_val _t2;
    _t2 = _arg0;
    scm_val _t3;
    _t3 = ((scm_closure_t *)scm_to_ptr(_closure))->free_vars[0];
    _result = scm_add_n(2, _t2, _t3);
    return _result;
}

// Main body
static void _run_main(void) {
    scm_val _result;

    _g_make_adder = scm_make_closure(_lambda_0, 0);
    _result = SCM_VOID;
    scm_val _t0;
    _t0 = scm_from_fixnum(5LL);
    _g_add5 = scm_call(_g_make_adder, 1, _t0);
    _result = SCM_VOID;
    scm_val _t1;
    _t1 = scm_from_fixnum(10LL);
    _result = scm_call(_g_add5, 1, _t1);

    scm_print(_result);
    printf("\n");
}

int main(void) {
    scm_init();
    _run_main();
    scm_shutdown();
    return 0;
}
