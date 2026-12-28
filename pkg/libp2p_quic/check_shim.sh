#!/bin/sh
# Runs the tests of shim.c alone with sanitizers for addresses, leaks and undefined behavior.
# Needs clang or gcc, and what tools/get_quic.sh makes. The argument is a folder for the program.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
out=${1:?"a folder for the program is needed"}
mkdir -p "$out"
"${CC:-cc}" -std=c11 -O1 -g -Wall -Wextra -fno-omit-frame-pointer \
    -fsanitize=address,undefined -fno-sanitize-recover=all \
    -I"$here/.native/include" "$here/shim_tests.c" -o "$out/shim_tests" \
    -L"$here/.native/lib" -lngtcp2_crypto_ossl -lngtcp2 -lssl -lcrypto -pthread
UBSAN_OPTIONS=print_stacktrace=1 "$out/shim_tests"
