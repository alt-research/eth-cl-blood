#!/bin/sh
# Fetches libsecp256k1 v0.8.0 into .native/secp256k1, or into the folder that is given, and builds
# it with key agreement and recovery. Then build this repository with
#   export LIBRARY_PATH="$PWD/.native/blst:$PWD/.native/secp256k1"
#
# The settings are the defaults of the library's own CMakeLists.txt. The compiler is called
# directly, since the library is three files and needs nothing else.
set -eu
cd "$(dirname "$0")/.."
folder=${1:-.native/secp256k1}
commit=6e2c8bc4ecdc6e71dbe7a368f360d8d453ce435d
if [ -e "$folder" ]; then
    echo "$folder is there already: remove it to fetch and build the library again" >&2
    exit 1
fi
mkdir -p "$(dirname "$folder")"
git clone -q -c advice.detachedHead=false --depth 1 --branch v0.8.0 \
    https://github.com/bitcoin-core/secp256k1 "$folder"
cd "$folder"
if [ "$(git rev-parse HEAD)" != "$commit" ]; then
    echo "libsecp256k1 v0.8.0 isn't the commit that was tested: $(git rev-parse HEAD)" >&2
    exit 1
fi
settings="-DENABLE_MODULE_ECDH=1 -DENABLE_MODULE_RECOVERY=1 -DECMULT_WINDOW_SIZE=15 -DCOMB_BLOCKS=43 -DCOMB_TEETH=6"
case "$(uname -m)" in
    x86_64 | amd64) settings="$settings -DUSE_ASM_X86_64=1" ;;
esac
for part in secp256k1 precomputed_ecmult precomputed_ecmult_gen; do
    # shellcheck disable=SC2086
    ${CC:-clang} -std=c90 -O2 -fPIC -fvisibility=hidden $settings -Iinclude -Isrc -c "src/$part.c" -o "$part.o"
done
ar rcs libsecp256k1.a secp256k1.o precomputed_ecmult.o precomputed_ecmult_gen.o
ls libsecp256k1.a
