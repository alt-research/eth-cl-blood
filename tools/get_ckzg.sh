#!/bin/sh
# Fetches c-kzg-4844 v2.1.8 into .native/ckzg and builds it with the blst that tools/get_blst.sh has
# put into .native/blst. Then build this repository with
#   export LIBRARY_PATH="$PWD/.native/ckzg:$PWD/.native/blst"
set -eu
cd "$(dirname "$0")/.."
commit=e125905e5e01186e6ccb7a0ced4845bf7eddbcfe
if [ ! -f .native/blst/libblst.a ]; then
    echo "run tools/get_blst.sh first" >&2
    exit 1
fi
rm -rf .native/ckzg
# Only its source: the tests take 90 MB.
git clone -q --depth 1 --branch v2.1.8 --filter=blob:none --sparse -c advice.detachedHead=false \
    https://github.com/ethereum/c-kzg-4844 .native/ckzg
cd .native/ckzg
if [ "$(git rev-parse HEAD)" != "$commit" ]; then
    echo "c-kzg-4844 v2.1.8 isn't the commit that was tested: $(git rev-parse HEAD)" >&2
    exit 1
fi
git sparse-checkout set src

# What pkg/kzg/ckzg.blood takes for granted. This doesn't compile if one of these is different.
cat > layout.c <<'EOF'
#include "ckzg.h"
#include <stddef.h>
_Static_assert(sizeof(KZGSettings) == 80 && _Alignof(KZGSettings) == 8, "KZGSettings");
_Static_assert(offsetof(KZGSettings, scratch_size) == 72, "KZGSettings");
_Static_assert(sizeof(g1_t) == 144 && _Alignof(g1_t) == 8, "g1_t");
_Static_assert(sizeof(fr_t) == 32 && _Alignof(fr_t) == 8, "fr_t");
_Static_assert(sizeof(Blob) == 131072 && sizeof(Cell) == 2048, "Blob, Cell");
_Static_assert(sizeof(Bytes32) == 32 && sizeof(Bytes48) == 48, "Bytes32, Bytes48");
_Static_assert(CELLS_PER_EXT_BLOB == 128, "CELLS_PER_EXT_BLOB");
_Static_assert(sizeof(C_KZG_RET) == 4 && C_KZG_OK == 0 && C_KZG_BADARGS == 1, "C_KZG_RET");
_Static_assert(sizeof(bool) == 1 && sizeof(size_t) == 8, "bool, size_t");
EOF
"${CC:-cc}" -fsyntax-only -Isrc -I../blst/bindings layout.c

"${CC:-cc}" -O2 -fPIC -Isrc -I../blst/bindings -c src/ckzg.c -o ckzg.o
rm -f libckzg.a
ar rcs libckzg.a ckzg.o
ls libckzg.a
