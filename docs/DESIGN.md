# Design

Each choice here was tried on a small example first. The times are from one thread of an AMD EPYC 7B12, with Blood 0.0.25 and its default optimization (`-O3`, `x86-64-v3`).

## One type for all forks

A container has one type, which holds the fields of all forks. Attributes on the fields say from which fork on a field is there and until when:

```blood
@ssz.Ssz(since: .Capella, until: .Izar) pub bls_to_execution_changes: ssz.Seq<…>
```

`ssz.derive` writes the encoding, the decoding and the hash tree root from that. A `spec.Spec` value holds the fork and all settings, so one program serves both presets and any network's configuration, without generics over forks.

A field that a later fork takes away leaves a gap in a progressive container (EIP-7495), unless another field takes its place (`replaced`). That is the only rule about gaps that the derive has to know.

Lengths and limits aren't types in Blood (generics have no numbers), so each sequence names its rule: `ssz.Seq<u64, shape.AttestingIndices>`, where `shape.AttestingIndices` computes the limit from the `Spec`.

## Hashing

Hashing a state is almost only SHA-256 of 64 bytes, the pair of a tree's node.

| | Time per pair |
|---|---|
| `std.crypto.sha256`, with the processor's SHA instructions | 104 ns |
| Eight pairs at once in vectors (`ssz.wide`) | 75 ns |

So trees hash eight pairs at a time. The library's hash wipes its working space and pads each time, which is right for secrets and lost time here. On a processor without SHA instructions the difference is larger, but that wasn't measured yet.

A registry of 100,000 validators takes 107 ms. Most of that are the eight small hashes inside each validator, which are still made one by one.

## Long lists in the state

A state of a large network has more than a million validators. Fork choice keeps many states that differ in a few places, so a copy has to share what didn't change.

Blood has no garbage collector and no copy-on-write. It has `std.sync.Shared`, a counted reference that is *linear*: the compiler refuses a program that forgets to release one. A list is a vector of such references to pages of 512 items. For a list of 1,000,000 numbers:

| | Time |
|---|---|
| Copy that shares all pages, and its release | 18 µs |
| Plain copy | 255 µs |
| Change of one page that another copy still has | 0.12 µs |
| Sum of all items, in pages | 0.66 ms |
| Sum of all items, in one vector | 0.32 ms |

A type with a linear part is linear too, which would reach into every function that touches a state, and into decoding, where each failure had to release what was read before. So there are two types:

- `types.BeaconState` is plain data, for encoding, decoding and small tests.
- The transition works on a linear state, which holds the small fields as they are and the long lists in pages, together with the roots of these pages.

## Signatures

BLS is [blst](https://github.com/supranational/blst), called through a narrow binding of our own. Blood's own package `bls` refuses every point at infinity and has no batches with random factors, and Ethereum needs both.

A `PublicKey` is always a point of the right group and never infinity, and a `Signature` is always in its group, since only the functions that check this can make one. So nothing has to be checked twice. A `SecretKey` is linear: the compiler refuses a program that doesn't wipe it.

| `apps/speed` | Time |
|---|---|
| Read a public key | 69 µs |
| Read a signature | 93 µs |
| Sum of 512 keys | 313 µs |
| Check a signature | 1.19 ms |
| Check 64 signatures of 64 messages at once | 36.0 ms |
| Check 1,024 at once | 566 ms |
| The same on 8 threads | 72 ms |

A batch multiplies each signature with a random factor of 64 bits. Without the factors, two wrong signatures whose sum is right would pass.

## Keys of the network

Node records, discovery and libp2p use the curve secp256k1. `pkg/secp256k1` binds [libsecp256k1](https://github.com/bitcoin-core/secp256k1) for that, since secret keys are used on data that others choose, and that library is built and tested to take the same time for all of them. Its own test for this (`ctime_tests.c`, under MemorySanitizer) reports nothing for the build that `tools/get_secp256k1.sh` makes, except that this test has no assembly.

The library hashes the point of a key agreement. Discovery wants the point itself and RLPx its coordinate x, so a C file of a few lines (`shim.c`) gives the library a function that hands the point out. It has no branch and no table.

A public key is kept as its two coordinates and not in the library's own form, which may change with each release. So keys can be compared, and a node's ID is the hash of the bytes that are there. A `SecretKey` holds its own blinded context and its public key, and has to be wiped.
