#!/usr/bin/env bash
# Builds and runs the host unit tests: the firmware sources listed below are
# compiled unchanged with the host gcc against the fake ESP-IDF headers in
# fakes/include. No ESP-IDF install is needed.
#
#   test/host/run_tests.sh             run all tests
#   OB_TEST_VERBOSE=1 ...              list every passing test
#   OB_TEST_LOG=1 ...                  print the firmware's ESP_LOGx output
#   CC=clang test/host/run_tests.sh    use another compiler
set -euo pipefail

HERE="$(cd "$(dirname "$0")" && pwd)"
MAIN="$HERE/../../main"
OUT="$HERE/build"
CC="${CC:-gcc}"

FIRMWARE_SRCS=(
    ibus/ibus_driver.c
    ibus/ibus_protocol.c
    ibus/ibus_debug.c
    ibus/ibus_sniff.c
    ui/ui_scroll.c
    ui/ui_mir.c
    emulator/cdc.c
    power/power_manager.c
)

TEST_SRCS=(
    "$HERE/test_main.c"
    "$HERE/fakes/fake_idf.c"
    "$HERE/fakes/fake_config.c"
    "$HERE"/test_*.c
)

INCLUDES=(-I"$HERE" -I"$HERE/fakes" -I"$HERE/fakes/include")
for dir in . app board common ibus bt audio ui emulator comfort cli power; do
    INCLUDES+=(-I"$MAIN/$dir")
done

SRCS=()
for src in "${FIRMWARE_SRCS[@]}"; do SRCS+=("$MAIN/$src"); done
# test_main.c is matched by test_*.c as well; keep one copy.
for src in "${TEST_SRCS[@]}"; do
    case " ${SRCS[*]} " in *" $src "*) ;; *) SRCS+=("$src") ;; esac
done

mkdir -p "$OUT"
"$CC" -std=gnu11 -g -O0 -Wall -Wextra -Wno-unused-parameter \
    "${INCLUDES[@]}" "${SRCS[@]}" -o "$OUT/host_tests" -lm
"$OUT/host_tests"
