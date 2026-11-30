#include "runtime/types.h"
#include "runtime/prims.h"
#include <stdio.h>


static scm_val _lambda_0(scm_val _closure, scm_val _arg0);

static scm_val _lambda_0(scm_val _closure, scm_val _arg0) {
    scm_val _result;
    scm_val _t2;
    _t2 = _arg0;
    scm_val _t3;
    _t3 = scm_from_fixnum(1LL);
    _result = scm_add_n(2, _t2, _t3);
    return _result;
}

// Main body
static void _run_main(void) {
    scm_val _result;

    scm_val _t0;
    _t0 = scm_make_closure(_lambda_0, 0);
    scm_val _t1;
    _t1 = scm_from_fixnum(5LL);
    _result = scm_call(_t0, 1, _t1);

    scm_print(_result);
    printf("\n");
}

int main(void) {
    scm_init();
    _run_main();
    scm_shutdown();
    return 0;
}
