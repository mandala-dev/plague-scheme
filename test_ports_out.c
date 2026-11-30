#include "runtime/types.h"
#include "runtime/prims.h"
#include <stdio.h>


// Main body
static void _run_main(void) {
    scm_val _result;

    scm_val _t0;
    _t0 = scm_make_string("Testing port predicates...", 26);
    _result = scm_display_port(1, _t0);
    _result = scm_newline_port(0);
    scm_val _t1;
    _t1 = scm_make_string("current-input-port: ", 20);
    _result = scm_display_port(1, _t1);
    scm_val _t2;
    scm_val _t3;
    _t3 = scm_current_input_port();
    _t2 = scm_input_portp(_t3);
    _result = scm_display_port(1, _t2);
    _result = scm_newline_port(0);
    scm_val _t4;
    _t4 = scm_make_string("current-output-port: ", 21);
    _result = scm_display_port(1, _t4);
    scm_val _t5;
    scm_val _t6;
    _t6 = scm_current_output_port();
    _t5 = scm_output_portp(_t6);
    _result = scm_display_port(1, _t5);
    _result = scm_newline_port(0);
    scm_val _t7;
    _t7 = scm_make_string("port? of current-output-port: ", 30);
    _result = scm_display_port(1, _t7);
    scm_val _t8;
    scm_val _t9;
    _t9 = scm_current_output_port();
    _t8 = scm_portp(_t9);
    _result = scm_display_port(1, _t8);
    _result = scm_newline_port(0);
    scm_val _t10;
    _t10 = scm_make_string("textual-port? of stdout: ", 25);
    _result = scm_display_port(1, _t10);
    scm_val _t11;
    scm_val _t12;
    _t12 = scm_current_output_port();
    _t11 = scm_textual_portp(_t12);
    _result = scm_display_port(1, _t11);
    _result = scm_newline_port(0);
    scm_val _t13;
    _t13 = scm_make_string("input-port-open? of stdin: ", 27);
    _result = scm_display_port(1, _t13);
    scm_val _t14;
    scm_val _t15;
    _t15 = scm_current_input_port();
    _t14 = scm_input_port_openp(_t15);
    _result = scm_display_port(1, _t14);
    _result = scm_newline_port(0);
    scm_val _t16;
    _t16 = scm_make_string("output-port-open? of stdout: ", 29);
    _result = scm_display_port(1, _t16);
    scm_val _t17;
    scm_val _t18;
    _t18 = scm_current_output_port();
    _t17 = scm_output_port_openp(_t18);
    _result = scm_display_port(1, _t17);
    _result = scm_newline_port(0);
    scm_val _t19;
    _t19 = scm_make_string("eof-object?: ", 13);
    _result = scm_display_port(1, _t19);
    scm_val _t20;
    scm_val _t21;
    _t21 = scm_eof_object();
    _t20 = scm_eof_objectp(_t21);
    _result = scm_display_port(1, _t20);
    _result = scm_newline_port(0);
    scm_val _t22;
    _t22 = scm_make_string("eof-object? on #f: ", 19);
    _result = scm_display_port(1, _t22);
    scm_val _t23;
    scm_val _t24;
    _t24 = SCM_FALSE;
    _t23 = scm_eof_objectp(_t24);
    _result = scm_display_port(1, _t23);
    _result = scm_newline_port(0);
    scm_val _t25;
    _t25 = scm_make_string("write-string test: ", 19);
    _result = scm_display_port(1, _t25);
    scm_val _t26;
    _t26 = scm_make_string("hello, world!", 13);
    _result = scm_write_string(1, _t26);
    _result = scm_newline_port(0);
    scm_val _t27;
    _t27 = scm_make_string("write-char test: ", 17);
    _result = scm_display_port(1, _t27);
    scm_val _t28;
    _t28 = scm_make_char(72);
    _result = scm_write_char(1, _t28);
    scm_val _t29;
    _t29 = scm_make_char(105);
    _result = scm_write_char(1, _t29);
    scm_val _t30;
    _t30 = scm_make_char(33);
    _result = scm_write_char(1, _t30);
    _result = scm_newline_port(0);
    scm_val _t31;
    _t31 = scm_make_string("write: ", 7);
    _result = scm_display_port(1, _t31);
    scm_val _t32;
    _t32 = scm_make_string("a string", 8);
    _result = scm_write_port(1, _t32);
    _result = scm_newline_port(0);
    scm_val _t33;
    _t33 = scm_make_string("display: ", 9);
    _result = scm_display_port(1, _t33);
    scm_val _t34;
    _t34 = scm_make_string("a string", 8);
    _result = scm_display_port(1, _t34);
    _result = scm_newline_port(0);
    _result = scm_flush_output_port(0);
    scm_val _t35;
    _t35 = scm_make_string("All port tests passed!", 22);
    _result = scm_display_port(1, _t35);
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
