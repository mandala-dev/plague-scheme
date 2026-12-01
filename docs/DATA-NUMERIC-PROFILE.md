# Data and numeric profile

The embedded evaluator and Scheme-to-C compiler use the same numeric reader, printer and runtime procedures. This profile describes the implementation tested on 64-bit Windows with Clang. The coverage matrix tracks features that still depend on the execution mode. [Compatibility roadmap](R7RS-ROADMAP.md)

## Numbers

Exact integers support magnitudes through `2^2048 - 1`. Integers from `-2^62` through `2^62 - 1` use the immediate fixnum representation. Larger integers store their limbs in a VM-managed object. A reduced nonintegral rational stores a numerator in the fixnum range and a positive denominator through `2^2048 - 1`. This covers the exact value of every finite IEEE binary64 number. Arithmetic outside these bounds raises a diagnostic, and the optional `exact-closed` feature is omitted.

Source literals, port input and `string->number` share radix and exactness handling. Exact integers and ratios support binary, octal, decimal and hexadecimal. For example, `#x1a/4` reads as `13/2` and `#e1.25` as `5/4`. Reduction can use intermediate magnitudes of up to 4,128 bits before the result is checked against the profile. Rejected spellings yield `#f` from `string->number`.

Inexact reals use C `double`, with IEEE binary64 on the tested target. Decimal output uses enough significant digits to recover the stored value and preserves inexactness and signed zero. The decimal separator is independent of the host's numeric locale. The reader and printer support signed infinities and NaNs. Numerical equality treats the two signed zeros as equal, while `eqv?` distinguishes them and distinguishes exact from inexact numbers.

Rectangular complex numbers can have exact rational components. The evaluator preserves an inexact zero imaginary component, so (real? 2.5+0.0i) returns false under the interpretation recorded for [disputed erratum 24](../tests/conformance/errata.tsv). Polar input and transcendental functions generally produce inexact results. The reader accepts rectangular and polar syntax, including `1/2+3/4i` and `2@0`. [R7RS-small numbers and data types](https://standards.scheme.org/corrected-r7rs/r7rs-Z-H-8.html)

## Characters and collections

Characters cover Unicode scalar values from U+0000 through U+10FFFF, excluding surrogates. Strings store UTF-8. Scheme string indices count characters, and bytevector indices count bytes. Thus the bounds of `string->utf8` select characters, while the bounds of `utf8->string` select bytes and must delimit valid UTF-8. Replacing a character can change its byte width. Aliases still see the same string, with the same character length. String, vector and bytevector copies support overlapping source and destination ranges.

Character properties, case conversion and folding use pinned Unicode 16.0.0 tables. A character case operation returns one character. String case conversion can expand one character into several. Lowercasing honors the context of Greek final sigma, including intervening case-ignorable characters. Plain identifiers use the permitted Unicode categories from the corrected lexical grammar. Vertical bars and hexadecimal escapes can represent other scalar values, including U+0000. The tables ship with the runtime and can be regenerated with `python tools/generate_unicode.py UCD.zip`. [Unicode 16.0.0 data archive](https://www.unicode.org/Public/zipped/16.0.0/UCD.zip)

## Feature selection and execution modes

`(features)` and `cond-expand` share the identifiers `r7rs`, `plague-scheme`, `ratios`, `exact-complex` and `full-unicode`. The table adds `ieee-float` on targets with binary64 precision and exponent range, and `windows` or `posix` according to the build target. The evaluator supports generative record definitions and memoized promises, including tail forcing with `delay-force`. Compiled record and promise syntax are tracked under milestone 7. [Standard feature identifiers](https://standards.scheme.org/corrected-r7rs/r7rs-Z-H-11.html)

The evaluator qualification also covers the Appendix A export sets, restricted evaluation environments, ports and host process services. [Host services and clock defaults](EMBEDDING.md#evaluation-environments-and-host-services) and [qualification results](R7RS-ROADMAP.md#milestone-6-implementation).
