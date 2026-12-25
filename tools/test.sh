#!/bin/bash
# The mod's tests, with the sanitizers (about a minute). tools/test.sh <words>: only the tests with that in their name
set -euo pipefail
. "$(dirname "$0")/env.sh"; cd "$root"
only=(); [ $# -gt 0 ] && only=(--test-name-pattern="$*")
TG_ASAN=1 npx tsx --test ${only[@]+"${only[@]}"} "$here"/test/*.test.ts
