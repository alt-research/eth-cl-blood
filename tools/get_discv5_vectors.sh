#!/bin/sh
# Fetches the page with the published test vectors of discovery v5.1 into .native/discv5. It has
# no license, so it isn't in this repository.
set -eu
cd "$(dirname "$0")/.."
commit=42ceb27d730e562009d3a18dd0737e334623f356
page=discv5-wire-test-vectors.md
rm -rf .native/discv5
git init -q .native/discv5
cd .native/discv5
# A commit's name is the hash of all that is in it, so this can't bring anything else.
git fetch -q --depth 1 --filter=blob:none https://github.com/ethereum/devp2p "$commit"
git config remote.origin.url https://github.com/ethereum/devp2p
git config remote.origin.promisor true
git show "$commit:discovery/discv5/$page" > "$page"
ls "$page"
