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

## Merkle proofs

A light client and a blob need proofs that something is in a state or in a block's body. Nodes of a hash tree are named by the specs' generalized indices, and these come from the types, never from constants:

```blood
let index = ssz.Ssz.index<BeaconState>(s, [.Field("finalized_checkpoint"), .Field("root")])?
let proof = ssz.prove(state, s, index)?
ssz.is_valid_branch(proof.node, proof.branch, index, root)
```

An index depends on the fork, since containers grow. The constants of the specs, such as 105, 169 and 735 for this one, are in the tests only.

An index has 64 bits. A deeper node than 63 levels has no index and is refused, also in lists without a limit.

**One level at a time.** `Ssz.tree` gives the top of a value's hash tree: one chunk for each part, how the chunks are arranged, and the word that is hashed in at the end. The root, the branch of a part and any other node of this level follow from it, in one place for all types (`ssz.Tree`). What lies below a chunk is asked of that part, so the derive only has to say which field sits at which place. A gap in a progressive container has a place, but nothing below it.

**One pass for all nodes.** `Ssz.nodes` takes all nodes of a proof at once. A proof of one node is the node with its siblings, and a proof of several nodes is these with their helpers. So a second node never means a second hash of the same part. The parts on the way to a node are hashed once more for each level that the proof goes down.

**From roots that are there already.** A state that keeps the roots of its fields doesn't need that. `ssz.internal.tree(s, roots)` makes the same `ssz.Tree` from the roots alone, and its `branch(place)` takes only the hashes above the fields.

| Mainnet state of Fulu with 100,000 validators | Time |
|---|---|
| Its root | 119 ms |
| The proof of its finalized root | 119 ms |
| The branch of a field, from the roots of all fields | 3.8 µs |

**Who gives the index.** The checks take the index from the caller and compare the length of the branch with it. A proof that brings its own index, or a longer branch, would prove another node.

The generic tests of SSZ name their types at run time, so `apps/conformance` has a small reader for such types. It takes the trees from `ssz`, and only the encoding is written a second time. Where the client can have the same type, its own code has to answer the same test: 360 of the 494 tests of encodings, indices and proofs. Among the others are all those with unions and with numbers of 32 or 128 bits, which the consensus layer doesn't have.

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
