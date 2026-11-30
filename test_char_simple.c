#include "runtime/types.h"
#include "runtime/prims.h"
#include <stdio.h>

static scm_val _g_test;

static scm_val _lambda_0(scm_val _closure, scm_val _k, scm_val _arg0, scm_val _arg1, scm_val _arg2);

static scm_val _lambda_0(scm_val _closure, scm_val _k, scm_val _arg0, scm_val _arg1, scm_val _arg2) {
    scm_val _result;
    scm_val _t12;
    _t12 = _arg0;
    _result = scm_display_port(1, _t12);
    scm_val _t13;
    _t13 = scm_make_string(": ", 2);
    _result = scm_display_port(1, _t13);
    scm_val _t14;
    scm_val _t15;
    _t15 = _arg1;
    scm_val _t16;
    _t16 = _arg2;
    _t14 = scm_equal(_t15, _t16);
    if (scm_is_truthy(_t14)) {
        scm_val _t17;
        _t17 = scm_make_string("PASS", 4);
        _result = scm_display_port(1, _t17);
    } else {
        scm_val _t18;
        _t18 = scm_make_string("FAIL - expected ", 16);
        _result = scm_display_port(1, _t18);
        scm_val _t19;
        _t19 = _arg1;
        _result = scm_display_port(1, _t19);
        scm_val _t20;
        _t20 = scm_make_string(" got ", 5);
        _result = scm_display_port(1, _t20);
        scm_val _t21;
        _t21 = _arg2;
        _result = scm_display_port(1, _t21);
    }
    _result = scm_newline_port(0);
    return scm_bounce(_k, _result);
}

// Main body
static void _run_main(void) {
    scm_val _result;

    _g_test = scm_make_closure(_lambda_0, 0);
    _result = SCM_VOID;
    scm_val _t0;
    _t0 = scm_make_string("char literal", 12);
    scm_val _t1;
    _t1 = scm_make_char(65);
    scm_val _t2;
    _t2 = scm_make_char(65);
    _result = scm_call(_g_test, 3, _t0, _t1, _t2);
    scm_val _t3;
    _t3 = scm_make_string("char-upcase", 11);
    scm_val _t4;
    _t4 = scm_make_char(65);
    scm_val _t5;
    scm_val _t6;
    _t6 = scm_make_char(97);
    _t5 = scm_char_upcase(_t6);
    _result = scm_call(_g_test, 3, _t3, _t4, _t5);
    scm_val _t7;
    _t7 = scm_make_string("string-ref", 10);
    scm_val _t8;
    _t8 = scm_make_char(101);
    scm_val _t9;
    scm_val _t10;
    _t10 = scm_make_string("hello", 5);
    scm_val _t11;
    _t11 = scm_from_fixnum(1LL);
    _t9 = scm_string_ref(_t10, _t11);
    _result = scm_call(_g_test, 3, _t7, _t8, _t9);

    scm_print(_result);
    printf("\n");
}

int main(void) {
    scm_init();
    _run_main();
    scm_shutdown();
    return 0;
}
