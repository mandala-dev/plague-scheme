#include "runtime/types.h"
#include "runtime/prims.h"
#include <stdio.h>

static scm_val _g_c3;
static scm_val _g_c2;
static scm_val _g_c1;

// Main body
static void _run_main(void) {
    scm_val _result;

    scm_val _t0;
    _t0 = scm_make_string("Testing character equality...", 29);
    _result = scm_display_port(1, _t0);
    _result = scm_newline_port(0);
    _g_c1 = scm_make_char(65);
    _result = SCM_VOID;
    _g_c2 = scm_make_char(65);
    _result = SCM_VOID;
    scm_val _t1;
    _t1 = scm_make_string("c1 = ", 5);
    _result = scm_display_port(1, _t1);
    scm_val _t2;
    _t2 = _g_c1;
    _result = scm_display_port(1, _t2);
    _result = scm_newline_port(0);
    scm_val _t3;
    _t3 = scm_make_string("c2 = ", 5);
    _result = scm_display_port(1, _t3);
    scm_val _t4;
    _t4 = _g_c2;
    _result = scm_display_port(1, _t4);
    _result = scm_newline_port(0);
    scm_val _t5;
    _t5 = scm_make_string("char=? c1 c2 = ", 15);
    _result = scm_display_port(1, _t5);
    scm_val _t6;
    scm_val _t7;
    _t7 = _g_c1;
    scm_val _t8;
    _t8 = _g_c2;
    _t6 = scm_char_eq(_t7, _t8);
    _result = scm_display_port(1, _t6);
    _result = scm_newline_port(0);
    scm_val _t9;
    _t9 = scm_make_string("eqv? c1 c2 = ", 13);
    _result = scm_display_port(1, _t9);
    scm_val _t10;
    scm_val _t11;
    _t11 = _g_c1;
    scm_val _t12;
    _t12 = _g_c2;
    _t10 = scm_eqv(_t11, _t12);
    _result = scm_display_port(1, _t10);
    _result = scm_newline_port(0);
    scm_val _t13;
    _t13 = scm_make_string("equal? c1 c2 = ", 15);
    _result = scm_display_port(1, _t13);
    scm_val _t14;
    scm_val _t15;
    _t15 = _g_c1;
    scm_val _t16;
    _t16 = _g_c2;
    _t14 = scm_equal(_t15, _t16);
    _result = scm_display_port(1, _t14);
    _result = scm_newline_port(0);
    scm_val _t17;
    _t17 = scm_make_string("eq? c1 c2 = ", 12);
    _result = scm_display_port(1, _t17);
    scm_val _t18;
    scm_val _t19;
    _t19 = _g_c1;
    scm_val _t20;
    _t20 = _g_c2;
    _t18 = scm_eq(_t19, _t20);
    _result = scm_display_port(1, _t18);
    _result = scm_newline_port(0);
    scm_val _t21;
    _t21 = scm_make_char(97);
    _g_c3 = scm_char_upcase(_t21);
    _result = SCM_VOID;
    scm_val _t22;
    _t22 = scm_make_string("c3 = (char-upcase #\\a) = ", 26);
    _result = scm_display_port(1, _t22);
    scm_val _t23;
    _t23 = _g_c3;
    _result = scm_display_port(1, _t23);
    _result = scm_newline_port(0);
    scm_val _t24;
    _t24 = scm_make_string("equal? c3 c1 = ", 15);
    _result = scm_display_port(1, _t24);
    scm_val _t25;
    scm_val _t26;
    _t26 = _g_c3;
    scm_val _t27;
    _t27 = _g_c1;
    _t25 = scm_equal(_t26, _t27);
    _result = scm_display_port(1, _t25);
    _result = scm_newline_port(0);
    scm_val _t28;
    _t28 = scm_make_string("char=? c3 c1 = ", 15);
    _result = scm_display_port(1, _t28);
    scm_val _t29;
    scm_val _t30;
    _t30 = _g_c3;
    scm_val _t31;
    _t31 = _g_c1;
    _t29 = scm_char_eq(_t30, _t31);
    _result = scm_display_port(1, _t29);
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
