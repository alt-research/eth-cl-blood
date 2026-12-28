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

## Blobs and cells

KZG commitments come from [c-kzg-4844](https://github.com/ethereum/c-kzg-4844), again through a narrow binding of our own. It is the reference code, its blobs were audited in 2023 and its cells in 2025, Prysm, Teku and Nimbus use it, and it is built on the same blst. We build it with our blst v0.3.17, which is one release newer than the one it names. Code of our own would have to do as much and would have had no audit. Blood's `kzg` has no cells.

The library trusts its caller with every length, so `pkg/kzg` checks all lengths and counts before it calls. It fails with `BadInput` if the input breaks the rules, and with `Broken` if the library had no memory. A wrong proof is neither: the answer is `false`.

A `Setup` owns the library's struct, whose pointers lead to the library's own memory. It is linear: the compiler refuses a program that doesn't free it or that frees it twice. After loading, the library only reads it, so all threads share one. Its points are in the program itself, as the text of the library's `trusted_setup.txt`. Loading checks the SHA-256 of that text, and its points are the same as those in the consensus specs.

| `apps/speed`, on one thread | Time |
|---|---|
| Load the setup | 2.2 s |
| Load it with tables for proofs of cells (96 MiB) | 3.0 s |
| Commitment of a blob | 61 ms |
| Proof of a blob | 62 ms |
| Check a blob | 2.5 ms |
| Check 6 blobs at once | 10.6 ms |
| Cells of a blob, without proofs | 4.0 ms |
| Cells and proofs of a blob | 350 ms |
| The same with tables | 222 ms |
| Check the 128 cells of a blob at once | 22.7 ms |
| Check a column of 6 blobs | 5.2 ms |
| All cells and proofs from 64 cells | 377 ms |
| The same with tables | 250 ms |

So a cell costs 0.18 ms to check among 128 and 0.87 ms among 6: columns that arrive together should be checked together. A node that only checks doesn't need the tables.

Recovery doesn't notice wrong cells. It gives back another blob, so cells have to be checked first.

The official tests don't notice if only the first cell of a batch is checked, or if a batch has no random factors. The tests in `pkg/kzg` do.

## Payloads

A consensus client can check a payload's hash without running it, and has to before it asks the execution client. `payload_hash` computes the header of the payload's block and the roots of its two tries. All items of such a trie are known at once, so it is never built: the keys are sorted, and each node is made from its part of the list.

The official tests don't say what a payload's hash is, but most of their payloads have the real one. `conformance payloads` compares 55,403 of them, in both presets and all forks from Bellatrix on. Another 118 have a made-up hash, and they are only in tests that change a payload after it was hashed, or that take a hash from a bid. The program knows the names of these tests, and fails if such a hash is right after all.

An empty transaction isn't in the trie. The tests need that. In a real block there can't be one: `payload_hash.check` refuses it, as the specs do, before it looks at the hash.

## The execution client

`engine` has no connection, no clock and no files. Its functions make a `Call`, which holds the bytes to send, how long to wait, and the most bytes that a right answer has. Other functions read the bytes of the answer. So tests can give it any answer. `engine_link` adds the connection, which is an HTTP client from Blood's library.

An error is never a verdict. Only the status `INVALID` or `INVALID_BLOCK_HASH` says that a payload is wrong. If the client refuses the call, is away, too late, or answers with something else, the caller gets an `Error` and knows no more than before.

The answer has to repeat the number of its call, has to have every member of its fork, and every value in the only form that the Engine API allows. Members that it doesn't know are ignored in answers, since clients add some. Texts from the client are cut to one line of 200 characters, and errors have no other text from outside. The secret is in a type that can't be printed and that clears its memory.

The link makes a new connection for each call. Blood's client with connections that stay open can take its place without a change here.

| `apps/speed`, on one thread | 300 transactions, 171 KB | 3,000 transactions, 1.7 MB |
|---|---|---|
| Hash of the payload | 0.66 ms | 5.7 ms |
| The payload as a call | 0.04 ms | 0.22 ms |
| Read it from an answer with 6 blobs | 0.49 ms | 1.9 ms |

Both payloads have a block access list of 64 KiB. The machine was busy with other work.
