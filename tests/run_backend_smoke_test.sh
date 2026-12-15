#!/usr/bin/env bash
set -euo pipefail

if [[ $# -lt 5 || $# -gt 6 ]]; then
    echo "Usage: $0 <compiler> <source.creo> <work-dir> <linker> <expected-exit> [expected-output]" >&2
    exit 2
fi

compiler="$1"
source_file="$2"
work_dir="$3"
linker_executable="$4"
expected_exit="$5"
expected_output="${6-}"
if [[ "$#" -eq 6 ]]; then
    printf -v expected_output '%b' "$expected_output"
fi

rm -rf "$work_dir"
mkdir -p "$work_dir"

object_file="$work_dir/program.o"
executable_file="$work_dir/program"

"$compiler" "$source_file" "$object_file"
"$linker_executable" "$object_file" -o "$executable_file"

set +e
actual_output="$("$executable_file")"
actual_exit=$?
set -e

if [[ "$actual_exit" -ne "$expected_exit" ]]; then
    echo "Expected exit code $expected_exit, got $actual_exit" >&2
    exit 1
fi

if [[ "$#" -eq 6 && "$actual_output" != "$expected_output" ]]; then
    printf 'Expected output:\n%s\nActual output:\n%s\n' "$expected_output" "$actual_output" >&2
    exit 1
fi

echo "Native backend smoke test passed with exit code $actual_exit"
