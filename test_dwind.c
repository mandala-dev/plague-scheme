#include "runtime/types.h"
#include "runtime/prims.h"
#include <stdio.h>

static scm_val _g_result3;
static scm_val _g_result2;
static scm_val _g_test2;
static scm_val _g_cleanup_called;
static scm_val _g_result1;

static scm_val _lambda_13(scm_val _closure, scm_val _k);
static scm_val _lambda_12(scm_val _closure, scm_val _k);
static scm_val _lambda_11(scm_val _closure, scm_val _k);
static scm_val _lambda_10(scm_val _closure, scm_val _k);
static scm_val _lambda_9(scm_val _closure, scm_val _k);
static scm_val _lambda_8(scm_val _closure, scm_val _k);
static scm_val _lambda_7(scm_val _closure, scm_val _k);
static scm_val _lambda_6(scm_val _closure, scm_val _k);
static scm_val _lambda_5(scm_val _closure, scm_val _k);
static scm_val _lambda_4(scm_val _closure, scm_val _k, scm_val _arg0);
static scm_val _lambda_3(scm_val _closure, scm_val _k);
static scm_val _lambda_2(scm_val _closure, scm_val _k);
static scm_val _lambda_1(scm_val _closure, scm_val _k);
static scm_val _lambda_0(scm_val _closure, scm_val _k);

static scm_val _lambda_0(scm_val _closure, scm_val _k) {
    scm_val _result;
    scm_val _t17;
    _t17 = scm_make_string("before ", 7);
    _result = scm_display_port(1, _t17);
    return scm_bounce(_k, _result);
}

static scm_val _lambda_1(scm_val _closure, scm_val _k) {
    scm_val _result;
    scm_val _t18;
    _t18 = scm_make_string("thunk ", 6);
    _result = scm_display_port(1, _t18);
    _result = scm_from_fixnum(42LL);
    return scm_bounce(_k, _result);
}

static scm_val _lambda_2(scm_val _closure, scm_val _k) {
    scm_val _result;
    scm_val _t19;
    _t19 = scm_make_string("after", 5);
    _result = scm_display_port(1, _t19);
    return scm_bounce(_k, _result);
}

static scm_val _lambda_3(scm_val _closure, scm_val _k) {
    scm_val _result;
    scm_val _t20;
    _t20 = scm_make_closure(_lambda_4, 0);
    scm_val _t21 = scm_make_escape_cont(_k);
    _result = scm_bounce2(_t20, _k, _t21);
    return _result;
}

static scm_val _lambda_4(scm_val _closure, scm_val _k, scm_val _arg0) {
    scm_val _result;
    scm_val _t22;
    _t22 = scm_make_closure(_lambda_5, 0);
    scm_val _t23;
    _t23 = scm_make_closure(_lambda_6, 1);
    ((scm_closure_t *)scm_to_ptr(_t23))->free_vars[0] = _arg0;
    scm_val _t24;
    _t24 = scm_make_closure(_lambda_7, 0);
    _result = scm_dynamic_wind(_t22, _t23, _t24);
    return scm_bounce(_k, _result);
}

static scm_val _lambda_5(scm_val _closure, scm_val _k) {
    scm_val _result;
    scm_val _t25;
    _t25 = scm_make_string("entering ", 9);
    _result = scm_display_port(1, _t25);
    return scm_bounce(_k, _result);
}

static scm_val _lambda_6(scm_val _closure, scm_val _k) {
    scm_val _result;
    scm_val _t26;
    _t26 = scm_make_string("in-thunk ", 9);
    _result = scm_display_port(1, _t26);
    scm_val _t27;
    _t27 = scm_intern("escaped", 7);
    _result = scm_bounce_n(((scm_closure_t *)scm_to_ptr(_closure))->free_vars[0], 2, _k, _t27);
    return _result;
}

static scm_val _lambda_7(scm_val _closure, scm_val _k) {
    scm_val _result;
    scm_val _t28;
    _t28 = scm_make_string("exiting", 7);
    _result = scm_display_port(1, _t28);
    return scm_bounce(_k, _result);
}

static scm_val _lambda_8(scm_val _closure, scm_val _k) {
    scm_val _result;
    scm_val _t29;
    _t29 = scm_make_string("[outer-before]", 14);
    _result = scm_display_port(1, _t29);
    return scm_bounce(_k, _result);
}

static scm_val _lambda_9(scm_val _closure, scm_val _k) {
    scm_val _result;
    scm_val _t30;
    _t30 = scm_make_closure(_lambda_10, 0);
    scm_val _t31;
    _t31 = scm_make_closure(_lambda_11, 0);
    scm_val _t32;
    _t32 = scm_make_closure(_lambda_12, 0);
    _result = scm_dynamic_wind(_t30, _t31, _t32);
    return scm_bounce(_k, _result);
}

static scm_val _lambda_10(scm_val _closure, scm_val _k) {
    scm_val _result;
    scm_val _t33;
    _t33 = scm_make_string("[inner-before]", 14);
    _result = scm_display_port(1, _t33);
    return scm_bounce(_k, _result);
}

static scm_val _lambda_11(scm_val _closure, scm_val _k) {
    scm_val _result;
    scm_val _t34;
    _t34 = scm_make_string("[thunk]", 7);
    _result = scm_display_port(1, _t34);
    _result = scm_intern("nested-result", 13);
}

static scm_val _lambda_12(scm_val _closure, scm_val _k) {
    scm_val _result;
    scm_val _t35;
    _t35 = scm_make_string("[inner-after]", 13);
    _result = scm_display_port(1, _t35);
    return scm_bounce(_k, _result);
}

static scm_val _lambda_13(scm_val _closure, scm_val _k) {
    scm_val _result;
    scm_val _t36;
    _t36 = scm_make_string("[outer-after]", 13);
    _result = scm_display_port(1, _t36);
    return scm_bounce(_k, _result);
}

// Main body
static void _run_main(void) {
    scm_val _result;

    scm_val _t0;
    _t0 = scm_make_string("Testing dynamic-wind...", 23);
    _result = scm_display_port(1, _t0);
    _result = scm_newline_port(0);
    scm_val _t1;
    _t1 = scm_make_string("Test 1: Basic dynamic-wind", 26);
    _result = scm_display_port(1, _t1);
    _result = scm_newline_port(0);
    scm_val _t2;
    _t2 = scm_make_closure(_lambda_0, 0);
    scm_val _t3;
    _t3 = scm_make_closure(_lambda_1, 0);
    scm_val _t4;
    _t4 = scm_make_closure(_lambda_2, 0);
    _g_result1 = scm_dynamic_wind(_t2, _t3, _t4);
    _result = SCM_VOID;
    _result = scm_newline_port(0);
    scm_val _t5;
    _t5 = scm_make_string("Result 1: ", 10);
    _result = scm_display_port(1, _t5);
    scm_val _t6;
    _t6 = _g_result1;
    _result = scm_display_port(1, _t6);
    _result = scm_newline_port(0);
    scm_val _t7;
    _t7 = scm_make_string("Test 2: Dynamic-wind with cleanup", 33);
    _result = scm_display_port(1, _t7);
    _result = scm_newline_port(0);
    _g_cleanup_called = SCM_FALSE;
    _result = SCM_VOID;
    _g_test2 = scm_make_closure(_lambda_3, 0);
    _result = SCM_VOID;
    _g_result2 = scm_call(_g_test2, 0);
    _result = SCM_VOID;
    _result = scm_newline_port(0);
    scm_val _t8;
    _t8 = scm_make_string("Result 2: ", 10);
    _result = scm_display_port(1, _t8);
    scm_val _t9;
    _t9 = _g_result2;
    _result = scm_display_port(1, _t9);
    _result = scm_newline_port(0);
    scm_val _t10;
    _t10 = scm_make_string("Test 3: Nested dynamic-winds", 28);
    _result = scm_display_port(1, _t10);
    _result = scm_newline_port(0);
    scm_val _t11;
    _t11 = scm_make_closure(_lambda_8, 0);
    scm_val _t12;
    _t12 = scm_make_closure(_lambda_9, 0);
    scm_val _t13;
    _t13 = scm_make_closure(_lambda_13, 0);
    _g_result3 = scm_dynamic_wind(_t11, _t12, _t13);
    _result = SCM_VOID;
    _result = scm_newline_port(0);
    scm_val _t14;
    _t14 = scm_make_string("Result 3: ", 10);
    _result = scm_display_port(1, _t14);
    scm_val _t15;
    _t15 = _g_result3;
    _result = scm_display_port(1, _t15);
    _result = scm_newline_port(0);
    scm_val _t16;
    _t16 = scm_make_string("All dynamic-wind tests passed!", 30);
    _result = scm_display_port(1, _t16);
    _result = scm_newline_port(0);

    scm_print(_result);
    printf("\n");
}

int main(void) {
    scm_init();
    _run_main();
    scm_shutdown();
    return 0;
}
