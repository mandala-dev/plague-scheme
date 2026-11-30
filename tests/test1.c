#include "runtime/types.h"
#include "runtime/prims.h"
#include <stdio.h>

int main(void) {
    scm_init();
    scm_val _result;

    scm_val _t0;
    _t0 = scm_from_fixnum(1LL);
    scm_val _t1;
    _t1 = scm_from_fixnum(2LL);
    _result = scm_add_n(2, _t0, _t1);

    // Print final result
    scm_print(_result);
    printf("\n");

    scm_shutdown();
    return 0;
}
