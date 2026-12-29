#!/usr/bin/env bash
# Runs all the unit tests of a debug build, and fails if any of them did not pass.
# "Aria --utest" exits with 0 even when tests fail, so the output has to be checked.
#
# Usage: .github/run-utests.sh [path to Aria]

set -uo pipefail

aria="${1:-./Aria}"
if [ ! -x "$aria" ]; then
    echo "error: $aria does not exist, build it first" >&2
    exit 1
fi

log="$(mktemp)"
trap 'rm -f "$log"' EXIT

echo 0 | "$aria" --utest 2>&1 | sed $'s/\x1b\\[[0-9;]*m//g' | tee "$log"
status=${PIPESTATUS[1]}

started=$(grep -cE '^(> )?Running test case' "$log")
passed=$(grep -cE '^(> )?Running test case.*passed$' "$log")
echo "$passed of $started tests passed"

if [ "$status" -ne 0 ]; then
    echo "error: Aria exited with status $status, the last test above probably crashed" >&2
    exit 1
fi
if [ "$started" -eq 0 ]; then
    echo "error: no tests were run" >&2
    exit 1
fi
if [ "$passed" -ne "$started" ] || grep -q 'FAILED' "$log"; then
    echo "error: some tests did not pass" >&2
    exit 1
fi
