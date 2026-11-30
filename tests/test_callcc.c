#include "runtime/types.h"
#include "runtime/prims.h"
#include <stdio.h>

static scm_val _g_test_escape;

static scm_val _lambda_1(scm_val _closure, scm_val _k, scm_val _arg0);
static scm_val _lambda_0(scm_val _closure, scm_val _k);

static scm_val _lambda_0(scm_val _closure, scm_val _k) {
    scm_val _result;
    scm_val _t0;
    _t0 = scm_make_closure(_lambda_1, 0);
    scm_val _t1 = scm_make_escape_cont(_k);
    _result = scm_bounce2(_t0, _k, _t1);
    return _result;
}

static scm_val _lambda_1(scm_val _closure, scm_val _k, scm_val _arg0) {
    scm_val _result;
    scm_val _t2;
    _t2 = scm_from_fixnum(42LL);
    _result = scm_call(_arg0, 1, _t2);
    _result = scm_from_fixnum(100LL);
    return scm_bounce(_k, _result);
}

// Main body
static void _run_main(void) {
    scm_val _result;

    _g_test_escape = scm_make_closure(_lambda_0, 0);
    _result = SCM_VOID;
    _result = scm_call(_g_test_escape, 0);

    scm_print(_result);
    printf("\n");
}

int main(void) {
    scm_init();
    _run_main();
    scm_shutdown();
    return 0;
}
