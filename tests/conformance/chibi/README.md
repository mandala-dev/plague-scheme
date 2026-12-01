# Chibi R7RS evaluator tests

The fixture comes from Chibi-Scheme revision `84def8060785de272ad7dbd31b03c7aad959869b`. The BSD license and attribution accompany the source. Tests run offline. [Upstream fixture](https://github.com/ashinn/chibi-scheme/blob/84def8060785de272ad7dbd31b03c7aad959869b/tests/r7rs-tests.scm) · [License](COPYING)

Run `python tests/conformance/run_chibi.py build/bin/pscm-eval.exe` from the repository root. The driver starts a fresh process for each of the 18 report sections so that sources fit the evaluator's 64 KiB input limit. It checks the exit status and the number of completed assertions. A failure reports the section, expression and observed result.

The local harness supplies Chibi's test forms. Exact results use Scheme equality. Approximate arithmetic examples allow a relative tolerance of 10⁻⁷ with an absolute floor of 10⁻⁷. The dedicated reader and printer tests check exactness and binary64 round trips separately.

The fixture matches the upstream file byte for byte with LF line endings. The driver verifies its SHA-256 after newline normalization before selecting section bodies. All 1,240 assertions retain their original expected values and input sizes. They include exact integer square roots and remainders, comparisons around `2^1000`, large rational denominators, and the upstream lists of accepted binary64 output spellings.

The standalone corpus also runs against a separate Windows Chibi executable. Its results are reported in the [Windows qualification report](../../../docs/R7RS-WINDOWS.md). [Numeric profile](../../../docs/DATA-NUMERIC-PROFILE.md)
