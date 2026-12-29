#!/bin/sh
# Fetches blst v0.3.17 into .native/blst and builds it. Then build this repository
# as README.md says.
set -eu
cd "$(dirname "$0")/.."
commit=54e6e55674722fc2797ebb4bbb71b26d881eb4b8
rm -rf .native/blst
mkdir -p .native
git clone -q -c advice.detachedHead=false --depth 1 --branch v0.3.17 https://github.com/supranational/blst .native/blst
cd .native/blst
if [ "$(git rev-parse HEAD)" != "$commit" ]; then
    echo "blst v0.3.17 isn't the commit that was tested: $(git rev-parse HEAD)" >&2
    exit 1
fi
# With this word it asks the processor on which it runs what that can do. Without it, it takes the
# one on which it is built for that, and the program stops on another one that can do less.
./build.sh -O2 -D__BLST_PORTABLE__ > /dev/null
ls libblst.a
