"""Run the pinned Chibi R7RS tests, one report section per fresh evaluator."""
from hashlib import sha256
from pathlib import Path
import re
import subprocess
import sys
import tempfile


ASSERTIONS = {
    "4.1": 27, "4.2": 74, "4.3": 26, "5": 15,
    "6.1": 25, "6.2": 223, "6.3": 18, "6.4": 65, "6.5": 17,
    "6.6": 79, "6.7": 130, "6.8": 43, "6.9": 39, "6.10": 34,
    "6.11": 30, "6.12": 4, "6.13": 378, "6.14": 13,
}


def main(driver):
    root = Path(__file__).with_name("chibi")
    harness = (root / "harness.scm").read_text(encoding="utf-8")
    suite = (root / "r7rs-tests.scm").read_text(encoding="utf-8")
    if sha256(suite.encode("utf-8")).hexdigest() != "1d712e27d81f7a04c2efefb004d786db512c4855bc6028100990501564810be5":
        raise ValueError("R7RS fixture differs from the pinned upstream source")
    groups = re.split(r'^\(test-begin "(\d+(?:\.\d+)?) [^"]+"\)', suite, flags=re.M)
    if groups[1::2] != list(ASSERTIONS):
        raise ValueError("unexpected upstream section inventory")
    failures = total = 0
    with tempfile.TemporaryDirectory(prefix="plague-chibi-") as work:
        for section, body in zip(groups[1::2], groups[2::2]):
            program = Path(work) / f"report-{section}.scm"
            program.write_text(harness + body + '\n(display "PASS ") (write passed) (newline)\n',
                               encoding="utf-8")
            result = subprocess.run([driver, "--steps", "5000000", program], cwd=work,
                                    capture_output=True, timeout=30)
            marker = re.fullmatch(rb"PASS (\d+)\s*", result.stdout)
            if result.returncode or not marker or int(marker[1]) != ASSERTIONS[section]:
                print(f"FAIL section {section}: {(result.stdout + result.stderr).decode('utf-8', 'replace')}")
                failures += 1
            else:
                count = int(marker[1])
                print(f"PASS section {section}: {count}")
                total += count
    print(f"{total} Chibi assertions passed")
    return bool(failures)


if __name__ == "__main__":
    sys.exit(main(str(Path(sys.argv[1]).resolve())))
