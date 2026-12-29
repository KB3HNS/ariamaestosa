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

# Libraries may print messages while a test runs, so the result of a test is not always on
# the line that has its name. A test without a result counts as not passed.
summary="$(awk '
    function finish() { if (name != "") { print "error: did not pass: " name; name = "" } }
    match($0, /Running test case [^ ]+\.\.\./) {
        finish()
        name = substr($0, RSTART + 18, RLENGTH - 21)
        started++
    }
    name != "" && /, skipped\)/ { skipped++ }
    name != "" && /FAILED :/    { finish() }
    name != "" && /passed$/     { passed++; name = "" }
    END {
        finish()
        printf "%d of %d tests passed (%d of them skipped)\n", passed, started, skipped
        exit !(started > 0 && passed == started)
    }' "$log")"
all_passed=$?
echo "$summary"

if [ "$status" -ne 0 ]; then
    echo "error: Aria exited with status $status, the last test above probably crashed" >&2
    exit 1
fi
if [ "$all_passed" -ne 0 ]; then
    echo "error: some tests did not pass, or no tests were run" >&2
    exit 1
fi
