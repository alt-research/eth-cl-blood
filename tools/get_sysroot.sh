#!/bin/sh
# Fetches the C library of Debian 10 (glibc 2.28) as files to compile and link against, into
# .native/sysroot or into the folder that is given. A program that is built with it runs on every
# Linux with glibc 2.28 or newer, whatever the system has on which it was built. Nothing of it is
# installed, and nothing in it is run. tools/release.sh uses it. Other builds don't need it.
#
# The hashes are those of Debian's own list of packages for its release 10.13.
set -eu
cd "$(dirname "$0")/.."
folder=${1:-.native/sysroot}
from=https://archive.debian.org/debian/pool/main
if [ -e "$folder" ]; then
    echo "$folder is there already: remove it to fetch it again" >&2
    exit 1
fi
mkdir -p "$folder"
folder=$(cd "$folder" && pwd)
trap 'rm -rf "$folder"' EXIT
work=$(mktemp -d "$folder/work.XXXXXX")
while read -r path hash; do
    file=$work/${path##*/}
    curl -fsSL "$from/$path" -o "$file"
    found=$(sha256sum "$file")
    if [ "${found%% *}" != "$hash" ]; then
        echo "${path##*/} isn't the file that was tested: ${found%% *}" >&2
        exit 1
    fi
    # A package of Debian is an archive of ar with three files in it. The third has the content.
    (cd "$work" && ar x "$file" data.tar.xz && tar xJf data.tar.xz -C "$folder" && rm data.tar.xz)
done <<'LIST'
g/glibc/libc6_2.28-10+deb10u1_amd64.deb 0ee0f0bfcd7b59ffda1dbc76ef58fa79512913204f2a336206467bfbf45bc69f
g/glibc/libc6-dev_2.28-10+deb10u1_amd64.deb 76b8413920d91a9a4289f99839933d0d30095e0ec12b05bb4f1a7f27e5ef4a55
l/linux/linux-libc-dev_4.19.249-2_amd64.deb c512f30f5abe413464b79ed23b54958df8cc104446c3ae93d83d28e23728a571
g/gcc-8/libgcc-8-dev_8.3.0-6_amd64.deb a52d5216858c7185bc245e52ad95a6ad515d087bc25e8556df06c5626b41a837
g/gcc-8/libgcc1_8.3.0-6_amd64.deb b1bb7611f3372732889d502cb1d09fe572b5fbb5288a4a8b1ed0363fecc3555a
LIST
# Some links lead to /lib of the system on which this runs. Here they lead into the folder.
find "$folder" -type l | while read -r link; do
    target=$(readlink "$link")
    case $target in
        /*) ln -sf "$folder$target" "$link" ;;
    esac
done
rm -rf "$work"
trap - EXIT
ls "$folder/lib/x86_64-linux-gnu/libc.so.6"
