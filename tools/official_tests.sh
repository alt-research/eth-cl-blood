#!/bin/bash
# Runs the published tests with the program `conformance`:
#
#     tools/official_tests.sh PROGRAM VECTORS LOGS
#
# docs/TESTS.md says what has to be in VECTORS and what comes out. LOGS is a new folder, which gets what each
# part said. Ends with 1 if a case failed or wasn't run, or if a part gave no result. JOBS says how many
# parts run side by side, or there is one for each two processors.
set -euo pipefail
[ $# = 3 ] || { echo "usage: tools/official_tests.sh PROGRAM VECTORS LOGS" >&2; exit 2; }
program=$(realpath "$1")
vectors=$(realpath "$2")
mkdir "$3"
logs=$(realpath "$3")
cd "$(dirname "$0")/.."
tests=$vectors/consensus/tests
comp=$vectors/compliance/tests

# One line for each part: whether it counts for the first sum, its name, and what the program is told.
{
    for preset in minimal mainnet; do
        for fork in $(ls "$tests/$preset"); do
            echo "cases $preset-$fork consensus $tests $preset $fork"
            echo "more payloads-$preset-$fork payloads $tests $preset $fork"
        done
    done
    for fork in $(ls "$tests/minimal"); do
        echo "more validators-$fork validators $tests minimal $fork"
        echo "more api-$fork api $tests minimal $fork"
    done
    for fork in $(ls "$comp/minimal"); do echo "cases compliance-$fork consensus $comp minimal $fork"; done
    echo "cases ssz ssz $vectors/ssz/fixtures"
    echo "cases kzg kzg $vectors/crypto/tests/kzg"
    echo "cases bls bls $vectors/bls"
    echo "cases bls-crypto bls $vectors/crypto/tests/bls"
    echo "cases bls-general bls $tests/general/altair/bls"
    echo "cases slashing slashing $vectors/slashing"
    echo "cases deposits deposits $vectors/deposits"
    echo "more secp256k1 secp256k1 .native/secp256k1/src/wycheproof"
    [ ! -e .native/discv5 ] || echo "more discv5 discv5 .native/discv5/discv5-wire-test-vectors.md"
} > "$logs/parts"

one() { # KIND NAME ARGUMENTS...
    kind=$1 name=$2
    shift 2
    BLOOD_THREADS=2 "$program" "$@" > "$logs/$kind.$name.txt" 2>&1 || true
}
export -f one
export program logs
xargs -P "${JOBS:-$((($(nproc) + 1) / 2))}" -L 1 bash -c 'one "$@"' one < "$logs/parts"

bad=0
while read -r kind name _; do
    file=$logs/$kind.$name.txt
    grep -q '^all:' "$file" || { echo "no result: $name: $(tail -n 1 "$file")"; bad=1; }
done < "$logs/parts"
sum() { # TITLE FILES...
    title=$1
    shift
    cat "$@" | awk -v title="$title" '/^all:/ { gsub(",", ""); p += $3; f += $5; n += $8 }
        END { printf "%s: %d passed, %d failed, %d not run\n", title, p, f, n }'
}
cat "$logs"/cases.m*.txt | tr -d ',:' | awk '/^(minimal|mainnet) / { k = $1 " " $3; p[k] += $5; f[k] += $7; n[k] += $10 }
    END { for (k in p) printf "%s: %d passed, %d failed, %d not run\n", k, p[k], f[k], n[k] }' | sort
sum compliance "$logs"/cases.compliance-*.txt
for name in ssz kzg bls bls-crypto bls-general slashing deposits; do sum "$name" "$logs/cases.$name.txt"; done
sum "published cases" "$logs"/cases.*.txt
for name in payloads validators api; do sum "$name" "$logs/more.$name"-*.txt; done
sum secp256k1 "$logs/more.secp256k1.txt"
[ ! -e "$logs/more.discv5.txt" ] || sum discv5 "$logs/more.discv5.txt"
grep -h '^FAILED' "$logs"/*.txt | head -n 20 && bad=1
# Of secp256k1, those whose keys have an unusual form of X.509 are counted and not run.
for file in "$logs"/cases.*.txt "$logs"/more.*.txt; do
    case $file in */more.secp256k1.txt | */more.payloads-*) continue ;; esac
    grep -qE '^all: .*, failed 0, not run 0$' "$file" || { echo "not all passed: $(basename "$file" .txt)"; bad=1; }
done
exit $bad
