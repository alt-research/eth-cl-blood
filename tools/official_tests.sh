#!/bin/bash
# Runs the published tests with the program `conformance`:
#
#     tools/official_tests.sh PROGRAM VECTORS LOGS
#
# docs/TESTS.md says what has to be in VECTORS and what comes out. LOGS is a new folder, which gets what each
# part said. Ends with 1 on a failure, an unexpected skip or an incomplete result. JOBS says how many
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
    code=0
    BLOOD_THREADS=2 "$program" "$@" > "$logs/$kind.$name.txt" 2>&1 || code=$?
    # conformance returns 1 for skipped cases and for empty parts, too.
    if [ "$code" -gt 1 ]; then echo "FAILED $name: exit $code" >> "$logs/$kind.$name.txt"; fi
}
export -f one
export program logs
xargs -P "${JOBS:-$((($(nproc 2>/dev/null || getconf _NPROCESSORS_ONLN) + 1) / 2))}" -L 1 bash -c 'one "$@"' one < "$logs/parts"

bad=0
while read -r kind name _; do
    file=$logs/$kind.$name.txt
    grep -q '^all:' "$file" || { echo "no result: $name: $(tail -n 1 "$file")"; bad=1; }
done < "$logs/parts"
# conformance checks which cases deliberately changed a hash. It reports those
# on runner lines, outside the pass and skip counts of the "all:" line.
synthetic=$(awk '/^(mainnet|minimal) [^ ]+ [^ ]+: passed [0-9]+, failed 0, made up [0-9]+$/ { n += $NF }
    END { print n+0 }' "$logs"/more.payloads-*.txt)
sum() { # TITLE FILES...
    title=$1
    shift
    cat "$@" | awk -v title="$title" -v synthetic="$synthetic" '
        BEGIN { if (title == "payloads") n = synthetic }
        /^all:/ { gsub(",", ""); p += $3; f += $5; n += $8 }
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
if grep -h '^FAILED' "$logs"/*.txt | sed -n '1,20p'; then bad=1; fi
# Accept only the published exclusions in docs/TESTS.md. Validate each summary
# before adding counts so a missing shard or a failure cannot be hidden.
for file in "$logs"/cases.*.txt "$logs"/more.*.txt; do
    allowed=0
    case $file in */more.secp256k1.txt) allowed='[0-9]+' ;; esac
    if [ "$(grep -c '^all:' "$file")" != 1 ] || ! grep -qE "^all: passed [0-9]+, failed 0, not run ${allowed}$" "$file"; then
        echo "unexpected result: $(basename "$file" .txt)"
        bad=1
    fi
done
check_counts() { # SUITE EXPECTED_TOTAL MAX_NOT_RUN FILES...
    local suite=$1 total=$2 limit=$3
    shift 3
    awk -v suite="$suite" -v total="$total" -v limit="$limit" -v synthetic="$synthetic" '
        BEGIN { if (suite == "payloads") skipped = synthetic }
        /^all:/ { gsub(",", ""); passed += $3; skipped += $8 }
        END { if (passed + skipped != total || skipped > limit) {
            printf "%s: expected %d cases with at most %d not run, got %d cases with %d not run\n", suite, total, limit, passed + skipped, skipped
            exit 1
        } }' "$@" || bad=1
}
# A clean summary with zero passes can also mean that a directory was empty.
# Count each published suite independently, including those with no exclusions.
check_counts minimal 74620 0 "$logs"/cases.minimal-*.txt
check_counts mainnet 11420 0 "$logs"/cases.mainnet-*.txt
check_counts compliance 10304 0 "$logs"/cases.compliance-*.txt
check_counts ssz 575 0 "$logs/cases.ssz.txt"
check_counts kzg 344 0 "$logs/cases.kzg.txt"
check_counts bls 98 0 "$logs/cases.bls.txt"
check_counts bls-crypto 20 0 "$logs/cases.bls-crypto.txt"
check_counts bls-general 21 0 "$logs/cases.bls-general.txt"
check_counts slashing 38 0 "$logs/cases.slashing.txt"
check_counts deposits 512 0 "$logs/cases.deposits.txt"
check_counts validators 1601 0 "$logs"/more.validators-*.txt
check_counts api 751 0 "$logs"/more.api-*.txt
if [ -e "$logs/more.discv5.txt" ]; then check_counts discv5 8 0 "$logs/more.discv5.txt"; fi
# Unusual X.509 keys and payloads with synthetic block hashes, respectively.
check_counts secp256k1 1215 256 "$logs/more.secp256k1.txt"
check_counts payloads 55521 118 "$logs"/more.payloads-*.txt
exit $bad
