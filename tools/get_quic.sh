#!/bin/sh
# Fetches OpenSSL 3.5.10 and ngtcp2 1.27.1 and builds what pkg/libp2p_ngtcp2 needs of them into its
# own folder .native, or into the folder that is given. Blood takes headers only from inside a
# package, so the libraries are there too, and LIBRARY_PATH stays as it is.
#
# The hashes are those that the projects published beside their releases:
# openssl-3.5.10.tar.gz.sha256, and checksums.txt of ngtcp2 v1.27.1.
set -eu
cd "$(dirname "$0")/.."
folder=${1:-pkg/libp2p_ngtcp2/.native}
openssl=openssl-3.5.10
openssl_hash=809c73022dfbda5dc7c6c6908cb838d59cbbace61c02f4e6b5cbf0b3c456ca03
ngtcp2=ngtcp2-1.27.1
ngtcp2_hash=dc5dce3e5ac1085af046f0d2f1fd8ef8a1e84d697fdad785893c334aba3ed9f8
jobs=${JOBS:-4}
CC=${CC:-clang}
export CC
if [ -e "$folder" ]; then
    echo "$folder is there already: remove it to fetch and build the libraries again" >&2
    exit 1
fi
mkdir -p "$folder"
folder=$(cd "$folder" && pwd)
# Nothing half done stays after a failure.
trap 'rm -rf "$folder"' EXIT
work=$(mktemp -d "$folder/work.XXXXXX")

fetch() { # URL FILE HASH
    curl -fsSL "$1" -o "$work/$2"
    if command -v sha256sum > /dev/null; then
        found=$(sha256sum "$work/$2")
    else
        found=$(shasum -a 256 "$work/$2")
    fi
    if [ "${found%% *}" != "$3" ]; then
        echo "$2 isn't the file that was tested: ${found%% *}" >&2
        exit 1
    fi
    tar xzf "$work/$2" -C "$work"
}
fetch "https://github.com/openssl/openssl/releases/download/$openssl/$openssl.tar.gz" $openssl.tar.gz $openssl_hash
fetch "https://github.com/ngtcp2/ngtcp2/releases/download/v1.27.1/$ngtcp2.tar.gz" $ngtcp2.tar.gz $ngtcp2_hash

# Only what TLS 1.3 needs. OpenSSL reads no settings from files, so that those of the system can't
# change what it does, and its own QUIC is left out, since ngtcp2 does that part. The folders that it
# would look into are part of the library, so they have names that no system has, and nothing says
# where or when it was built.
(
    cd "$work/$openssl"
    export SOURCE_DATE_EPOCH=${SOURCE_DATE_EPOCH:-0}
    ./config --prefix=/nowhere --libdir=lib --openssldir=/nowhere/ssl -fPIC -fstack-protector-strong \
        no-shared no-apps no-docs no-tests no-quic no-dtls no-ssl3 no-tls1 no-tls1_1 no-tls1_2 no-autoload-config \
        no-module no-dso no-engine no-legacy no-comp no-srp no-cms no-ts no-ct no-ui-console > configure.log
    make -j "$jobs" build_libs > build.log 2>&1 || { tail -n 30 build.log >&2; exit 1; }
    make install_dev DESTDIR="$work/made" > install.log 2>&1 || { tail -n 30 install.log >&2; exit 1; }
    mv "$work/made/nowhere/include" "$work/made/nowhere/lib" "$folder"
)
(
    cd "$work/$ngtcp2"
    CFLAGS="-O2 -fPIC -fstack-protector-strong" OPENSSL_CFLAGS="-I$folder/include" \
        OPENSSL_LIBS="-L$folder/lib -lssl -lcrypto -lpthread" PKG_CONFIG=true \
        ./configure --prefix="$folder" --enable-lib-only --disable-shared --with-openssl --disable-cryptotest \
        --without-libev --without-libnghttp3 --without-jemalloc \
        > configure.log 2>&1 || { tail -n 30 configure.log >&2; exit 1; }
    make -j "$jobs" > build.log 2>&1 || { tail -n 30 build.log >&2; exit 1; }
    make install > install.log 2>&1 || { tail -n 30 install.log >&2; exit 1; }
)
cp "$work/$openssl/LICENSE.txt" "$folder/LICENSE.openssl"
cp "$work/$ngtcp2/COPYING" "$folder/LICENSE.ngtcp2"
rm -rf "$work"
trap - EXIT
ls "$folder"/lib/*.a
