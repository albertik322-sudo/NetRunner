#!/usr/bin/env bash
# Native Linux, or the simulation tests alone with NETTRACER_GUI=OFF.
set -euo pipefail
cd "$(dirname "$0")"
gui="${NETTRACER_GUI:-ON}"
build="${BUILD_DIR:-out/linux}"
tests="${BUILD_TESTING:-ON}"
jobs="${JOBS:-3}"
cmake -S . -B "$build" -G Ninja -DCMAKE_BUILD_TYPE="${BUILD_TYPE:-Release}" \
  -DNETTRACER_GUI="$gui" -DBUILD_TESTING="$tests" "$@"
cmake --build "$build" --parallel "$jobs"
if [[ $tests == ON ]]; then
    ctest --test-dir "$build" --output-on-failure
    if [[ $gui == ON && ${TEST_UI:-0} == 1 ]]; then
        bash tools/test-linux-ui.sh "$build/nettracer"
    fi
fi
if [[ $gui == ON ]]; then printf 'Готово   %s/nettracer\n' "$build"; fi
