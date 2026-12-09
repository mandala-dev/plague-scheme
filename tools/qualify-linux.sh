#!/usr/bin/env bash
set -euo pipefail

configuration=${1:-Debug}
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
build=${2:-"$root/build/linux-$configuration"}
configure=(-DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++)
tests=()
coverage=()
case "$configuration" in
    Debug|Release)
        coverage+=(--require-compiler-pass linux)
        configure+=("-DCMAKE_BUILD_TYPE=$configuration")
        ;;
    Sanitized)
        sanitizer_flags='-fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer'
        configure+=(-DCMAKE_BUILD_TYPE=RelWithDebInfo
            "-DCMAKE_C_FLAGS=$sanitizer_flags" "-DCMAKE_CXX_FLAGS=$sanitizer_flags")
        tests+=(-R '^(evaluator_|compiler_(regressions|collection|repl)$)')
        ;;
    *)
        echo 'Usage: qualify-linux.sh [Debug|Release|Sanitized] [build-directory]' >&2
        exit 2
        ;;
esac

cmake -S "$root" -B "$build" -G Ninja -DBUILD_TESTING=ON "${configure[@]}"
cmake --build "$build" --parallel "${JOBS:-2}"
ctest --test-dir "$build" --output-on-failure --output-junit "$(realpath "$build")/results.xml" \
    -j "${JOBS:-2}" "${tests[@]}"
python3 "$root/tests/conformance/coverage.py" --ctest-junit "$build/results.xml" \
    --require-pass "${coverage[@]}" --output "$build/coverage.tsv"
