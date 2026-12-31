#!/bin/bash
# Stricter release requirements, separate from functional regressions.
# EXIT=1 is a real unmet requirement, never an expected-success result.
set -euo pipefail
ulimit -c 0
cd "$(dirname "$0")/../../../.."
w=$(mktemp -d); trap 'rm -rf "$w"' EXIT
flags=(-std=c++17 -O1 -Wall -Wextra -Werror -pthread -iquote core/native/src)
if [ "${UBSAN:-0}" = 1 ]; then flags+=(-fsanitize=undefined -fno-sanitize-recover=all); fi
nice -n 19 g++ "${flags[@]}" core/native/src/drive.cpp core/native/test/gang221/release_acceptance.cpp -o "$w/check"
nice -n 19 "$w/check"
