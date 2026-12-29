#!/bin/bash
# Builds and packs both programs for a release:
#
#     tools/release.sh FOLDER
#
# It writes eth-cl-blood-vVERSION-x86_64-linux.tar.gz and SHA256SUMS to FOLDER. It takes the files of the
# commit that is checked out, and stops if something here isn't committed. The libraries in C are
# fetched and built anew. With the same compilers, the same commit gives the same archive.
# docs/RELEASES.md has the steps and says what is needed.
set -euo pipefail
LC_ALL=C
export LC_ALL
[ $# = 1 ] || { echo "usage: tools/release.sh FOLDER" >&2; exit 2; }
mkdir -p "$1"
out=$(realpath "$1")
cd "$(dirname "$0")/.."

if [ -n "$(git status --porcelain)" ]; then
    echo "there are changes that aren't committed" >&2
    exit 1
fi
version=$(sed -n 's/^pub const NUMBER: str = "\(.*\)"$/\1/p' pkg/about/about.blood)
commit=$(git rev-parse HEAD)
when=$(git log -1 --format=%ct)
if [ "$(git describe --exact-match --tags --match "v$version" 2> /dev/null || true)" != "v$version" ]; then
    echo "note: this commit doesn't have the tag v$version, so this is only a trial" >&2
fi
if [ "$(blood --version | grep -oE '[0-9]+\.[0-9]+\.[0-9]+' | head -n 1)" != 0.0.25 ]; then
    echo "it needs Blood 0.0.25, and this is $(blood --version | head -n 1)" >&2
    exit 1
fi
toolchain=$(dirname "$(realpath "$(command -v blood)")")
name=eth-cl-blood-v$version-x86_64-linux
work=$(mktemp -d "$out/work.XXXXXX")
trap 'rm -rf "$work"' EXIT
tree=$work/tree
mkdir -p "$tree" "$work/bin" "$work/$name/licenses"
git archive "$commit" | tar xf - -C "$tree"
cd "$tree"

# All that is C is compiled and linked against an old C library, so that the programs run on older
# systems too. The name of this folder doesn't get into the programs.
tools/get_sysroot.sh
sysroot=$tree/.native/sysroot
cat > "$work/bin/clang" <<WRAPPER
#!/bin/sh
exec "$(command -v clang)" --sysroot="$sysroot" --gcc-toolchain="$sysroot/usr" -ffile-prefix-map="$tree/"= "\$@"
WRAPPER
chmod 755 "$work/bin/clang"
PATH=$work/bin:$PATH
export PATH CC=clang
tools/get_blst.sh
tools/get_ckzg.sh
tools/get_secp256k1.sh
tools/get_quic.sh

# Whatever is set outside for Blood doesn't count.
for setting in $(env | sed -n 's/^\(BLOOD_[A-Z0-9_]*\)=.*/\1/p'); do unset "$setting"; done
# The second one leaves out a packed form of addresses that older systems can't read.
export BLOOD_CC=$work/bin/clang BLOOD_NO_RELR=1 BLOOD_OBJ_CACHE=0
export LIBRARY_PATH=$tree/.native/ckzg:$tree/.native/blst:$tree/.native/secp256k1
for program in beacon validator; do
    blood build "$program.main" --release -o "$work/$name/$program"
    built=$work/$name/$program
    said=$("$built" --version)
    if [ "$said" != "eth-cl-blood/v$version/x86_64-linux" ]; then
        echo "$program says that it is $said" >&2
        exit 1
    fi
    if grep -aqF -e "$work" -e "$HOME/" "$built"; then
        echo "$program names a folder of this machine" >&2
        exit 1
    fi
    needs=$(objdump -T "$built" | grep -oE 'GLIBC_[0-9.]+' | sort -Vu | tail -n 1)
    if [ "$(printf '%s\nGLIBC_2.28\n' "$needs" | sort -V | tail -n 1)" != GLIBC_2.28 ]; then
        echo "$program needs $needs" >&2
        exit 1
    fi
done
install -m 644 LICENSE THIRD_PARTY.md "$work/$name"
sed "s/@VERSION@/$version/g; s/@COMMIT@/$commit/g" tools/release.md > "$work/$name/README.md"

# The licenses of what is compiled into the programs. THIRD_PARTY.md says what each is for.
licenses=$work/$name/licenses
install -m 644 .native/blst/LICENSE "$licenses/blst"
install -m 644 .native/ckzg/LICENSE "$licenses/c-kzg-4844"
install -m 644 .native/secp256k1/COPYING "$licenses/libsecp256k1"
install -m 644 pkg/libp2p_ngtcp2/.native/LICENSE.ngtcp2 "$licenses/ngtcp2"
install -m 644 pkg/libp2p_ngtcp2/.native/LICENSE.openssl "$licenses/openssl"
install -m 644 pkg/keystore/LICENSE-UNICODE "$licenses/unicode"
install -m 644 "$toolchain/LICENSE" "$licenses/blood"
install -m 644 "$toolchain/THIRD-PARTY-NOTICES.md" "$licenses/blood-third-party"
install -m 644 "$toolchain/UNICODE-LICENSE.txt" "$licenses/blood-unicode"

cd "$out"
chmod -R u=rwX,go=rX "$work/$name"
tar -C "$work" --sort=name --owner=0 --group=0 --numeric-owner --format=gnu \
    --mtime="@$when" -cf - "$name" | gzip -9n > "$name.tar.gz"
sha256sum "$name.tar.gz" > SHA256SUMS
cat SHA256SUMS
