"""Validate report-to-test links and optionally join them to a CTest JUnit run."""
import argparse
from collections import Counter
import csv
import hashlib
from pathlib import Path
import re
import xml.etree.ElementTree as ET

from run import cases, ROOT
from run_bindings import rows
from run_chibi import ASSERTIONS


def indexed(records, column):
    result = {r[column]: r for r in records}
    if len(result) != len(records):
        raise ValueError(f"duplicate {column}")
    return result


def require(condition, message):
    if not condition:
        raise ValueError(message)


def inventory():
    portable = dict(cases())
    compiled = indexed(rows("compiler-baseline.tsv"), "case")
    embedded = indexed(rows("evaluator-baseline.tsv"), "case")
    require(portable.keys() == compiled.keys() == embedded.keys(), "stale portable baseline")
    require(all(r["status"] == "PASS" for r in embedded.values()), "unresolved evaluator baseline")
    cmake = (ROOT / "CMakeLists.txt").read_text()
    gates = {f"host:{name}": name for name in re.findall(r"add_test\(NAME (evaluator_\w+)", cmake)}
    gates.update({name: "evaluator_regressions" for name in portable})
    gates.update({f"chibi:{key}": "evaluator_chibi" for key in ASSERTIONS})
    gates.update({f"stress:{key}": "evaluator_generated" for key in ("arithmetic", "datums")})
    matrix = []
    behaviors = indexed(rows("binding-behavior.tsv"), "identifier")
    exports = rows("exports.tsv")
    require({r["identifier"] for r in exports} == behaviors.keys(), "binding probe inventory")
    for row in exports:
        library, name = row["library"], row["identifier"]
        probe = behaviors[name]
        key = f"binding:{library}:{name}"
        require(key not in gates and "OP" in probe["predicate"], key)
        gates[key] = "evaluator_bindings"
        matrix.append(("binding", key, probe["section"], library, "behavior",
                       probe["predicate"], key))
    require(len(exports) == 557 and len({r["library"] for r in exports}) == 16, "Appendix A inventory")
    grammar = rows("grammar.tsv")
    indexed(grammar, "production")
    require(Counter(r["section"] for r in grammar) == {
        f"7.1.{i}": n for i, n in enumerate((57, 9, 33, 9, 10, 10, 9), 1)
    }, "grammar production inventory")
    for r in grammar:
        matrix.append(("grammar", r["production"], r["section"], "", "syntax",
                       r["production"], r["evidence"]))
    signatures = rows("signatures.tsv")
    indexed(signatures, "signature")
    require(len(signatures) == 342, "chapter 6 procedure headings")
    for r in signatures:
        matrix.append(("signature", r["signature"], r["section"], r["library"], "behavior",
                       r["signature"], r["evidence"]))
    errata = rows("errata.tsv")
    require([int(r["number"]) for r in errata] == list(range(1, 34)), "errata inventory")
    semantics = rows("semantics.tsv")
    indexed(semantics, "observation")
    for kind, records in (("semantic", semantics), ("erratum", errata)):
        for r in records:
            matrix.append((kind, r.get("number", r["observation"]), r["section"], "",
                           r["oracle"], r["observation"], r["evidence"]))
    sections = {r["section"] for r in rows("sections.tsv")}
    leaves = {s for s in sections if not any(t.startswith(s + ".") for t in sections)}
    missing = leaves - {r["section"] for r in grammar + semantics}
    require(not missing, f"unmapped report sections {sorted(missing)}")
    for line in (ROOT / "tests/conformance/cases.txt").read_text(encoding="utf-8-sig").splitlines():
        if not line.strip() or line.startswith("#"):
            continue
        name, imports, predicate = (field.strip() for field in line.split("|", 2))
        links = [r for r in matrix if r[0] in ("semantic", "grammar", "erratum")
                 and name in r[-1].split()]
        require(links, f"unmapped portable case {name}")
        sections = " ".join(dict.fromkeys(r[2] for r in links))
        oracles = " ".join(dict.fromkeys(r[4] for r in links))
        matrix.append(("portable", name, sections, " ".join(["base", *imports.split()]), oracles,
                       predicate, name))
    for kind, key, section, lib, oracle, observation, evidence in matrix:
        if evidence == "-":
            require(oracle in ("editorial", "withdrawn"), key)
        else:
            require(bool(evidence) and all(t in gates for t in evidence.split()),
                    f"{kind} {key}: unknown evidence {set(evidence.split()) - gates.keys()}")
    return matrix, gates, compiled


def compiler_evidence(matrix):
    items = {(kind, key) for kind, key, *_ in matrix}
    cmake = (ROOT / "CMakeLists.txt").read_text()
    gates = set(re.findall(r"add_(?:compiled_suite|conformance_gate)\((compiler_\w+)", cmake))
    evidence = {}
    for row in rows("compiler-evidence.tsv"):
        key = (row["kind"], row["id"])
        tests = row["gates"].split()
        require(key in items and key not in evidence, f"unknown or duplicate compiler row {key}")
        require(bool(tests) and set(tests) <= gates, f"unknown compiler gate for {key}")
        evidence[key] = tests
    return evidence


# These contracts belong to the REPL driver and the configurable C host API.
# Generated main runs once and owns its VM with process-default services.
HOST_ONLY = {
    "A persistent REPL continues after incomplete or erroneous submissions and prints multiple values",
    "Host command line, environment, file and clock operations deliver per-VM values",
}


def compiler_status(tokens, gates, actual, compiled):
    equivalents = {
        "evaluator_bindings": "compiler_bindings",
        "evaluator_generated": "compiler_generated",
        "evaluator_chibi": "compiler_chibi",
        "evaluator_optional_arguments": "compiler_optional_arguments",
    }
    results = set()
    for token in tokens:
        if token in compiled:
            gate = "compiler_regressions" if compiled[token]["status"] == "PASS" else None
        else:
            gate = equivalents.get(gates[token])
        results.add(actual.get(gate, "unmeasured"))
    return ",".join(sorted(results))


def fingerprint():
    digest = hashlib.sha256()
    files = [ROOT / f for f in ("CMakeLists.txt", "build.ninja", "tools/generate_unicode.py",
                                "tools/qualify-windows.ps1", ".github/workflows/windows-evaluator.yml",
                                "tools/qualify-linux.sh", ".github/workflows/linux-evaluator.yml")]
    for folder in ("src", "tests"):
        files.extend(p for p in (ROOT / folder).rglob("*")
                     if p.is_file() and "__pycache__" not in p.parts)
    for path in sorted(files, key=lambda p: p.relative_to(ROOT).as_posix()):
        digest.update(path.relative_to(ROOT).as_posix().encode() + b"\0")
        digest.update(hashlib.sha256(path.read_bytes().replace(b"\r\n", b"\n")).digest())
    return digest.hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--ctest-junit", type=Path)
    parser.add_argument("--output", type=Path)
    parser.add_argument("--require-pass", action="store_true",
                        help="fail if any evaluator gate is missing, skipped or failed")
    parser.add_argument("--require-compiler-pass", choices=("linux", "windows"),
                        help="require all applicable compiler rows and platform regression gates")
    args = parser.parse_args()
    if args.require_compiler_pass and not args.ctest_junit:
        parser.error("--require-compiler-pass needs --ctest-junit")
    matrix, gates, compiled = inventory()
    overrides = compiler_evidence(matrix)
    actual = {}
    if args.ctest_junit:
        for test in ET.parse(args.ctest_junit).iter("testcase"):
            status = test.get("status", "run")
            passed = status == "run" and not any(test.find(k) is not None
                                                  for k in ("skipped", "failure", "error"))
            actual[test.attrib["name"]] = "PASS" if passed else status if status != "run" else "FAIL"
    if args.require_pass:
        missing = {gate for gate in gates.values() if actual.get(gate) != "PASS"}
        require(not missing, f"unqualified evaluator gates {sorted(missing)}")
    require(HOST_ONLY <= {key for kind, key, _, _, oracle, *_ in matrix
                          if kind == "semantic" and oracle == "host"}, "stale host-only inventory")
    records = []
    failures = []
    for kind, key, section, lib, oracle, obs, evidence in matrix:
        status = "n/a"
        if evidence != "-":
            results = {actual.get(gates[t], "unmeasured") for t in evidence.split()}
            status = ",".join(sorted(results))
        baseline = compiled[key]["status"] if kind == "portable" else "unmeasured"
        tests = overrides.get((kind, key))
        applicable = evidence != "-" and not (kind == "semantic" and key in HOST_ONLY)
        measured = "n/a"
        if applicable:
            if tests:
                measured = ",".join(sorted({actual.get(test, "unmeasured") for test in tests}))
            else:
                measured = compiler_status(evidence.split(), gates, actual, compiled)
            if measured != "PASS":
                failures.append(f"{kind} {key} ({measured})")
        records.append((kind, key, section, lib, oracle, obs, evidence, status, baseline, measured,
                        " ".join(tests or ())))
    if args.require_compiler_pass:
        if args.require_compiler_pass == "linux" and actual.get("compiler_regressions_gcc") != "PASS":
            failures.append("compiler_regressions_gcc")
        require(not failures, f"unqualified compiler rows or gates: {', '.join(failures)}")
    if args.output:
        with args.output.open("w", encoding="utf-8", newline="") as stream:
            writer = csv.writer(stream, delimiter="\t", lineterminator="\n", quoting=csv.QUOTE_MINIMAL)
            writer.writerow(("kind", "id", "section", "library", "oracle", "observation",
                             "evidence", "evaluator", "compiler_baseline", "compiler", "compiler_gates"))
            writer.writerows(records)
    print(", ".join(f"{n} {k}" for k, n in Counter(r[0] for r in matrix).items()))
    print("Source and test SHA-256", fingerprint())


if __name__ == "__main__":
    main()
