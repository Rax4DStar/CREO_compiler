#!/usr/bin/env bash
set -euo pipefail

if [[ $# -lt 6 || $# -gt 7 ]]; then
    echo "Usage: $0 <compiler> <source.creo> <work-dir> <nasm> <ld> <expected-exit> [expected-output]" >&2
    exit 2
fi

compiler="$1"
source_file="$2"
work_dir="$3"
nasm_executable="$4"
linker_executable="$5"
expected_exit="$6"
expected_output="${7-}"
if [[ "$#" -eq 7 ]]; then
    printf -v expected_output '%b' "$expected_output"
fi

rm -rf "$work_dir"
mkdir -p "$work_dir"

assembly_file="$work_dir/program.asm"
object_file="$work_dir/program.o"
executable_file="$work_dir/program"

"$compiler" "$source_file" "$assembly_file"
"$nasm_executable" -f elf64 "$assembly_file" -o "$object_file"
"$linker_executable" "$object_file" -o "$executable_file"

set +e
actual_output="$("$executable_file")"
actual_exit=$?
set -e

if [[ "$actual_exit" -ne "$expected_exit" ]]; then
    echo "Expected exit code $expected_exit, got $actual_exit" >&2
    exit 1
fi

if [[ "$#" -eq 7 && "$actual_output" != "$expected_output" ]]; then
    printf 'Expected output:\n%s\nActual output:\n%s\n' "$expected_output" "$actual_output" >&2
    exit 1
fi

echo "Native backend smoke test passed with exit code $actual_exit"
