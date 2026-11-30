#include "runtime/types.h"
#include "runtime/prims.h"
#include <stdio.h>

static scm_val _g_test_err;
static scm_val _g_result3;
static scm_val _g_test3;
static scm_val _g_result2;
static scm_val _g_result1;

static scm_val _lambda_7(scm_val _closure, scm_val _k);
static scm_val _lambda_6(scm_val _closure, scm_val _k, scm_val _arg0);
static scm_val _lambda_5(scm_val _closure, scm_val _k, scm_val _arg0);
static scm_val _lambda_4(scm_val _closure, scm_val _k);
static scm_val _lambda_3(scm_val _closure, scm_val _k);
static scm_val _lambda_2(scm_val _closure, scm_val _k, scm_val _arg0);
static scm_val _lambda_1(scm_val _closure, scm_val _k);
static scm_val _lambda_0(scm_val _closure, scm_val _k, scm_val _arg0);

static scm_val _lambda_0(scm_val _closure, scm_val _k, scm_val _arg0) {
    scm_val _result;
    scm_val _t19;
    _t19 = scm_make_string("Handler should not be called", 28);
    _result = scm_display_port(1, _t19);
    _result = scm_newline_port(0);
    _result = scm_intern("error", 5);
}

static scm_val _lambda_1(scm_val _closure, scm_val _k) {
    scm_val _result;
    scm_val _t20;
    _t20 = scm_make_string("Thunk executing normally", 24);
    _result = scm_display_port(1, _t20);
    _result = scm_newline_port(0);
    _result = scm_from_fixnum(100LL);
    return scm_bounce(_k, _result);
}

static scm_val _lambda_2(scm_val _closure, scm_val _k, scm_val _arg0) {
    scm_val _result;
    scm_val _t21;
    _t21 = scm_make_string("Handler for continuable: ", 25);
    _result = scm_display_port(1, _t21);
    scm_val _t22;
    _t22 = _arg0;
    _result = scm_display_port(1, _t22);
    _result = scm_newline_port(0);
    _result = scm_from_fixnum(999LL);
    return scm_bounce(_k, _result);
}

static scm_val _lambda_3(scm_val _closure, scm_val _k) {
    scm_val _result;
    scm_val _t23;
    _t23 = scm_from_fixnum(1LL);
    scm_val _t24;
    scm_val _t25;
    _t25 = scm_intern("my-exception", 12);
    _t24 = scm_raise_continuable(_t25);
    _result = scm_add_n(2, _t23, _t24);
    return scm_bounce(_k, _result);
}

static scm_val _lambda_4(scm_val _closure, scm_val _k) {
    scm_val _result;
    scm_val _t26;
    _t26 = scm_make_closure(_lambda_5, 0);
    scm_val _t27 = scm_make_escape_cont(_k);
    _result = scm_bounce2(_t26, _k, _t27);
    return _result;
}

static scm_val _lambda_5(scm_val _closure, scm_val _k, scm_val _arg0) {
    scm_val _result;
    scm_val _t28;
    _t28 = scm_make_closure(_lambda_6, 1);
    ((scm_closure_t *)scm_to_ptr(_t28))->free_vars[0] = _arg0;
    scm_val _t29;
    _t29 = scm_make_closure(_lambda_7, 0);
    _result = scm_with_exception_handler(_t28, _t29);
    return scm_bounce(_k, _result);
}

static scm_val _lambda_6(scm_val _closure, scm_val _k, scm_val _arg0) {
    scm_val _result;
    scm_val _t30;
    _t30 = scm_make_string("Handler caught: ", 16);
    _result = scm_display_port(1, _t30);
    scm_val _t31;
    _t31 = _arg0;
    _result = scm_display_port(1, _t31);
    _result = scm_newline_port(0);
    scm_val _t32;
    _t32 = scm_intern("caught", 6);
    _result = scm_bounce_n(((scm_closure_t *)scm_to_ptr(_closure))->free_vars[0], 2, _k, _t32);
    return _result;
}

static scm_val _lambda_7(scm_val _closure, scm_val _k) {
    scm_val _result;
    scm_val _t33;
    _t33 = scm_intern("test-error", 10);
    _result = scm_raise(_t33);
    _result = scm_intern("should-not-reach", 16);
}

// Main body
static void _run_main(void) {
    scm_val _result;

    scm_val _t0;
    _t0 = scm_make_string("Testing exception handling...", 29);
    _result = scm_display_port(1, _t0);
    _result = scm_newline_port(0);
    scm_val _t1;
    _t1 = scm_make_string("Test 1: Thunk without exception", 31);
    _result = scm_display_port(1, _t1);
    _result = scm_newline_port(0);
    scm_val _t2;
    _t2 = scm_make_closure(_lambda_0, 0);
    scm_val _t3;
    _t3 = scm_make_closure(_lambda_1, 0);
    _g_result1 = scm_with_exception_handler(_t2, _t3);
    _result = SCM_VOID;
    scm_val _t4;
    _t4 = scm_make_string("Result 1: ", 10);
    _result = scm_display_port(1, _t4);
    scm_val _t5;
    _t5 = _g_result1;
    _result = scm_display_port(1, _t5);
    _result = scm_newline_port(0);
    scm_val _t6;
    _t6 = scm_make_string("Test 2: raise-continuable", 25);
    _result = scm_display_port(1, _t6);
    _result = scm_newline_port(0);
    scm_val _t7;
    _t7 = scm_make_closure(_lambda_2, 0);
    scm_val _t8;
    _t8 = scm_make_closure(_lambda_3, 0);
    _g_result2 = scm_with_exception_handler(_t7, _t8);
    _result = SCM_VOID;
    scm_val _t9;
    _t9 = scm_make_string("Result 2: ", 10);
    _result = scm_display_port(1, _t9);
    scm_val _t10;
    _t10 = _g_result2;
    _result = scm_display_port(1, _t10);
    _result = scm_newline_port(0);
    scm_val _t11;
    _t11 = scm_make_string("Test 3: Catching exception with call/cc", 39);
    _result = scm_display_port(1, _t11);
    _result = scm_newline_port(0);
    _g_test3 = scm_make_closure(_lambda_4, 0);
    _result = SCM_VOID;
    _g_result3 = scm_call(_g_test3, 0);
    _result = SCM_VOID;
    scm_val _t12;
    _t12 = scm_make_string("Result 3: ", 10);
    _result = scm_display_port(1, _t12);
    scm_val _t13;
    _t13 = _g_result3;
    _result = scm_display_port(1, _t13);
    _result = scm_newline_port(0);
    scm_val _t14;
    _t14 = scm_make_string("Test 4: error-object predicates", 31);
    _result = scm_display_port(1, _t14);
    _result = scm_newline_port(0);
    scm_val _t15;
    _t15 = scm_from_fixnum(42LL);
    _g_test_err = scm_error_objectp(_t15);
    _result = SCM_VOID;
    scm_val _t16;
    _t16 = scm_make_string("error-object? of 42: ", 21);
    _result = scm_display_port(1, _t16);
    scm_val _t17;
    _t17 = _g_test_err;
    _result = scm_display_port(1, _t17);
    _result = scm_newline_port(0);
    scm_val _t18;
    _t18 = scm_make_string("All exception tests passed!", 27);
    _result = scm_display_port(1, _t18);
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
