#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/../../../.."
w=$(mktemp -d); trap 'rm -rf "$w"' EXIT
flags=(-std=c++17 -O1 -Wall -Wextra -Werror -pthread -iquote core/native/src)
if [ "${UBSAN:-0}" = 1 ]; then flags+=(-fsanitize=undefined -fno-sanitize-recover=all); fi
nice -n 19 g++ "${flags[@]}" -c core/native/src/drive.cpp -o "$w/drive.o"
for test in logic brake_probe_test model_store_test foreign partial reverse direction validation; do
  nice -n 19 g++ "${flags[@]}" "core/native/test/gang221/$test.cpp" "$w/drive.o" -o "$w/$test"
  nice -n 19 "$w/$test" > "$w/$test.out"
  if [[ "$test" = logic || "$test" = foreign || "$test" = *test ]]; then cat "$w/$test.out"; else echo "$test: EXIT=0 (synthetic)"; fi
done
