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

A state of a large network has more than a million validators. Fork choice keeps many states that differ in a few places. So a copy has to share what didn't change, and a root has to hash only what did.

Blood has no garbage collector and no copy-on-write. It has `std.sync.Shared`, a counted reference that is *linear*: the compiler refuses a program that forgets to release one. Whatever holds a linear value is linear too, so `types.BeaconState` is as well. It is made with `ssz.Live.zero` or `ssz.Live.read`, copied with `ssz.Live.share`, and given back with `ssz.Live.release`.

There is one type for the state, and not a plain and a sharing one. Every rule of the transition would otherwise need two forms or a conversion, and the official encoding tests would check the type that nobody works with. `@derive(ssz.Live)` in `pkg/ssz/live.blood` writes its encoding and root from the same attributes as `ssz.Ssz`. A reader can't stop at the first fault, since the fields before it would have no owner. So it notes the fault, goes on with zeros, and gives the whole back at the end.

`BeaconState` isn't marked `linear struct`, because Blood 0.0.25 refuses to put such a type behind `Shared`. Its lists make it linear all the same.

### Pages

`ssz.Pages<T>` has three levels: groups of pages, pages, and items. A page has about 2 KB: 256 numbers, or 8 validators. A copy of a list costs one count. A change copies the page, its group and the list of groups, each only if somebody else has it too.

A plain list of pages needs one level less, but the first change to a copy then counts every page, and a registry has 125,000. With groups of 128 it is about 1,100 counts.

Nobody can change a page by mistake that another state has: `Shared` lends its content only for reading, so the compiler refuses it.

### Remembered hash trees

`ssz.List<T, S>` has the same encoding, limits and roots as `ssz.Seq<T, S>`. It keeps the inner nodes of its hash tree, also in pages, and each change notes the chunk that it touched. The next root sorts the notes and goes up level by level, eight pairs at a time.

- The nodes are kept apart from the items. From Gloas on, long lists are progressive (EIP-7916): they have subtrees of 1, 4, 16 and so on chunks, which don't line up with pages of items.
- The lowest levels are left out, and hashed again where something changed. For numbers and roots these are three levels. Two take twice the memory and aren't faster. For containers it is their own root. Keeping that takes 65 MB in place of 32 for a million validators and isn't faster either, since finding a neighbour's root in memory costs about as much as its eight hashes. Only items with long lists inside keep theirs.
- After a cut, the last chunk that is left counts as changed, because its neighbours are gone.
- If more than a quarter of the chunks of a list of numbers changed, its tree is made anew. For 10,000 random changes to a million participation bytes, 27% of the chunks, following them took 3.3 ms and a new tree 2.9 ms.
- A new fork can change the form of a list, and the roots of its items. The list remembers for which ones its tree stands.

The two sync committees are `ssz.Held`: one shared value with its root, which saves 49 KB per copy and 2,000 hashes per root.

### Times

`speed state WHAT`, one thread, with a million validators, best of three rounds. Other programs used 3 to 10% of the machine's 32 threads at the time.

| | Validators | Balances | Participation |
|---|---|---|---|
| Copy and release | 10 ns | 10 ns | 10 ns |
| Copy, one change, release | 13 µs | 2.3 µs | 0.6 µs |
| Root after 1 change to a copy | 28 µs | 10 µs | 8 µs |
| Root after 100 random changes | 700 µs | 260 µs | 180 µs |
| Root after 10,000 random changes | 36 ms | 9.8 ms | 3.8 ms (busy machine) |
| Root made anew | 1,140 ms | 26 ms | 2.9 ms |
| Memory of the items | 252 MB | 8 MB | 1 MB |
| Memory of the tree | 32 MB | 2 MB | less than 1 MB |

The one time marked as from a busy machine was taken later, best of six rounds. A new tree took 4.2 ms then.

A whole state in the form of Fulu:

| | Time |
|---|---|
| Copy and release | 0.6 µs |
| A block's changes to a copy: 530 balances and 31,250 votes at random places, and three roots | 1.1 ms |
| Root after them | 3.9 ms |
| Release after them | 0.2 ms |
| Root made anew | 1.2 s |

The participation takes most of the root after a block: so many random votes touch about 63% of its chunks, and a new tree for it takes 2.9 ms.

### What could be better

- A validator takes 232 bytes in memory, because the type has the keys of both of its forms. Until Izar, only 121 bytes of that are in use. A registry with one form at a time would need about half of the 252 MB. If keys and addresses were also apart from the numbers, a change of an epoch or balance would leave them shared. Neither is built or measured.
- A changed validator is hashed alone. Eight changed ones side by side could use the vectors at every level.
- Dropping the first items of a queue makes the whole list and its tree anew.

## Light clients

`light.Client` follows the chain with updates, and never needs a state. `light.Collector` is the other side: it takes in blocks with their states and keeps what clients ask for.

Data from before a fork keeps its proofs when its form changes. So every index comes from the slot of the block that a proof is about, and only the length of a branch comes from the form.

A state hashes its fields once (`ssz.Live.tree`), and the three branches that clients need are hashes that are there already. So they cost about as much as the root.

The official tests only have updates that are right. The refusals are tested on a made up chain in `pkg/light`, which has the few parts of states and blocks that clients look at.

## Upgrades

The state has one type, so an upgrade changes it in place and says only what is new. Fields with a fixed number of entries are empty before their fork, so the upgrade has to make them. It has to give them their length too, which the encoding doesn't show: `fork` tests passed without it, and one of `transition` failed.

`transition.upgrade_to` only goes to the next fork. If several start at once, `process_slots` goes through them one by one.

## The end of an epoch

The specifications go through all validators once for each of many steps. `transition.process_epoch` does it once, and writes down what later steps need in a few columns: a byte of marks for each validator, its effective balance, who the registry has to look at, who pays for being slashed, and whose keys the waiting deposits have. The steps are there one by one as well, since the official tests call them alone, and our tests compare both ways on random states. As both share some code, the columns, votes, balances and the registry are also compared with plain definitions as the specifications have them.

What made it faster:

- **A light loop first.** Eight validators take about 2 KB of memory, so most of the time goes to waiting for memory. A loop that only copies a few numbers of 256 validators, and the work on these copies after it, was 9 to 36% faster than one loop with all the work.
- **Rewards once for each effective balance.** There are few different ones.
- **A shuffle in vectors.** A list is shuffled eight pairs at a time, and the hashes for it are made eight at a time. A million validators take 32 ms instead of 112 ms.
- **One shuffle for two uses.** From Gloas on, the committees that watch payloads come from those of the attesters two epochs later. The context keeps these for when they attest.
- **Lots only for those who have a chance.** Izar ranks validators by their balance, and draws lots among equals, with a hash for each. Counting the balances first tells who can't get into the core.

The context also learns the next epoch's balances here, so the first block of an epoch needn't go through the validators.

TIMES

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
## Keys of the network

Node records, discovery and libp2p use the curve secp256k1. `pkg/secp256k1` binds [libsecp256k1](https://github.com/bitcoin-core/secp256k1) for that, since secret keys are used on data that others choose, and that library is built and tested to take the same time for all of them. Its own test for this (`ctime_tests.c`, under MemorySanitizer) reports nothing for the build that `tools/get_secp256k1.sh` makes, except that this test has no assembly.

The library hashes the point of a key agreement. Discovery wants the point itself and RLPx its coordinate x, so a C file of a few lines (`shim.c`) gives the library a function that hands the point out. It has no branch and no table.

A public key is kept as its two coordinates and not in the library's own form, which may change with each release. So keys can be compared, and a node's ID is the hash of the bytes that are there. A `SecretKey` holds its own blinded context and its public key, and has to be wiped.
