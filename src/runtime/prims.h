#ifndef PSCM_PRIMS_H
#define PSCM_PRIMS_H

#include "types.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
#define PSCM_BUILTIN(id, name, minimum, maximum, ...) SCM_BUILTIN_##id,
#include "builtins.def"
#undef PSCM_BUILTIN
    SCM_BUILTIN_COUNT
} scm_builtin_id;

const char *scm_builtin_name(scm_builtin_id id);
scm_val scm_builtin_procedure(scm_builtin_id id);
scm_val scm_builtin_invoke(scm_builtin_id id, size_t argc, const scm_val *argv);

// Arithmetic primitives
scm_val scm_add(scm_val a, scm_val b);
scm_val scm_sub(scm_val a, scm_val b);
scm_val scm_mul(scm_val a, scm_val b);
scm_val scm_div(scm_val a, scm_val b);
scm_val scm_quotient(scm_val a, scm_val b);
scm_val scm_remainder(scm_val a, scm_val b);
scm_val scm_modulo(scm_val a, scm_val b);

// Variadic arithmetic (for generated code)
scm_val scm_add_n(int argc, ...);
scm_val scm_sub_n(int argc, ...);
scm_val scm_mul_n(int argc, ...);

// Comparison primitives
scm_val scm_num_eq(scm_val a, scm_val b);
scm_val scm_num_lt(scm_val a, scm_val b);
scm_val scm_num_gt(scm_val a, scm_val b);
scm_val scm_num_le(scm_val a, scm_val b);
scm_val scm_num_ge(scm_val a, scm_val b);

// Type predicates
scm_val scm_pairp(scm_val v);
scm_val scm_nullp(scm_val v);
scm_val scm_numberp(scm_val v);
scm_val scm_booleanp(scm_val v);
scm_val scm_symbolp(scm_val v);
scm_val scm_stringp(scm_val v);
scm_val scm_procedurep(scm_val v);
scm_val scm_charp(scm_val v);
scm_val scm_vectorp(scm_val v);

// Numeric type predicates
scm_val scm_integerp(scm_val v);
scm_val scm_realp(scm_val v);
scm_val scm_rationalp(scm_val v);
scm_val scm_complexp(scm_val v);
scm_val scm_exactp(scm_val v);
scm_val scm_inexactp(scm_val v);

// Numeric value predicates
scm_val scm_zerop(scm_val v);
scm_val scm_positivep(scm_val v);
scm_val scm_negativep(scm_val v);
scm_val scm_oddp(scm_val v);
scm_val scm_evenp(scm_val v);
scm_val scm_finitep(scm_val v);
scm_val scm_infinitep(scm_val v);
scm_val scm_nanp(scm_val v);

// Math functions
scm_val scm_abs(scm_val v);
scm_val scm_max(scm_val a, scm_val b);
scm_val scm_min(scm_val a, scm_val b);
scm_val scm_max_n(int argc, ...);
scm_val scm_min_n(int argc, ...);
scm_val scm_floor(scm_val v);
scm_val scm_ceiling(scm_val v);
scm_val scm_truncate(scm_val v);
scm_val scm_round(scm_val v);
scm_val scm_gcd(scm_val a, scm_val b);
scm_val scm_lcm(scm_val a, scm_val b);
scm_val scm_gcd_n(int argc, ...);
scm_val scm_lcm_n(int argc, ...);
scm_val scm_sqrt(scm_val v);
scm_val scm_expt(scm_val base, scm_val power);
scm_val scm_exp(scm_val v);
scm_val scm_log(scm_val v);
scm_val scm_log2(scm_val v, scm_val base);
scm_val scm_sin(scm_val v);
scm_val scm_cos(scm_val v);
scm_val scm_tan(scm_val v);
scm_val scm_asin(scm_val v);
scm_val scm_acos(scm_val v);
scm_val scm_atan(scm_val v);
scm_val scm_atan2(scm_val y, scm_val x);

// Rational operations
scm_val scm_numerator(scm_val v);
scm_val scm_denominator(scm_val v);

// Complex operations
scm_val scm_real_part(scm_val v);
scm_val scm_imag_part(scm_val v);
scm_val scm_make_rectangular(scm_val real, scm_val imag);
scm_val scm_make_polar(scm_val mag, scm_val angle);
scm_val scm_magnitude(scm_val v);
scm_val scm_angle(scm_val v);

// Exactness conversion
scm_val scm_exact_to_inexact(scm_val v);
scm_val scm_inexact_to_exact(scm_val v);

// Equality
scm_val scm_eq(scm_val a, scm_val b);
scm_val scm_eqv(scm_val a, scm_val b);

// Boolean operations
scm_val scm_not(scm_val v);

// List operations
scm_val scm_list_n(int argc, ...);
scm_val scm_length(scm_val lst);
scm_val scm_append(scm_val a, scm_val b);
scm_val scm_reverse(scm_val lst);

// String operations
scm_val scm_string_length(scm_val s);
scm_val scm_string_ref(scm_val s, scm_val k);
scm_val scm_string_set(scm_val s, scm_val k, scm_val c);
scm_val scm_string_eq(scm_val a, scm_val b);
scm_val scm_string_lt(scm_val a, scm_val b);
scm_val scm_string_gt(scm_val a, scm_val b);
scm_val scm_string_le(scm_val a, scm_val b);
scm_val scm_string_ge(scm_val a, scm_val b);
scm_val scm_string_ci_eq(scm_val a, scm_val b);
scm_val scm_string_ci_lt(scm_val a, scm_val b);
scm_val scm_string_ci_gt(scm_val a, scm_val b);
scm_val scm_string_ci_le(scm_val a, scm_val b);
scm_val scm_string_ci_ge(scm_val a, scm_val b);
scm_val scm_substring(scm_val s, scm_val start, scm_val end);
scm_val scm_string_append_n(int argc, ...);
scm_val scm_string_to_list(scm_val s);
scm_val scm_list_to_string(scm_val lst);
scm_val scm_string_copy(scm_val s);
scm_val scm_string_fill(scm_val s, scm_val c);
scm_val scm_prim_make_string(int argc, ...);
scm_val scm_string_n(int argc, ...);

// Character operations
scm_val scm_char_eq(scm_val a, scm_val b);
scm_val scm_char_lt(scm_val a, scm_val b);
scm_val scm_char_gt(scm_val a, scm_val b);
scm_val scm_char_le(scm_val a, scm_val b);
scm_val scm_char_ge(scm_val a, scm_val b);
scm_val scm_char_ci_eq(scm_val a, scm_val b);
scm_val scm_char_ci_lt(scm_val a, scm_val b);
scm_val scm_char_ci_gt(scm_val a, scm_val b);
scm_val scm_char_ci_le(scm_val a, scm_val b);
scm_val scm_char_ci_ge(scm_val a, scm_val b);
scm_val scm_char_alphabeticp(scm_val c);
scm_val scm_char_numericp(scm_val c);
scm_val scm_char_whitespacep(scm_val c);
scm_val scm_char_upper_casep(scm_val c);
scm_val scm_char_lower_casep(scm_val c);
scm_val scm_char_upcase(scm_val c);
scm_val scm_char_downcase(scm_val c);
scm_val scm_char_to_integer(scm_val c);
scm_val scm_integer_to_char(scm_val n);

// Vector operations
scm_val scm_vector_length(scm_val v);
scm_val scm_vector_ref(scm_val v, scm_val k);
scm_val scm_vector_set(scm_val v, scm_val k, scm_val val);
scm_val scm_vector_to_list(scm_val v);
scm_val scm_list_to_vector(scm_val lst);
scm_val scm_vector_copy(scm_val v);
scm_val scm_vector_fill(scm_val v, scm_val fill);
scm_val scm_prim_make_vector(int argc, ...);
scm_val scm_vector_n(int argc, ...);

// Deep equality
scm_val scm_equal(scm_val a, scm_val b);

// List search operations
scm_val scm_memq(scm_val obj, scm_val lst);
scm_val scm_memv(scm_val obj, scm_val lst);
scm_val scm_member(scm_val obj, scm_val lst);
scm_val scm_assq(scm_val obj, scm_val alist);
scm_val scm_assv(scm_val obj, scm_val alist);
scm_val scm_assoc(scm_val obj, scm_val alist);

// More list operations
scm_val scm_list_ref(scm_val lst, scm_val k);
scm_val scm_list_tail(scm_val lst, scm_val k);
scm_val scm_set_car_prim(scm_val pair, scm_val value);
scm_val scm_set_cdr_prim(scm_val pair, scm_val value);
scm_val scm_cadr(scm_val list);
scm_val scm_listp(scm_val v);

// Conversion
scm_val scm_number_to_string(scm_val n);
scm_val scm_number_from_text(const char *text,size_t size,int radix);
scm_val scm_string_to_number(scm_val s);
scm_val scm_symbol_to_string(scm_val sym);
scm_val scm_string_to_symbol(scm_val s);

// Bytevector operations
scm_val scm_bytevectorp(scm_val v);
scm_val scm_bytevector_length(scm_val bv);
scm_val scm_bytevector_u8_ref(scm_val bv, scm_val k);
scm_val scm_bytevector_u8_set(scm_val bv, scm_val k, scm_val byte);
scm_val scm_prim_make_bytevector(int argc, ...);
scm_val scm_bytevector_n(int argc, ...);
scm_val scm_bytevector_copy(scm_val bv);
scm_val scm_bytevector_append_n(int argc, ...);
scm_val scm_utf8_to_string(scm_val bv);
scm_val scm_string_to_utf8(scm_val s);

// I/O (basic)
scm_val scm_display(scm_val v);
scm_val scm_newline(void);
scm_val scm_write(scm_val v);
void scm_print(scm_val v);  // Internal, prints value

// Port predicates
scm_val scm_portp(scm_val v);
scm_val scm_input_portp(scm_val v);
scm_val scm_output_portp(scm_val v);
scm_val scm_textual_portp(scm_val v);
scm_val scm_binary_portp(scm_val v);
scm_val scm_input_port_openp(scm_val v);
scm_val scm_output_port_openp(scm_val v);
scm_val scm_eof_objectp(scm_val v);
scm_val scm_eof_object(void);

// Current ports
scm_val scm_current_input_port(void);
scm_val scm_current_output_port(void);
scm_val scm_current_error_port(void);

// Byte access shared by the datum reader and port primitives. -2 means I/O error.
int scm_port_get_byte(void *port);
int scm_port_unget_byte(void *port, int byte);
scm_val scm_read(int argc, ...);
scm_val scm_open_input_string(scm_val text);
scm_val scm_open_output_string(void);
scm_val scm_get_output_string(scm_val port);
scm_val scm_write_shared(int argc, ...);

const char *scm_file_path(scm_val filename);
scm_val scm_datum_text(scm_val datum, int shared);
// File ports
scm_val scm_open_input_file(scm_val filename);
scm_val scm_open_output_file(scm_val filename);
scm_val scm_close_port(scm_val port);
scm_val scm_close_input_port(scm_val port);
scm_val scm_close_output_port(scm_val port);

// Character I/O (variadic for optional port argument)
scm_val scm_read_char(int argc, ...);
scm_val scm_peek_char(int argc, ...);
scm_val scm_write_char(int argc, ...);
scm_val scm_char_readyp(int argc, ...);
scm_val scm_read_line(int argc, ...);
scm_val scm_write_string(int argc, ...);
scm_val scm_flush_output_port(int argc, ...);

// Port-specific display/write/newline
scm_val scm_display_port(int argc, ...);
scm_val scm_write_port(int argc, ...);
scm_val scm_newline_port(int argc, ...);

// Binary I/O
scm_val scm_read_u8(int argc, ...);
scm_val scm_peek_u8(int argc, ...);
scm_val scm_write_u8(int argc, ...);

// Error handling
void scm_error(const char *msg, scm_val irritant);

// Exception handling
void scm_push_exception_handler(scm_val handler);
scm_val scm_pop_exception_handler(void);
scm_val scm_raise(scm_val obj);
scm_val scm_raise_continuable(scm_val obj);
scm_val scm_error_object(int argc, ...);  // (error message obj ...)
scm_val scm_make_error_object(scm_val message, scm_val irritants);
scm_val scm_error_objectp(scm_val v);
scm_val scm_error_message(scm_val err);
scm_val scm_error_irritants(scm_val err);
scm_val scm_with_exception_handler(scm_val handler, scm_val thunk);

// Error type
typedef struct {
    scm_header_t header;
    scm_val message;    // String message
    scm_val irritants;  // List of irritants
    int kind;
} scm_error_object_t;

enum { SCM_FILE_ERROR = 1, SCM_READ_ERROR };
scm_val scm_io_error(int kind, const char *message, scm_val irritant);
#define SCM_TYPE_ERROR 14

// Dynamic-wind
scm_val scm_dynamic_wind(scm_val before, scm_val thunk, scm_val after);

// Higher-order functions
enum { SCM_APPLY_MAX_ARGS = 64 };
size_t scm_spread_arguments(size_t count, const scm_val *inputs, scm_val *out);
scm_val scm_compiled_apply(scm_val self, scm_val k, size_t argc, const scm_val *argv);
scm_val scm_compiled_call_with_values(scm_val self, scm_val k, size_t argc, const scm_val *argv);
scm_val scm_apply(int argc, ...);  // (apply proc arg1 ... args)
scm_val scm_map(int argc, ...);    // (map proc list1 ...)
scm_val scm_for_each(int argc, ...); // (for-each proc list1 ...)

#ifdef __cplusplus
}
#endif
#endif // PSCM_PRIMS_H
