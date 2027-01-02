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
- The lowest levels are left out, and hashed again where something changed. For roots these are three levels, for numbers four, and for flags five. Up to 16 chunks of numbers are hashed again faster than a page of nodes is copied for one of them, and a block changes flags on nearly every page, so their lower nodes would be new each time anyway. With three levels for all, a state after a usual block of Hoodi had 4.0 MiB of its own, and has 3.2 now, with the same times. For containers it is their own root. Keeping that takes 65 MB in place of 32 for a million validators and isn't faster either, since finding a neighbour's root in memory costs about as much as its eight hashes. Only items with long lists inside keep theirs.
- After a cut, the last chunk that is left counts as changed, because its neighbours are gone.
- If more than a quarter of the chunks of a list of numbers changed, its tree is made anew. For 10,000 random changes to a million participation bytes, 27% of the chunks, following them took 3.3 ms and a new tree 2.9 ms.
- A new fork can change the form of a list, and the roots of its items. The list remembers for which ones its tree stands.
- `List.root_parallel` splits each level into tasks of at most 256 nodes. At the lowest cached level a task covers at most 1,024 chunks. That gives it 32 nodes for participation flags and 64 for balances. Smaller tasks here let the workers share the last few subtrees. Each level waits until the one below it is done. A single worker hashes the whole level without splitting it.
- `transition.state_root_parallel` also hashes four long lists of numbers alongside one another. Three workers take their own handles to the same pages, then return the lists with their new trees. A node uses the parallel reader for genesis, checkpoints and restarts. The `root`, `apply` and `replay` commands use it for the first state and compute its root on the same pool. Each block still has to match its signed state root.
- `List.landmarks` gives the inner nodes at one height, so that others can ask what changed since they last looked. The end of an epoch does.

Before Izar, `types.ValidatorRegistry` keeps the eight fields of the earlier validator together in each entry. The first node it keeps covers eight validators. The nodes over 32 that the end of an epoch uses are still there. On a read, the fields that only Izar uses are zero, exactly as the ordinary decoder leaves them. The same decoder checks the bytes, and the original `Validator` methods write, hash and produce JSON.

Izar starts with full entries. Its upgrade replaces the whole list. An edit or addition that needs any later field also expands a compact list before writing the value. This only affects that copy. The old pages and their hash tree stay with any other state that shares them.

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

### Memory on a real network

`conformance replay … keep` also keeps a copy of the state after each block, as fork choice does. `List.own_bytes` counts the pages that only one copy has. Medians for Hoodi with 1,737,025 validators, in MiB, for the items and for their hash tree:

| | Validators | Balances | Scores | Participation, epoch before | Participation, this epoch |
|---|---|---|---|---|---|
| The first state | 386 + 53 | 13 + 1.7 | 13 + 1.7 | 1.7 + 0.1 | 1.7 + 0.1 |
| Added by a usual block | 0 | 0.9 + 0.9 | 0 | 0 | 1.3 + 0.1 |
| Added by the first of an epoch | 0.04 | 13 + 1.7 | 0 | 1.3 + 0.1 | 1.7 + 0.1 |

So a state takes about 475 MiB, each further one after a usual block 3.2, and one at the start of an epoch about 19. A block changes few balances, but they lie anywhere, so each has a page of 2 KB for itself, and more in the tree. Pages of 512 bytes were tried: copies with such changes then took 4% less memory together, for the pages need a larger tree of their own, but a change with its root took 5.0 to 7.0 ms in place of 3.8 to 6.1. So they stayed. All 403 states together, over 12 epochs, added 1,642 MiB to the program. With one state it had 791 MiB after its start, of which the points of all public keys are 159. Without copies it has at most 1,151 MiB later, since the end of an epoch needs room to work in.

### What could be better

- A validator takes 232 bytes in memory, because the type has the keys of both of its forms. Until Izar, only 121 bytes of that are in use. On Hoodi, the registry is 386 of the 475 MiB of a state, so one with one form at a time would save about 185. If keys and addresses were also apart from the numbers, a change of an epoch or balance would leave them shared. Neither is built or measured, and both would change all code that reads validators.
- A changed validator is hashed alone. Eight changed ones side by side could use the vectors at every level.
- Dropping the first items of a queue makes the whole list and its tree anew.

## Light clients

`light.Client` follows the chain with updates, and never needs a state. `light.Collector` is the other side: it takes in blocks with their states and keeps what clients ask for.

Data from before a fork keeps its proofs when its form changes. So every index comes from the slot of the block that a proof is about, and only the length of a branch comes from the form.

A state hashes its fields once (`ssz.Live.tree`), and the three branches that clients need are hashes that are there already. So they cost about as much as the root.

The official tests only have updates that are right. The refusals are tested on a made up chain in `pkg/light`, which has the few parts of states and blocks that clients look at.

## Slots and blocks

`transition.process_slots` and `process_block` change a state in place, and `state_transition` is both with the block's signature and state root. What many of their steps ask for stays in a `Context`: the proposer, the balance and the effective balances of an epoch, committees, the places of keys, and public keys as points. Each of these notes the block that decided about it, so one context can serve several branches.

Processing doesn't check signatures. It leaves claims in the context, each with who signed what, and `Context.verify_claims` checks all of them in one batch. A caller that refuses a block drops them.

`apply_block_parallel` does all of it for a block from someone else, with its signatures and its state's root. With six threads, a block of Hoodi and its root took 8 ms, and then its signatures 6. Now both run at the same time:

- The proposer's signature comes first and alone, since that is the cheapest way to refuse a block.
- What else a block claims depends only on the state before it, for nearly all kinds: the RANDAO, votes, the sync committee, votes about payloads, the bid. These claims are made ahead. Other threads check them while this one applies the block.
- What needs the block's own changes or comes seldom, such as exits and slashings, is checked after it.
- If something among the claims ahead is wrong, that only counts if the block has then made exactly these claims. Otherwise all of its claims are checked again, in the block's order. So work ahead can take longer, but can't change which blocks are valid, or the reason that is given. Tests compare both ways for each kind of signature, for mistakes that leave no claim, and for claims that were made up ahead.

If a block is refused, its state is of no more use, and the caller goes on with a copy that it shared before. `apply_known_block_parallel` is for blocks whose signatures were right before. It still checks the signatures of deposits: a block with a wrong one is valid, but the deposit is lost, so they decide what the state is.

Most of that check goes into adding up public keys, since a block of a large network has votes of more than 30,000 validators. What makes it faster:

- **Whole committees.** The sum of a whole committee is kept, and the keys of those who didn't vote are taken off it. `Context.learn_committees` makes the sums of a slot while a client waits for the block.
- **All sums of a block together.** Adding two points takes a division, and many divisions can share one. `bls.KeyTable.sums` adds up all committees of a block at once, so that all of them share it.
- **One table of points, by the place of the validator.** On another branch, someone else can have that place. Comparing each key with the state's takes about as long as adding it. But a validator never changes its place or its key, so the comparison is made once for a block, and holds for all states that come after it and all validators who had joined by then. Lighthouse only keeps keys of validators who are final. Here the table also has the newest ones, and compares them each time.
- **Keys that are read before they are needed.** Reading a key takes as long as adding more than a hundred. `Context.learn_keys_parallel` reads those of all validators once, when a client starts. The table takes 96 bytes for each, so 167 MB on Hoodi.

A function whose name ends in `_parallel` needs `std.tasks.Tasks`, and splits its work over as many threads as that has. Its twin without the ending does the same on one thread, with the same code. So the caller decides, and the result can't depend on the number of threads. `verify_batch_parallel` has one product for all threads, whose last step is only done once.

Made up states are small, so `conformance replay` also applies the blocks of a real network and compares each state root. It found two mistakes in what the context keeps from one epoch to the next, before the official tests ran again on that version. They notice the first one, with old effective balances, in 20 cases. The second one, in `learn_committees`, only shows when a client works ahead.

All 403 blocks of Hoodi (1.74 million validators) and 423 of Sepolia (2,089) give the right state roots, with one thread and with six. Each block of these was also tried with a wrong signature first, and refused without a trace. Medians in milliseconds, without the first 32 blocks. The first of an epoch includes the end of the epoch before it. Where there are several numbers, each is another run:

| `conformance replay` | Threads | Hoodi, a block | Hoodi, first of an epoch | Sepolia, a block | Sepolia, first of an epoch |
|---|---|---|---|---|---|
| Before | 1 | 32 | 187 | 5.7 | 22 |
| Now | 1 | 24 | 167 | 5.9 | 21 |
| Before | 6 | 14.8, 14.6, 14.5 | 84, 89, 83 | 3.8, 2.9, 2.9 | 9.8, 7.6, 7.7 |
| Now | 6 | 8.1, 8.3, 8.3 | 77, 80, 80 | 3.4, 2.8, 2.7 | 7.4, 6.5, 6.3 |
| Before | 16 | 13.6, 13.9, 14.3 | 75, 75, 77 | 3.1, 3.2, 3.4 | 7.2, 7.6, 7.5 |
| Now | 16 | 6.8, 6.2, 6.6 | 70, 69, 70 | 2.7, 3.3, 2.9 | 5.8, 5.9, 6.0 |

"Before" had the block and its signatures one after the other. An EPYC 7B12 with 32 threads on 16 cores ran these at the lowest priority, and both programs took turns three times within ten minutes, each only when the load average was below 3. With one thread there was one run each.

With the committees and the next epoch made ahead, six threads took 12.9 and 12.7 ms for a usual block before, and take 6.6 and 6.8 now. The first of an epoch took 13.3 and 13.9, and takes 6.8 and 7.1.

The parts of a block of Hoodi with the program from before, which did one after the other, medians in milliseconds:

| | A block, 1 thread | A block, 6 threads | First of an epoch, 1 thread | First of an epoch, 6 threads |
|---|---|---|---|---|
| Slots before it | 0 | 0.1 | 97 | 54 |
| The block itself | 4.0 | 4.2 | 4.2 | 4.4 |
| Root of the state | 7.5 | 3.7 | 62 | 18 |
| Public keys | 14 | 3.9 | 14 | 3.9 |
| The same, if the committees were added up ahead | | 2.0 | | 2.2 |
| Signatures | 5.7 | 2.3 | 5.7 | 2.3 |

What can be done before a block comes: `Context.learn_committees_parallel` adds up a slot's committees, 3.5 ms with six threads. `Store.prepare_epoch_parallel` takes the head's state over the end of its epoch, and hashes it there. That took 78 ms with six threads, so a node can do it late in the epoch's last slot. A block only gets that state if it builds on the block that was the head then, and the state root in the block is still compared. If another block comes after all, its epoch's end is done as always.

### Checking registered keys in batches

The [deposit rules](https://ethereum.github.io/consensus-specs/specs/phase0/beacon-chain/#process_deposit) check a key before it enters the registry. A cold start still has to decode the keys in the state. When at least 16,384 keys are missing and there is no saved file, `transition.read_keys` checks batches of up to 16,384 keys on one worker. With several workers it divides up to 65,536 keys at a time into batches of 2,048 and enters the results in input order. The last batch may be shorter. Deposits, individual public keys and block signatures keep their existing checks.

`bls.read_registered` asks [blst](https://github.com/supranational/blst) to decode each compressed point and rejects infinity. It then checks the subgroup of 160 subset sums. If any step fails, the caller checks each key by itself. This keeps a bad key from making its neighbours unusable. Nothing from a batch enters the table before the check finishes.

The subset choices come from SHA-256. The first hash covers a fixed label and the complete ordered sequence of 48-byte keys. Each position has its own second hash, over a prefix byte, that digest and its index as eight little-endian bytes. Repeated keys have different positions. Each of the first twenty bytes selects a bucket in its own pass. A bucket sums the points with that byte. Summing the upper half gives the subset selected by the high bit. Adding each upper bucket into its lower partner drops that bit. Repeating this over the lower half gives the other seven sums.

**What the check guarantees.** For a valid registry every subset sum lies in G1, including an empty sum. For a fixed input with a point outside G1, hold the other points' choices fixed for one subset. The sums with and without that point differ by it. If both were in G1, their difference would be in G1 as well. Thus at most one of the two choices can pass. With independent uniform choices the probability of accepting this batch is at most 2⁻¹⁶⁰. This is a per-input bound in the random oracle model, conditional on distinct hash inputs and correct curve operations. Repeating the same input gives the same choices. The argument provides statistical assurance and does not prove the executable or give a deterministic equivalence for malformed states.

### The keys at the start

A state has only one coordinate of each key's point. The other one takes a square root, and another check says whether the point is in the right group. For 1.74 million validators, that is 102 s on one thread and 17 s on six. `Context.saved_keys_parallel` gives the second coordinates, 48 bytes for each validator, and `Store.save_keys` in `pkg/storage` keeps them in the file `keys`. `Context.learn_saved_keys_parallel` puts the points together from the state and the file.

The file needs no trust. The first coordinate and the sign of the second are always the state's. blst checks that both numbers belong to a point of the curve, and there are only two with the same first one. So whoever can write the file can make the start slower, but can't give a validator another key. If a half doesn't fit or isn't there, that key is read as before. One thing is taken from the state without a new check: that its keys are points of the right group. The chain has made sure of that, since a deposit only makes a validator if its signature is right.

| Hoodi's keys, on a busy EPYC 7B12 (load average 23 to 44) | 6 threads | 1 thread |
|---|---|---|
| From the state alone | 29 s, 40 s, 32 s | |
| With the file | 1.0 s, 0.7 s, 0.5 s | 1.4 s, 1.8 s |

The file has 83 MB. Reading it took less than 0.1 s of that, from the system's cache, and making and writing it 0.6 s.

What is still slow:

- **The first root** of a state that was just read. It takes 2.1 s for Hoodi on one thread and 0.44 s on six.
- **The first block of an epoch**, if nobody prepared it. The longest single steps are the shuffle, which has one thread, and writing the balances back.
- **One thread.** Adding up keys takes 14 ms of a usual block of Hoodi, nearly all of it in blst's multiplications.
- **Small networks.** A block of Sepolia has few keys and few changes. Nearly all of its time are the pairings of two batches, the proposer's and all others, so more threads change little.
- **Hashes of SHA-256** are made one pair at a time or eight at once in vectors, which take 113 and 84 ns for a pair. Two at once with the processor's own instructions for it, as some libraries do, could be faster than both. That isn't built.

Our Rattle client's newest version applies a block of Hoodi in 6.9 to 7.0 ms with 16 threads, says its own [page of tests](https://github.com/alt-research/eth-cl-rattle/blob/main/docs/TESTS.md) about 109 blocks. That was at another time, and the table above has all blocks, so the two are about as fast. On one thread, its v0.5.1 took 60 and 66 ms, as measured below.

### Real blocks from Izar on

`orb-devnet-1` is a public network that has Izar from its first slot. Its first 600 blocks (slots 1 to 640, 45,216 validators) all give the right roots, with one thread and with six. Medians in milliseconds, without the first 32 blocks. The programs took turns three times on an EPYC 7B12 with 32 threads on 16 cores, at the lowest priority, with a load of 14 to 22 from others:

| | Threads | A block | First of an epoch |
|---|---|---|---|
| Before | 1 | 21, 21, 22 | 44, 46, 48 |
| Now | 1 | 15, 14, 13 | 33, 29, 28 |
| Before | 6 | 10.9, 11.0, 10.6 | 33, 33, 32 |
| Now | 6 | 5.8, 5.6, 6.1 | 19, 19, 20 |

What made the difference: eight signatures are checked [side by side](#signatures), the attesting set of an epoch draws the hashes of its many lots together (1.7 ms in place of 7.7), and signatures are checked beside the block. With one thread, most of what is left is the root of the block's body, 2.2 ms for all its signatures, and Keccak. Our Rattle client took 35 ms for each of these blocks on one thread in an earlier run.

## The program

`beacon apply` takes a real state and the blocks after it from files. It checks all of a block but what its transactions do: the transition, the signatures, the state's root, and before Gloas the payload's hash. Each block names its parent by a root that contains the state's, so a chain of valid blocks also says that every state between them is right, across epochs too.

With more than one thread, the state's root is worked out beside the signatures. Neither needs the other, and the copy that is hashed shares its memory with the state that the signatures are looked up in.

Medians in milliseconds, without the first 32 blocks, one number for each run. The programs ran one after the other on an EPYC 7B12 with 32 threads on 16 cores, at the lowest priority beside other programs. The load average was between 10 and 27 where it was noted, so runs differ a lot. Those of `beacon apply` are newer than those of the Rattle client, one run each at a load of 14 to 16:

| 403 blocks of Hoodi, 423 of Sepolia, all valid | Threads | Hoodi, a block | Hoodi, first of an epoch | Sepolia, a block | Sepolia, first of an epoch |
|---|---|---|---|---|---|
| `beacon apply` | 6 | 21 | 411 | 5 | 45 |
| `beacon apply` | 1 | 41 | 374 | 8 | 45 |
| Our Rattle client v0.5.1, `beacon blocks` | 1 | 66, 60 | 490, 461 | 11, 10 | 149, 125 |

So on one thread, blocks take less time here on both networks. The first block of an epoch gains nothing from more threads. Hoodi has 1.74 million validators. The Rattle client's command applies each block on one thread, however many it may use, so there is no row for six.

The first 32 blocks of Hoodi took 102 seconds on one thread, where the Rattle client takes 43 to 44, and 19 on six, where it takes 16 to 20. `beacon apply` reads each key when a block first needs it. A node reads all of them before its first block.

Of a block of Hoodi on one thread, adding up public keys takes 17 ms, the root 10, the signatures 7, and the block itself 5. With six threads, the keys take 7 ms and the signatures 4, while the root is worked out beside them in 13.

All these blocks are of Gloas, where payloads come apart from the blocks. So the payload's hash is only tested on a small chain that the tests make.

## The chain and its queues

One task owns the store of fork choice and the gate of the gossip rules, so neither needs a lock. All else is told to it through an `Inbox`, and it tells others through an `Outbox`, a `Board` and queues to the tasks beside it. It has no socket, no file and no clock of its own.

    network, API ──> Inbox ──> Desk (the chain's task) ──> Outbox ──> network, sync, pools
                                 │  ▲
                                 │  └── answers ──┬── checks of signatures and columns, several tasks
                                 │                ├── the execution client, one task
                                 │                ├── columns of the node's own making, two tasks
                                 │                ├── blocks from before the start, one task
                                 │                └── the disk, one task, and one that writes states
                                 └──> Board ──> any number of readers

### Which message comes first

The chain takes one thing at a time and then starts from the top of this table again. So nothing waits longer than for one block. A queue that is full never blocks who sends: `Inbox.tell` answers `Full`, or the oldest message goes. Each queue counts both.

| Queue | Most | If it is full |
|---|---|---|
| Answers of the other tasks | as many as were asked for | can't happen |
| Whatever comes from our own validators | 1,024 | refused |
| Blocks | 64, 64 MiB | whoever has sent most of them loses the newest |
| Payloads | 64, 128 MiB | the same |
| Columns | 1,024, 128 MiB | the same |
| Parts of a search by `sync` | 4 | refused |
| Votes of the payload committee | 2,048 | the oldest goes of whoever has sent most of them |
| Aggregates | 4,096 | the same |
| Single votes | 16,384 | the same |
| All others | 1,024 | refused |

The last four take turns, and give a batch each. New votes are worth more than old ones, so the old ones go. Within a queue the peers take turns, too, and a peer whose message would be the one to go is told that the queue is full. So a peer that sends thousands holds up only itself.

### What waits

| What | Waits for | Most | How long |
|---|---|---|---|
| A block | its parent, its parent's payload, its columns, or its slot | 64, 64 MiB | 2 epochs |
| A payload | its block or its columns | 64, 128 MiB, and 2 for a block that isn't known | 2 epochs, or 2 slots if it came from the network and its block isn't known |
| A column | its block, before it can be checked | 512, 64 MiB, 128 for a block, and 64 blocks that nothing else names | 2 slots |
| A right column | its block's import | 256 MiB | as long as its block waits |
| A column made here | its turn to go to the network | 64 MiB | 2 slots |
| A vote | its block, or the verdict on its payload | 4,096 | 1 slot |
| A checked vote | the next slot | 4,096 different ones | until then |
| A block | the state of its parent, if that rests | 32, and 8 from one peer | 2 epochs |
| A payload | the state of its block, if that rests | 8 from one peer, 2 for a block | 2 epochs |
| A vote or another small message | a state that rests | 2,048, 8 MiB, and 256 from one peer | until states come back |

A block only waits if its proposer has signed it. What is missing is said once with `Event.Need`, and `Event.Lost` says that nobody waits for it any more.

If there is no room, what matters least goes: first what strangers have sent and nobody can place, then what was asked for and can't be placed or is from the validator whose turn it is in the head's chain, then blocks whose chain starts at a known one. Those that can be added now, and those from a search, stay. Among what matters equally little, whoever has sent the most gives something up. So nobody can push out a right block with made-up ones, also not with signed ones from many validators.

One validator can sign as many blocks as it likes that build on nothing known. So only two of each validator wait. What builds on a wrong block is refused, but not remembered, since nobody has checked who made it. A column from the network whose block isn't here isn't checked before the block comes, because anyone can make up a header with cells that fit.

A peer can write any number into a message. The program compares such numbers with its own before it adds anything to them, and tests put the largest ones into every place of every kind of message, request and answer.

A wrong signature says nothing about a block's root, since anyone can put one there. Such a block only goes, and the right one may still come. A block that breaks another rule is remembered as wrong, with all that build on it. A second block of a proposer for the same slot isn't taken from the network, but it is once votes name it.

Votes for a block's payload wait until the execution client has called that payload valid. Without a client, or while it catches up, nobody can say so. Then these votes count for this node's own head, since that goes on with such payloads, too, but they aren't passed on. Until December 28, 2026 they were lost after a slot. On a test network, a node without a client then had another head than all others at the end of one slot in 133.

Votes that come before their block wait for it, at most 4,096 of them for two slots. The verdict on 1,024 of these stays open, 256 of them from one peer, so the network passes them on once the block is there. For those beyond that it is `Ignore` at once. Before, all early votes were ignored: of the messages of a slot whose block came after 3.4 seconds, this node passed on one in five.

### What the other parts see

| Part | Tells the chain | Hears from it |
|---|---|---|
| `libp2p` | `Message`s with `Origin.Gossip` and a number of its own for each | `Event.Judged` with that number: `Accept`, `Ignore` or `Reject`, for `Command.Report` |
| `gossip_rules` | nothing: the chain's task calls the gate, since it needs the store. `Gate.on_partial_header` comes with partial columns | |
| `sync` | the units of `Action.Take` as a `Part`, and single blocks and columns with `Origin.Asked` | `Event.PartDone` for `on_part`. `Added`, `PayloadAdded`, `ColumnAdded`, `Final` for the functions `on_…` of the same names, `Need` for `look_up` and `want`, `Refused` for blocks that are wrong |
| `pools` | nothing | `Event.Accepted` with each message that was right and the `Voters` that the pools take |
| `beacon_api` | messages of our own validators with `Origin.Own` | `Board` for the head, blocks and states, and `Reader` for what is on disk |
| `validator` | through `beacon_api` | through `beacon_api` |

`Event.Added` has the same numbers as `sync.Facts`. A `Part` comes back whole from the unit on that was wrong.

The program implements the services `Chain`, `Work` and `Records` of `beacon_api` with the board, the inbox and the reader. `web.Settings.hosts` has `localhost`, `127.0.0.1`, `[::1]` and what the user adds: an empty list would allow every name, and then a web page could reach the API through a browser on the same machine.

The board publishes the weights and possible heads from the last fork choice together with its view. Before Gloas each block has a single full node. From Gloas the pending block and its empty and full children can have different weights and execution hashes.

For rewards the API follows parent roots to a state on the board or a saved state on disk. It replays the branch on a private copy. Block rewards come from the transition that credits the proposer. Sync rewards count each seat, and epoch rewards use the state just before settlement, including justification and inactivity updates. Missing history gives 404.

The chain feeds accepted blocks to a light client collector and selects updates by the current head. On restart it rebuilds the collector from retained blocks with their states. It can also rebuild a bootstrap for a finalized block from a saved state. Updates are available for the periods the collector has seen.

`Outbox` holds 8,192 events and 64 MiB. If nobody takes them, the newest ones go and are counted. Whoever finds that some are missing looks at the `Board`, which always has the last state of things.

### Views for readers

After each change of the head, the chain puts a new `View` on the board: the blocks since the last final one, which of them are in the head's chain, what is justified and final, and how the execution client is. States are there by the root of their block, as far as the chain has them in memory, and taking one shares its memory. The lock is only held to copy these few things, never during the work on a block.

### States that rest

While nothing is final, the chain keeps the states of the newest 64 blocks and a few older ones (`States that rest` in the section about fork choice says which). It lets the others go after each block and each change of the head, and so does a node that starts again while it goes through its blocks. The board lets go of its handles then, too, or the memory would stay in use.

Whatever needs such a state fails with `fork_choice.RESTING`. That says nothing about the message, so nobody loses score for it. The message is put aside, within the limits of the table above, and `Desk.next_revival` gives the work to one of two tasks beside the chain. It takes the blocks from the disk, applies them on all threads, and gives the state back through a queue. After that, all that was put aside has another try. The second task only works on what the chain needs itself, such as the state of a new head, so that this doesn't wait for what strangers have asked for. In the last eighth of a slot, when free memory goes back to the system, nothing is begun for strangers. If a state can't be made, the log says why, and the next slot is another chance. Whoever finds no share left in an epoch gets one in the next.

- **A block from the network** that needs such a state gets the answer `Ignore` at once, since the network has forgotten it by the time the state is there. Until then nobody knows whether it was that proposer's turn. So neither the execution client nor other peers are asked for anything that belongs to it.
- **Votes** get `Ignore`, too, and count for this node's own head later. The gate only looks at votes for four old blocks of other chains in an epoch, whatever their number.
- **The head.** If the new head's state rests, the last head stays until the state is there. Blocks of our own build on that meanwhile.
- **A search** waits for the state. If the epoch has no share left, it hears that the chain isn't ready, and nobody is blamed.
- **The end.** The chain takes every revival back before it ends. One that is under way stops at the next block or epoch.
- **The Beacon API** knows the root and the slot of each state, also of those that rest, and answers 404 to all other questions about them, as our client in Rattle does. Lodestar makes such a state again for whoever asks. That is kinder, but then a reader of the API can make the node work.

`beacon_fork_choice_states` and `beacon_states_made_again_total` among the metrics say how many states are in memory and how many were made again.

In a private network with slots of 2 seconds, one of two nodes was away for 44 epochs, so nothing was final for 50. The other one made all blocks of its 217 turns, and had at most 70 states in memory for up to 258 blocks. The one that came back had the same head 7 slots after its start, also with 70 states, and 40 slots after its start epoch 50 was final. Both then had 17 blocks and as many states. No state had to be made again there, as nobody built on old blocks. Tests do that, also with all tasks of the chain.

### Ahead of time

When nothing else is to do, the chain works for blocks that are still to come. It adds up the keys of the committees that vote in this slot, since the next block has their votes. In the last quarter of an epoch's last slot, it makes the state of the next epoch. If the head is more than four epochs behind the clock, it does neither, since going through many epochs would hold up everything else for minutes.

If messages leave no time for that, the state of the next epoch is made in the last tenth of the slot all the same, before more votes are taken (`Desk.step_epoch`). And if the last block of an epoch comes after its end, all of it was made for the wrong head. Then the state of the epoch that has begun is made once more as soon as that block is the head, also before votes: the first vote or duty that asks for it would make it on one thread. While a node is more than an epoch behind, it does none of this, since its head moves on before anybody asks.

All public keys become points before the chain starts (`Context.learn_saved_keys_parallel`), so no block waits for them. Those that an earlier start has left on disk take almost no time. They are read while another thread reads the state, and as nearly all keys are missing then, all threads write them to their places in the table at once.

### The execution client

A block or payload goes to the execution client as soon as its signature and hash are right, and the state transition runs meanwhile. The chain doesn't wait for the answer: without it, the block counts as optimistic. The answer comes later through the inbox. If the payload is invalid, its branch goes.

The program holds three links to it: one for the chain, one for new blocks, and one for [the blobs of new blocks](#columns-that-the-node-makes-itself). So a payload that takes long to check costs no block, and many blobs hold up neither.

Payloads are asked about one after the other. Of the choices of a head only the newest is sent. A client following from genesis may need every parent. While it gives verdicts, a search pauses between units when the queue is half full by count or bytes. It resumes once the client has taken the waiting payloads and the latest choice of head. Live messages still get through.

If a call fails, it is tried again after 0.25 seconds, then twice as long up to 8 seconds. That is never a verdict. Once the client answers again, it gets the last 64 optimistic payloads of the head's chain again, the oldest first.

### The safe block

The execution client hears of three blocks: the head, the final one and a safe one. For that, the specs ask for the block that the [fast confirmation rule](#fast-confirmation) has confirmed. Clients differ in this: Nimbus and ethlambda do it by default, five others only if the user wants it, and else they name the justified block (Prysm the one that would be justified by now). Here it is on, and `--fast-confirmation false` turns it off. Then the justified block is the safe one, as before.

The chain's task runs the rule once in each slot, after the votes of the last slot are counted. It has to be done before attesters vote, since only votes of past slots may count. If the task has blocks to add until then, this slot goes without it: nothing waits for the rule, and the block that was confirmed before stays. What the rule needs is made ahead of time, in pieces of about 10 ms, in the last quarter of a slot and only while nothing else is to do.

- The event `fast_confirmation` says once in a slot which block is confirmed, if anybody listens to `/eth/v1/events`. The execution client gets a new safe block with the next choice of a head, or by itself if only the safe block has changed.
- The safe block is always in the chain of the head that is sent with it, since execution clients refuse others. If the confirmed one is on another branch, or no longer known, the final one takes its place.
- If the head is more than an epoch behind the clock, only what is final is safe.
- The root of the confirmed block is on disk. After a start, the node goes on from there if the head still builds on it and less than two epochs have passed.
- `CONFIRMATION_BYZANTINE_THRESHOLD`, the part of the balance that is taken for dishonest, comes from the network's settings. More than 100 percent is refused. The specs allow 25 at most, so the node notes it if there is more.

### What is on disk, and how a node starts again

The chain writes a journal: each block, payload and verdict with the time at which it counted, and the votes and slashings from the network that did. It is one of the store's named values. So it is replaced as a whole, after the blocks that it names are on disk. When something is final, the journal loses what is older, together with the new final checkpoint. Votes that a block brings again are dropped, too. If only votes are new, it is written every 2 seconds at most.

It has at most 512 KiB of votes, 256 KiB of blocks and 128 KiB of slashings. If there are more votes, the oldest go. If there are more blocks, which takes about five hours without finality, the older half goes, and those blocks count from their slot on.

A node that starts again takes the newest final state on disk, applies the final blocks after it, and then lives through the journal with the times that it has. So blocks that were late are late again, and votes count when they did. That gives the head that the node had when it wrote the journal. If the journal can't be read, the node says so and starts with the blocks alone.

The state on disk is the one of the checkpoint: that at the first slot of its epoch, also if the checkpoint's block is older. With the block's own state, fork choice would call the epoch before final, and refuse the blocks after it. If the two are of different forks, the next checkpoint's state is taken.

**What a start trusts.** The node checked each block before it wrote it down, so a start doesn't check signatures again. It doesn't work out the root of each new state either, which each block names. What matters is that the disk gives back what was written:

- Every record and every state has a checksum. A block's hash has to be its name, and the root of the first state, too, so neither can be another one.
- The states in between follow from the first one and the blocks. In the end, the last state of each branch in memory is hashed, and has to have the root that its block names. A mistake in a state is still in those that are built on it, so this covers them all. A state that rests and is made again has all its roots worked out then.
- If one of them is different, a line says so, and the start begins anew and works out all roots. That happens if an older version of this program had taken a wrong block for right. The block is left out then, with those that build on it.
- If the newest state is damaged or missing, a line says so, and the one of the final checkpoint before it is taken. The folder has both.

This is no protection against somebody who can write into the folder: they could put in a chain of their own, with states and all. The checksum isn't a secret, and nobody signs the files. Whoever fears that has to start from a checkpoint in an empty folder.

`beacon replay fast` with the folder of 133 blocks of Hoodi after its last final state, on an EPYC 7B12 with 32 threads on 16 cores, until the chain's part of the node runs. The network and the other parts aren't in these times. The first column is from another day, at a load of about 3. For the other two, the programs from before and after took turns, six times each, at a load of 5.5 to 6.7 with 12 threads and 3.2 to 5.4 with one:

| Threads | All roots worked out | One root, one thread reads | Now |
|---|---|---|---|
| 12 | 6.0 to 6.9 s, the first one 8.7 | 3.7 to 3.8 s | 2.5 to 2.7 s |
| 1 | 8.1 s | 7.0 to 7.4 s | 6.7 to 7.2 s |

With 12 threads, getting the state of 236 MiB back takes 0.5 s, hashing it once 0.3, entering the keys 0.1, the blocks 1.6, and the look at the last states 3 ms. Of the 1.6 s, the first block takes 0.3, since nothing is known of its epoch yet, the four ends of epochs together 0.4 to 0.5, and each other block 6 to 7 ms.

Most of what is left for the state goes into memory that the system hands out page by page. With `GLIBC_TUNABLES=glibc.malloc.hugetlb=1` in its environment, glibc asks for pages of 2 MiB. In four pairs of runs with 12 threads at another time, when the same machine was slower, a start took 3.1 to 3.3 s with it and 3.4 to 4.1 s without. The program doesn't set that itself.

### The network, and a node that follows a chain

Three more tasks stand between the network and the chain:

    libp2p.node (sockets) ──> Front ──> Inbox of the chain
              ▲                 │ ▲
              │                 │ └── Outbox of the chain
              │                 ├──> Server: what peers ask for that is on disk
              └── commands ─────┴──> Finder: discv5, which other nodes there are

The `Front` has the peers, `sync.Sync` and the topics. It touches neither a socket nor a clock, so tests can be the network, the peers and the chain. It says hello with a status, asks for metadata, and leaves those who don't say theirs in 15 seconds, are on another network or chain, or have made too many mistakes. How long a node is left alone after that depends on the reason: a minute if it went without a word, five if it had no room or said nothing of use, ten if it was being stopped or asked for far too much, two hours if it is of another network or has banned this node, and a day if it is on another chain.

A peer is asked for its status once a minute. In between, only gossip says that there is something new. If none comes and the head is late, that isn't enough: a minute is five slots of 12 s, or ten of 6 s, and the statuses of the last minute say that nothing is missing. So once two slots in a row have no block and half of the second is over, the four peers whose statuses are the oldest are asked early, and none within five seconds of its last one, since others answer five in 15 seconds. If they have nothing newer either, the next four are asked after 10, 20 and 40 seconds (12, 24 and 48 with slots of 12 s), and then nobody is before it is due. A new head begins this anew. So a chain that stands still for all costs up to 16 questions more for each head, and the node says all the time that it is synced. If peers get further only after that, it can take a minute to find out.

In private networks with slots of 2 s, one node was built so that it follows no topic, was away for two epochs and came back. In three runs before this it was 13 to 14 slots behind on average and 30 at most, and nearly always said that it was synced. In three with it, it was 1.1 to 1.2 behind on average and 3 at most. With gossip, there was no difference.

| What | Most |
|---|---|
| Peers | the target and a quarter more |
| Of these, peers that the node has chosen itself | at least a fifth of the target, as long as it knows enough nodes |
| Connections that are being made | 16 |
| Peers that are asked for their status early, if the head is late | 4 at once, at least 5 s after their last one, and four rounds for each head |
| Nodes that are remembered | 4,096, 8 of them at an address and 64 in a network. One goes that others have only named, before one that has answered, and that before one that was a peer. Every second call is for one that isn't only named |
| Messages that wait for the chain's word | 32,768 |
| Pings, statuses and metadata for one peer | four times the quota of `libp2p.reqresp`, then a refusal, and a goodbye once it is half a minute ahead |
| Answers from the disk at the same time | 512, which take turns by their peers. If there are more, the peer with the most gives one up |
| Bytes of one answer that are on their way | 256 KiB, or one chunk |
| Lines in a slot about wrong messages, wrong blocks and peers | 3, 8 and 8, and one with the number of others |

The `Server` sends the next chunks of an answer when the network says that the peer has taken the last ones. In a test, a peer that takes 150 KB in a second gets all of 128 blocks of 100 KB. The test fails if that takes a tenth and a second longer than the peer needs. How much a peer may ask for in a time follows the quotas of `libp2p.reqresp`. Each request counts, also one that finds nothing, and whoever is ahead by more than ten seconds is refused.

A first start needs the state of a node that the user trusts (`--checkpoint-sync-url`). `sync.check_start` looks whether the state, its block, the network and the age fit. A block that the user names with `--wss-checkpoint` has to be in the state's past: one that is later can't be checked yet, so the node doesn't start. After that, the folder is enough. Its search begins at the last final block, not at the oldest one on disk: peers would seem to be on another chain otherwise, and the node had no peers at all until that was put right.

A signal to stop ends the node in order. The program takes signals before it starts any thread, since the system may give a signal to any thread that hasn't put it off. A thread without that ends the program at once, which this one survives, but peers hear no goodbye.

On Hoodi, with TCP and QUIC, a target of 40 peers and no execution client, on an EPYC 7B12 with six threads at the lowest priority beside other programs, at a load of 15 to 30:

| | |
|---|---|
| First start: the state of 236 MiB comes / the node runs | 51 s / 94 s |
| From 96 slots behind to the head | 7 slots |
| Heads that were those of a public node at the end of the slot | in four runs 56 of 56, in a fifth 55 of 56: it began two slots behind |
| From the arrival of a block to the event that names it as the new head, 63 slots | 59 ms, at most 187 |
| Start from the disk, with the keys kept there and 256 blocks to go through | 20.5 s |
| Peers a slot after that | 31 |
| From the signal to the end | 2 s |
| Most memory in twelve minutes | 2.9 GB |

Since then the node drops states and checks a block's signatures while it applies the block. On December 29, 2026 it followed Hoodi for an hour in the same way on the same kind of machine, but with less beside it, a load of 0.4 to 11 and 4 in the middle. So only the memory can be compared, not the times:

| | |
|---|---|
| From the arrival of a block to the same event as above, 310 blocks | 12 ms, nine in ten within 15, at most 21 |
| Heads that were those of a public node at the end of the slot | 305 of 305 |
| Memory after 2 minutes / 30 / 62 | 1.4 GB / 1.6 / 1.7 |
| Most memory | 2.1 GB, for a moment when a state was stored as a difference from the last one that is whole |
| States in memory, with up to 91 blocks | 61 to 66 |

In this hour free memory didn't go back to the system yet. With that, in a further half hour beside all own tests and two private networks, the node had 1.2 to 1.35 GB, and 1.5 at most. 155 of 155 heads were right, and a block took 13 ms.

Payloads are unchecked in these runs, since there was no execution client. Nobody has measured yet how it does beside other clients on the same machine at the same time.

On orb-devnet-1, a public test network with all forks up to Izar from the start, whose blocks and votes have post-quantum signatures, it ran for 67 minutes on December 28, 2026. It had TCP and QUIC, a target of 40 peers, neither an execution client nor validators, and ten threads at the lowest priority on the same kind of machine, beside other programs that made a load of 13 to 53, 26 in the middle:

| | |
|---|---|
| First start: the state of 10 MiB comes / the node runs | 3.5 s / 5.3 s |
| From 73 slots behind to the head | two slots |
| Blocks that the network has and this node refused | none of 323 |
| Heads that were those of a node of eth-cl-rattle on the same machine, at the end of the slot | 328 of 329 |
| Heads that were those of the network's public node, at the end of every second slot | 164 of 165 |
| From the arrival of a block to the event that names it as the new head | half within 30 ms, 90% within 73, 99% within 170, the first one 1.9 s |
| Single votes | 79,034 right, none wrong. 1,258 of them waited for their block |
| Votes on payloads by their committee | 9,648 right, none wrong. 61 of them waited for their block |
| Peers at the end of ten epochs, on average | 10 of Prysm, 10 of Lighthouse, 9 of Silver, 9 of Lodestar, 8 of Teku, 2 of Erigon, 1 each of Nimbus, Grandine, ethlambda and eth-cl-rattle, and 1 that didn't say |
| Processor time | 13% of one core |
| Most memory | 331 MiB. It was 245 after six minutes and still rose at the end. [Why it did, and where it ends now](#where-the-memory-goes-and-where-it-ends) |

An equal head means an equal state, since a block names the root of its state and the node checks it. In one of the two slots with another head, the public node stayed on the block before one that later lost. In the other, the slot was over between the two looks, and both nodes went back to the block before when the slot's votes counted, this one 27 ms into the next slot and the other one 29.

The line about a slot is written when the next one begins, before the votes of the slot count. So the node also says when the head goes to another branch, and when that was. In a second run of 23 minutes, 113 of 115 heads were those of the other node. The two others are blocks that came after 2.94 and 2.85 seconds here, and that the other node named after 3.29 and 3.37. Three seconds are the limit for the bonus of a block that comes on time, so for the rest of those slots this node had them as the head and the other one didn't. Both blocks lost.

#### With an execution client, from the first slot on

Later that day the node ran in the same network with [eth-rattle](https://github.com/alt-research/eth-rattle) as its execution client on the same machine. Both began with the network's first state and nothing else, and there were no validators. The node had TCP and QUIC, a target of 40 peers, and eight threads at the lowest priority. While it was at the head, other programs made a load of 1 to 18, 7 in the middle.

| | |
|---|---|
| From slot 0 to the head, 2,590 slots | 135 s, 19 slots a second |
| At the head after that | 61 minutes, 308 slots |
| Blocks, payloads and votes that were refused | none |
| Heads that were those of the network's public node, 0.6 s before the end of each slot | 307 of 307 |
| From the arrival of a block to the event that names it as the new head | half within 21 ms, 90% within 32, 99% within 50, all within 70 |
| From when a block and its payload were both there to the execution client's word on it | half within 42 ms, 90% within 69, 99% within 99, all within 125 |
| Processor time of the node / of the execution client | 11% / 16% of one core |
| Memory of the node | 390 MiB at most on the way to the head, then 160. From the 25th minute on 230 to 280 |

What limits the way to the head is the execution client. It takes one payload after the other, 41 ms for each, and saves its state now and then, which makes 109 of 126 seconds together. No thread of the node was busy for more than 18% of the time.

38 payloads came before their block and had to wait for it. A payload with blobs also waits for its columns: 49 of 290 went into fork choice more than 120 ms after the later one of block and payload had come, the last one 841 ms after it. Of these, 47 are still in the chain, and all 47 had blobs.

In 33 minutes after that hour, in which the program was started anew twice, 159 of 163 heads were those of the public node, which is one of Prysm. One was missed because the program was just starting. In the three others, blocks had come after 3.2 to 5.7 seconds, too late for the bonus:

- In slot 3036 this node took the late block of that slot, which wasn't built on the late one before it. No vote for either counted yet, as far as later blocks show, and then the greater root decides. In the next slot 250 of 256 votes were for the older one, and this node went back to it 70 ms into that slot.
- The block of slot 3097 was built on the public node's head and stayed in the chain. The public node named it one slot later than this one.
- The block of slot 3098 came in time here, after 2.66 seconds, and was built on the block before 3097. Its bonus is worth 102 votes, and 3097 had 39. Then 204 of 256 votes were for 3097, and this node went back 75 ms into the next slot.

So two of the three blocks that only this node named lost, and one stayed. By its source, Prysm leaves its head where it is when a block comes late and it makes the next one itself. We don't know if that was the reason here.

Six times in that hour the node sent a node of Teku away, because requests of it could not be read. The last one was a ping each time. We looked closer in a later run: nothing of these requests had come. Teku had acknowledged the answer on the protocol, sent nothing after it, and closed the stream in the normal way five seconds later. Now a request that ends too early counts as one point and not as ten, and at twenty a peer has to go.

Killed with SIGKILL and started again at once, the node was at the head within four seconds. When it had been away for two minutes, it was there again seven seconds after its start, 11 slots further on. While the execution client was dead for a minute, the node followed the chain with unchecked payloads. One second after the client answered again, all of them were checked.

#### Where the memory goes, and where it ends

The first run had 331 MiB after an hour, and it still rose. So a small library took samples of what is allocated and by whom, about one for each 64 KiB, in one run before the corrections and one after. MiB after 16 minutes at the head:

| | Before | After | Where it ends |
|---|---|---|---|
| Bytes for peers that wait to be sent | 79.1 | 1.1 | 512 MiB of responses for all peers together, and 32 MiB for one, where one more chunk may come on top. As much of gossip for one |
| Bytes of gossip that peers have begun to send | 53.2 | 4.5 | 128 MiB for all, 12 for one |
| Votes and other messages of 2 to 4 KB | 27.1 | 21.2 | The pool has the votes of this epoch and the last one, and 256 MiB of them at most |
| States of the blocks since the last final one, with their registry and trees | 24.4 | 22.7 | With finality, at three to four epochs. Without it, those of the newest 64 blocks and a few older ones stay ([more](#states-that-rest)) |
| The chain's queues, blocks and payloads | 29.4 | 26.2 | Each queue has its limit, see above |
| Curve points for blobs | 8.9 | 8.7 | Always the same |
| Validators' keys as points | 6.0 | 6.0 | One for each validator |
| QUIC and TLS | 9.5 | 8.8 | With the number of peers |
| Fork choice, what is on disk, seen messages, other nodes | 4.4 | 5.0 | Two epochs, 1,000,000 messages, 4,096 nodes, and 130 bytes for each block on disk |
| All | 242.2 | 104.3 | |

Three things made the memory rise:

- A buffer kept the room of the longest message that ever went through it, for each peer in both directions. With blocks of 0.6 MB that came to 130 MiB, and it would have got worse with peers that send long messages on purpose. Now a buffer with more than 64 KiB gives back what it doesn't need once less than a quarter is in use. Each connection looks at that every 700 ms.
- Votes with signatures of their own take 2 to 4 KB each. They come and go with the epochs, so their number has an end, but a limit in bytes was missing.
- The allocator kept what was freed. After 16 minutes the system counted 361 MiB for the 250 that were in use. In the last eighth of each slot, the task that looks for nodes now gives that back to the system. Before that, votes on payloads are due and the next epoch's state is made, which would have to wait for it. It takes 4 to 7 ms in this network, and up to 50 ms in saved blocks of Hoodi with its 1.7 million validators, where nothing waits for this task. With these blocks the most memory went from 2.1 to 1.8 GiB, while the time from a block to the new head stayed the same.

In the 61 minutes above, what was in use went up and down between 109 and 142 MiB with each epoch from the 13th minute on, since the votes of an epoch go all at once. What the system counts is about 100 MiB more: pieces of pages between things that are in use, the program itself, and what was freed since the last slot. Over the last 35 minutes its lowest value in each epoch stayed between 226 and 233 MiB.

### What validators ask, and blocks of their own

`beacon node` is the same program with the servers for the Beacon API and the metrics (`beacon follow` is its old name and does the same). A request never waits for the chain's thread to be free, but where only the chain can say something:

At `/metrics`, `beacon_sync_distance` counts slots from the head to the local clock, even when all peers have the same head. Check it alongside `beacon_head_slot` and `beacon_finalized_epoch`. Each inbox lane exposes its queue length and bytes as `beacon_inbox_messages` and `beacon_inbox_bytes`. The counters `beacon_inbox_lost_total` per lane and `beacon_outbox_lost_total` for the whole outbox count dropped messages and events since startup.

| Asked for | Who answers |
|---|---|
| The head, blocks, votes to sign | The `Board`: a list of the newest blocks and states that the chain puts up after each change |
| States of a slot without a block, duties | `Moved`: states that were moved on to a slot, of which the last few stay |
| Votes, signatures and blocks that are handed in | The chain, as with messages of peers: they go through the same checks. The one who asks hears whether it was taken, known, refused or not usable yet |
| A block to sign | The `Kitchen` |

From a third of a slot before each slot on, the kitchen moves the head's state on to it. If the proposer is one that has said who gets its fees, it has the execution client build. When the validator asks, only the votes have to be chosen and the payload has to be fetched. If the head has changed since, it begins again. The client gets at least half a second, or a twentieth of a slot if slots are short. Once the kitchen works for the next slot, a request for the current one is refused: its block would come too late, and the next one would lose its payload.

A signed block goes to the chain first. It is published as soon as the checks for gossip are done, and its columns follow, since they take longer to make. With `broadcast_validation=consensus`, nothing goes out before the block is in the chain. The answer is 202 if a block went out and this node can't use it.

The chain's news go through one more task, the keeper: it puts votes and other messages that were checked into the pools, and tells those who listen to `/eth/v1/events`.

What clients of the API can ask for has its limits. Fee recipients and subnets count only for validators that the head's state has. A list of validators names each one once, however often a request repeats it. The sync committee is put in order once per request, not looked through for each signature. A block can be asked for from half a second before its slot on, and only with the proposer's reveal or with the words that skip it. From Gloas on, validators name who gets their fees only in their signed preferences, so those count as well once they were checked: else payloads would be ordered only when the block is asked for, which cost 100 ms per block in the private network.

A node that has had all that its peers have, and then loses all of them, goes on answering its validators. Nobody says then that there is more, and a network in which every node waited for the others would stand still.

#### Blobs from columns

Since Fulu, nobody sends blobs as such, and a node keeps columns: one cell of each blob in each of 128 columns. The first 64 cells are the blob, and any 64 are enough to get the others back. So `/eth/v1/beacon/blobs/BLOCK` answers as long as the node has any 64 of the block's columns. With the first 64 it only puts the cells together. With others it works out the missing ones, without the proofs that the network needs, since those take most of the time.

`versioned_hashes` asks for single blobs. They come in the order of the block, each once, and a hash that isn't the block's is left out. Only blobs that are asked for are worked out, one after the other, so that a proposer who needs the same numbers waits for one blob at most.

| | Answer |
|---|---|
| The block has no blobs, or none of these | 200 with an empty list |
| Fewer than 64 columns are here | 404. It says how many there are, and which option makes the node keep more |
| The columns are older than what nodes keep, or the block is from before Fulu | 404 with these words. From before Fulu, this node keeps no blobs |
| The block's payload hasn't come, from Gloas on | 404 with these words |
| The block is from before Deneb | 400 |

A column on disk that is damaged, or isn't the one that its name says, counts as missing. If the block has just come and its columns are still on their way to the disk, the request waits for them for half a second at most.

The older `/eth/v1/beacon/blob_sidecars/BLOCK` isn't in the specs any more, but rollups and explorers still ask for it. It gives the same blobs with a proof for each, which is made for the answer. From Gloas on, it is 400 and names the other request: the commitments are in the bid there, and the sidecar has no place for a proof of that.

#### Columns that the node makes itself

A node that keeps many columns needn't get all of them from others. Since December 29, 2026 it has two more ways:

- **Its execution client has the blobs.** Most transactions with blobs are in every client's pool before a block takes them, together with the proofs of all cells. So as soon as a block is known and only its columns are missing, `engine_getBlobsV2` is asked for its blobs. Only the cells are left to work out, 4 ms for a blob. It answers with all blobs or with none. If it has none, the question comes again after a second, and once more.
- **Half of the columns are here.** Any 64 are enough for the others. The cells come quickly, but the proofs that others need take a third of a second for each blob. So the node waits for the rest first, for a part of a slot between 6.67 and 10 percent that it draws by lot: mostly they still come, and those nodes that begin later have less to send.

```
block, columns ──> Desk (step_mill) ──> Fetch ───> run_fetches ──> the execution client
                     ▲         │                        │
                     │         └──────> Repair ──> run_repairs ──> 64 columns from the disk
                     └────── Batch: columns in SSZ ─────┘
```

A block waits for no more than half of its columns, since the node can make the others. Prysm and Grandine do the same. A search already took any half from a peer when nobody had more. But the chain then went on waiting for all of them, so such a block never came in. Now it does.

Two tasks beside the chain's do the work, and each has one block at a time, the newest first. For a new block, the cells are worked out on half of the threads, at most 8, and for an old one on one. The numbers for that are loaded when they are needed first, which takes 2.2 s once. The task for repairs reads its 64 columns from the disk, so they were checked before, and checks nothing again. What comes from the execution client isn't checked either: the specs say so, since the client has done it before a transaction came into its pool. Before Gloas the proposer's header and the proof of the commitments come from the block, after it a column only names the block.

What was made goes to the chain as if it had come from the network and was right: it counts for the block, goes to disk, and others can ask for it. Then it is sent on, but only for blocks of the last two slots, and only what hasn't come from others by then: the first 16 a quarter of a second after they were made, and 16 more every 50 ms. Each node begins at another one, so that they don't all send the same. The gate of the gossip rules keeps a note of those that were sent, so the same column from the network isn't passed on as well. If one comes from the network while the same one waits to be sent, both are compared. If they are equal, it is right without a check, and is passed on instead.

A block costs at most three questions and three repairs, four seconds apart if there weren't enough columns on disk. Only blocks that are in the chain, or wait for nothing but their columns, are worth any. So nobody can cause work with columns of made-up blocks. `--disable-get-blobs true` leaves out the questions, like the option of the same name in Lighthouse. `--withhold-columns COUNT` keeps so many columns of the node's own blocks to itself, so that tests can see what others do without them. Blocks that the execution client has refused get none. `beacon_engine_getBlobsV2_requests_total`, `beacon_reconstructions_total` and five more among the metrics say how often each of the two helped, and how many columns this node sent.

In slots of 12 s, the wait is 0.8 to 1.2 s. Then the work begins, which `speed columns` measures. One run for each number of blobs, on an EPYC 7B12 with 32 threads on 16 cores, at a load of about 6 from other programs, at the lowest priority and with 10 threads, so with five blobs at a time at most:

| Blobs | One at a time | Five at a time | Most memory, beside 5 MiB of the setup |
|---|---|---|---|
| 6 | 3.1 s | 0.8 s | 11 MiB |
| 21 | 8.1 s | 1.9 s | 15 MiB |
| 72 | 27.6 s | 6.2 s | 27 MiB |

Other tasks hardly noticed. One that checked signatures beside it needed 1.3 to 1.7 ms for one instead of 1.2 to 1.4, and 14 to 21 ms for 128 on all threads instead of 9 to 14 (medians). The chain's own task only hands out the work and takes what comes of it. In a private network with slots of 2 s, one of two nodes gave only half of the columns of its blocks. The other one made the rest of 30 blocks, 1,856 columns in 18.5 s of work, and all blocks and votes came in time.

What is left: a column that comes before its block doesn't ask the client yet, only the block does. `engine_getBlobsV3`, which can also give some of the blobs, isn't used. Blocks before Fulu have no columns, so all this begins there.

#### Gaps of final blocks

Fork choice forgets a block once a later one is final. A node that catches up gets thousands of blocks in a few minutes, and most of them are final before the repair of their columns has its turn. If it is stopped, it forgets what it wanted to repair as well. Until December 29, 2026 these blocks kept their gaps for good, and so did a node whose folder was made with fewer columns.

The disk knows what is missing. So the task for repairs also goes down the final chain (`apps/beacon/gaps.blood`), from its newest block to the oldest whose columns are kept, and makes what a block lacks if it has 64 columns. The walk begins anew with each start of the node. After that, only what has become final since is looked at, before the rest of the older ones, and at last older blocks that were filled in below the first one. Each block has one attempt in each walk. So one that can't be made whole, because its columns aren't the cells of blobs, is named in the log and passed by.

`Reader.next_gap` finds the blocks. It reads nothing from the disk: which columns a block has is in the index of a pack, or in memory for what came later. A block without columns either has no blobs or lacks them all, and then there is nothing to make them of here (the next section is about those). With each call it looks at the slots of one file at most, since it holds up all who read meanwhile. A walk over 4,096 blocks without gaps takes 64 calls. In files that aren't packed yet, that is 3 to 4 ms in all and 0.08 ms for the longest call. In packs it is 0.12 ms.

All else goes first:

- The chain asks for the next block only while its head is less than an epoch behind, no block in fork choice waits for a repair, and the disk has written all that it was given.
- One block at a time, one blob at a time, on one thread. A block of 6 blobs takes 2.4 s then, one of 21 blobs 8.4 s and one of 72 blobs 30 s. If a newer block needs columns meanwhile, the old one waits after the blob that is being worked on, and then goes on where it was.
- What was made goes to the disk only. It isn't sent on, since others ignore columns of final slots there. Peers can ask for it as for any other column.

A column that is found damaged when it is read counts as missing, so it is made again, and with it the file can be packed.

A folder in which every block has only half of the columns takes long: the blocks of a day, with 21 blobs each, keep one thread busy for 17 hours. That is so if a node that had kept 64 columns is told to keep all.

What was made late goes into a new log beside the pack of its slots. Then both become one new pack, which writes the whole file again, however little came. With six blobs in each block, a file has 99 MiB. The repairs of a file come one right after another, so its log rests only when they are done: 20 gaps in one file cost one new pack, 15 MiB that were made and 99 MiB that are written. A gap in each of seven files costs seven. All at once, they took 3.2 s on a network disk for 695 MiB, and nothing else can be stored meanwhile. So only one pack is written again with each tidying, which comes with each new finality, and that takes 0.45 s here (`speed gaps`).

`beacon_final_blocks_repaired_total` counts these blocks. `beacon_reconstructed_blobs_total` counts all blobs that were worked out, so together with the milliseconds it says how long one takes.

#### Final blocks with less than half

Nothing can be made of fewer than 64 columns, so the others have to come from peers. That is so for all old blocks if a node is told to keep more columns than before, and for single ones if files are damaged or gone. A node that keeps fewer than 64 can't make any, so it needs its own from others whenever one is missing. Until December 29, 2026 nobody asked for them.

```
                 Seek                     Sought                    ColumnsByRoot
run_repairs <──────────── Desk (chain) ────────────> Front (peers) ───────────────> a peer
     │  ▲                 ▲    │  ▲                    │   ▲                          │
     │  └──── Sift ───────┼────┘  └──── Haul ──────────┘   └──────── columns ─────────┘
     └─── right columns ──┘                 at the end: FilledUp
```

- **Which blocks** (`apps/beacon/lacking.blood`). The task for repairs has a second walk for them, at most 64 slots and 8 blocks at a time, whose missing columns have 16 MiB at most. One block always fits. It goes from the newest final block to the oldest whose columns others have to keep, counted from the current slot. A block without any column is read from the disk, which says whether it has blobs. From Gloas on, it is passed by if its payload isn't here.
- **Whom to ask** (`apps/beacon/filling.blood`). Peers that keep some of the missing columns by what they say of themselves, and have blocks from so far back. Of those that are free, the next request goes to the one that was asked for the least so far. A node that keeps at least 64 only asks for as many as half of all needs, and makes the rest. That is less for others to send, and more work here.
- **What is right.** The columns go to the task for repairs, which has the block on disk. The root and the slot have to be the block's, and until Gloas also the signature in the header, which the root doesn't cover, and the proof that the commitments are in the block. There have to be as many cells as blobs, and all proofs are checked. What is right goes to the disk and isn't sent on.

All else goes first. The front only asks while the node has all that its peers have and searches for nothing, and not in the first 40 % of a slot. If the node falls behind, all these requests are stopped, and they count for nothing. The same happens to the one at a peer from which the search wants columns, since a peer answers two such requests at a time. The task gets a haul or a walk only while no block in fork choice waits for a repair.

At most 4 requests are open, one for each peer, for 4 MiB each and 16 MiB in all with what isn't checked yet. If the first column of all is larger than that, it is asked for alone. An answer has 30 s. After a failure a peer rests for 10 s, then 20 s, and after the third it is left out for these blocks.

It ends like this:

- A peer isn't asked twice for the same column of a block, unless its answer was cut off or it was busy. If nobody is left who may have more, and at least two slots have passed, the block is given up for now.
- If nothing came for any of up to 8 blocks, the next ones wait for one slot, then two, four and eight.
- After the last block there is a rest of a slot, and then only what has become final since is looked at. If some blocks were given up, the whole walk begins again after one epoch, and then after two, four and eight. After that, only a new start looks at them again.

Nothing of this is on disk but the columns. A node that is stopped begins with what is still missing.

Whoever sends a column that wasn't asked for, can't be read or is wrong gets the same fault as in the search, so the second time it has to go. An answer that is cut off or refused is a small fault. One without the columns is none: an honest peer may lack them, too, as this node does. If the block can't be read here, nobody is blamed.

In a private network, a node that had kept 8 columns came back with 128. It got what it needed of 39 blocks within five slots, and making the others kept one thread busy for 53 to 55 s ([more](PRIVATE_NET.md#with-blobs)).

`beacon_final_columns_fetched_total` counts these columns, and `beacon_final_blocks_without_columns_total` how often a block was given up. A line in the log says what came for each few blocks.

#### Blocks from before the start

A node that starts from a checkpoint has nothing from before it. The specs want it to get the blocks that every node keeps, five months of them on mainnet, and to look at the roots and at the signatures of the proposers. [`pkg/sync`](#backward) decides whom to ask for what. The node does the rest (`apps/beacon/older.blood` and `past.blood`):

- **When it asks.** Not while it is behind or looks for something newer, and in each slot only from 40 to 90 % of it, so that the slot's own block, votes and columns have the network for themselves. Votes for blocks that don't exist could keep it looking for ever. So if its head is near, older blocks have every fourth slot in any case.
- **What it checks.** A root says for sure that a block is the right one, but not who signed it. So one task of its own checks the signatures of all proposers of a part together, and one by one only if that fails, with the keys of the newest state: each state has all validators from before. From Gloas on, it checks that a payload is the one that the block has announced, works out its hash again, and looks at its signature. If a builder has gone since, or another one has its place, nobody can say who signed, and then the payload counts by its hash alone. Columns have to belong to their block and fit its blobs. The chain's task and its fork choice never hear of any of this.
- **What no node can check.** Izar takes the old keys of validators away. A node whose state is from after that can't check signatures from before it. The roots still say that the blocks are right.
- **How it writes.** The newest block goes first, in pieces of 4 MiB at most, but for a single block that is larger. The next piece only goes to the task at the disk once the last one is there. So a new block waits for one of them at most. Final windows are packed one at a time, while nothing else is to be written.
- **What it says of itself.** After each part, a record on disk names the oldest block with all that belongs to it. It is written after the blocks, and before the first of them, so it never says too much. The `earliest_available_slot` in the node's status follows it down, and goes up again when blocks get too old and are removed. Answers to peers have nothing from before that slot.
- **After a stop** it goes on from the record. A folder without one, such as those of earlier versions, has all from the second block of its final chain on. The first one came as a checkpoint, without its columns and its payload. From Gloas on, only the next block says whether that payload counts, so the work begins once one is final.

If nobody has the columns that this node keeps, but others together have half of all, it takes these. If it keeps fewer than that itself, it makes its own from them and stores them too. If it keeps more, the [task for gaps](#gaps-of-final-blocks) does that later.

`--backfill false` turns this off. Then the node says that it has blocks from its start on, or from where it had got to.

**In a private network** with columns and the forks to Gloas and Heze, a node started from another one's checkpoint and got everything back to genesis. A folder that an earlier version had made went on, too: for all 344 slots, both nodes gave the same blocks, headers, roots, payloads and blobs in the API. Another node was killed twelve times with SIGKILL before it had everything. It went on from its record, and ended with the same 200 blocks, headers, roots and blobs. After twelve quick starts from one address, though, the others let the node in again only after more than a minute.

**On Hoodi**, on December 29, 2026, two nodes started at the same moment beside each other for 15 minutes, each with six threads at a low priority and no execution client. Only one of them got older blocks:

| | with older blocks | without |
|---|---|---|
| Older slots that came after the head was there | 19,456 in 13 minutes, about 25 in a second | |
| From the arrival of a new block to the event that names it as the head, 66 blocks: median / nine in ten / most | 19 / 23 / 34 ms | 17 / 24 / 36 ms |
| Most memory | 1.59 GB | 1.60 GB |
| CPU time | 834 s | 422 s |
| On disk | 3.1 GB | 0.25 GB |

Of 32 slots spread over the first 5,800 of them, a public node had the same roots in 30, and the other two were empty for both. At this pace and size, all blocks that Hoodi's nodes keep would take about half a day. The blocks and payloads would need some 16 GB, and the columns of the last 18 days, as many as a node keeps by default, another 17 GB. These are estimates from this run, which covered not quite three days. Mainnet hasn't been measured.

#### Around a fork

Peers join the topics of a fork an epoch before it, and each of them says that only once. Two mistakes with that cost blocks in the private network, and both are fixed:

- A peer was a few milliseconds earlier, so it named topics that this node didn't take for real yet. They were dropped. Nobody noticed at the time, but after the fork this node's messages went out on topics that seemed to have no followers. Now topics of all forks that are planned count (`Station.heard`).
- The first status from after the fork came before this node's own clock had got there, and it left the peer as one of another network. Now all digests count whose topics are followed.

A third one only shows once somebody lacks payloads: a node offered the requests of the fork in which it had started. So one that was there before Gloas gave nobody a payload afterwards, and a second node that came back after 44 epochs stayed where it was. Now a node offers from its start what it can answer in any fork that is planned, like Lighthouse (`Station.offers`).

Two more came up when a network started in Heze and went on to Izar:

- The first block isn't empty in a network that starts in Gloas or later: the bid that the first state has is in it. The node left it out, so it had another first block than all others. Now the block has to fit the root in the state, and else the node doesn't start (`first_block_of`).
- Izar draws the duties of its first epoch anew, and validators have other keys in it. The node gave out the duties by the state from before, as it may in all other epochs. Now they come from a state of Izar, and before Izar begins the node says that nobody knows them.

### Saved blocks through the queues

`beacon replay` gives saved blocks of a network to the same chain, with its tasks and its disk. `live` moves the clock, so that each block comes in its own slot and the chain has had the time before that. `fast` gives them in parts of 16, like a search. Files of blocks don't have the payloads that come apart from them, so it takes those for there (`Settings.believes_payloads`, which nothing else sets), and asks no execution client.

One run each on an EPYC 7B12 with 32 threads on 16 cores, at the lowest priority beside other programs, which made a load of 11 to 16. These are medians in milliseconds, without the first 32 blocks. A block's time is that from its arrival in the queue to the event that names it as the new head, with the state's root and all signatures checked. All roots were right.

| | Threads | A block | First of an epoch | `fast`, each block | Start | Most memory |
|---|---|---|---|---|---|---|
| Hoodi, 374 blocks | 6 | 40 | 159 | 76 | 21 s | 2.1 GB |
| Hoodi, later version, load 22 | 6 | 47 | 129 | | 27 s | 2.1 GB |
| Hoodi, 374 blocks | 1 | 54 | 205 | | 135 s | 2.1 GB |
| Sepolia, 394 blocks | 6 | 8 | 9 | 8 | 0.1 s | 71 MB |
| Sepolia, later version, load 21 | 6 | 8 | 8 | | 0.1 s | 71 MB |

After the last block, the program had 1.4 GB for Hoodi. The start is that from a state in memory: it is written to disk, read again, and all keys become points. Votes from the network, columns and payloads are missing in these files, so this doesn't say what a node does under its usual load.

`late` is like `live`, but the last block of each epoch comes 100 ms after the epoch's end. By then the next epoch's state is made for the wrong head. Programs from before and after took turns five times, with 12 threads on the same machine, at a load of 6 to 11. All 374 blocks of Hoodi led to the same head. These are the medians of the runs in milliseconds:

| | Before | Now |
|---|---|---|
| `late`: the 11 blocks that come after their epoch | 89 to 97 | 10 to 11 |
| `late`: the 11 that begin an epoch | 31 to 35 | 15 to 17 |
| `late`: the 320 others | 10.5 to 11.5 | 10.7 to 11.5 |
| `live`: the 11 that begin an epoch | 12.7 to 13.5 | 13.2 to 14.2 |
| `live`: the 331 others | 11.0 to 12.2 | 11.2 to 11.9 |

So if all blocks are in time, nothing changes: the next epoch was ready for each of the 11 in both versions. The same holds if the last slot of an epoch is empty, as once in the blocks of Sepolia: the head stays the one that all was made for. The program had 2.07 to 2.12 GB at most in `live` before, and 2.17 to 2.25 now. We haven't found out where the difference comes from.

In four of five runs of `live`, the second block of epoch 144607 took 27 to 32 ms now, and 10 to 12 before. In a run with probes, another task was storing a whole state on the disk when this happened, which takes it 0.7 s. In a replay, a slot lasts only as long as its work, so the two meet. In a node, the next block comes seconds later. That this task is the cause is likely, but not proved, and we don't know why it never showed before.

`beacon apply` takes 41 ms for a block of Hoodi on one thread and 21 on six, so the way through the chain adds 13 and 19. Which part of it takes them hasn't been measured. It isn't only that `fork_choice.begin_block` checks signatures on one thread: with all threads there, one run gave 44 ms, at a load of 18. The later version does the hashing for the next epoch on several threads. Its machine was busier, so only the first blocks of an epoch show a gain.

## Upgrades

The state has one type, so an upgrade changes it in place and says only what is new. Fields with a fixed number of entries are empty before their fork, so the upgrade has to make them. It has to give them their length too, which the encoding doesn't show: `fork` tests passed without it, and one of `transition` failed.

`transition.upgrade_to` only goes to the next fork. If several start at once, `process_slots` goes through them one by one.

With a million validators, on one thread of a busy machine (more programs than threads), best and worst of two runs:

| Upgrade to | Time |
|---|---|
| Electra | 0.23 to 0.31 s |
| Gloas, without the builders in the queue of deposits | 0.46 to 0.68 s |
| Izar, with a registered key for everyone | 2.1 to 2.6 s |

The root after it is not in there. Izar changes every validator, so its whole registry has to be hashed anew.

## The end of an epoch

The specifications go through all validators once for each of many steps. `transition.process_epoch` does it once, and writes down what later steps need in a few columns: a byte of marks for each validator, its effective balance, who the registry has to look at, who pays for being slashed, and whose keys the waiting deposits have. The steps are there one by one as well, since the official tests call them alone, and our tests compare both ways on random states. As both share some code, the columns, votes, balances and the registry are also compared with plain definitions as the specifications have them.

What made it faster:

- **Short rows in place of the registry.** A validator takes 232 bytes in memory, and the end of an epoch asks for 16 of them. The context keeps those from one epoch to the next, with two bytes of each key to look for deposits. The registry's hash tree says what changed since: where a node over 32 validators is still the same, they are too, on whatever branch. So only the others are read again. Izar's pass still goes through the registry, since it asks for more. The rows and the nodes take about 20 bytes for each validator, so 34 MB on Hoodi. The first epoch of a context has to read them all, which took 130 to 190 ms there on one thread.
- **Threads for all passes.** They share out the validators, 65,536 at a time. Each share has sums of its own, which are put together in the order of the validators, so the result can't depend on the number of threads.
- **The shuffle beside the rest.** It takes longer than any other step, and the attesters whose order it makes are known after the first pass. So it runs on another thread while the others work on balances and the registry.
- **A shuffle in vectors.** A list is shuffled eight pairs at a time, and the hashes for it are made eight at a time. Only the higher one of a pair decides, so half of the hashes can be left out. A million validators took 112 ms at first, and 32 ms with the vectors.
- **Draws in vectors.** Where most validators have little balance, someone is drawn after about sixty tries. Sixteen tries go at a time, and each slot is drawn on any thread.
- **Rewards once for each effective balance.** A million validators have a few thousand different ones at most.
- **One shuffle for two uses.** From Gloas on, the committees that watch payloads come from those of the attesters two epochs later. The context keeps these for when they attest.
- **What is fixed in two epochs.** Who is active in an epoch, their balance and their increments take a look at all validators. The context keeps these for two epochs. Around the end of an epoch both are in use by turns: a node makes the next state ahead, and then the old epoch's last block comes after all. With room for one, that block took 80 ms more on Hoodi.
- **Lots only for those who have a chance.** Izar ranks validators by their balance, and draws lots among equals, with a hash for each. Counting the balances first tells who can't get into the core.

The context also learns the next epoch's balances here, so the first block of an epoch needn't go through the validators.

An epoch of a million validators in milliseconds. The old and the new program took turns on an EPYC 7B12 with 32 threads on 16 cores, at the lowest priority. A number is the median of nine epochs, and each cell has the medians of three runs:

| `speed epochs` | Before, 1 thread | Now, 1 thread | Now, 6 threads |
|---|---|---|---|
| Altair | 58, 57, 56 | 38, 40, 40 | 21, 19, 21 |
| Electra | 54, 52, 52 | 38, 39, 38 | 18, 18, 18 |
| Fulu | 56, 54, 55 | 42, 44, 43 | 24, 21, 22 |
| Gloas | 105, 104, 104 | 66, 66, 65 | 44, 41, 42 |
| Izar | 80, 81, 79 | 83, 83, 83 | 45, 45, 46 |

The root after it takes 28 to 31 ms on one thread, as before, and 7 to 10 ms on six.

These states have random participation and empty queues, hardly any effective balance changes, and no new sync committee is due. Izar gains nothing on one thread, since its pass has no rows, and is 2 to 5% slower than before.

What could be better:

- The shuffle itself has one thread. In Gloas with six threads, the other steps are done first and wait for it.
- `Pages.replace` writes the balances back on one thread, about 5 ms on Hoodi.
- Izar could have rows of its own.

## Votes and operations that wait for a block

`pkg/pools` keeps what gossip has checked until a block has it. It checks no signature again, and has no clock: the node says when a slot or a finalized state comes (`Pools.on_slot`, `Pools.on_finalized`).

**Votes** are kept by their data, the block that decided the committees (a state on another branch can't use them), and the committee. A signature may be in a sum only once. So sums stay as they came, at most 16 for each committee, and none that is within another. Votes that came alone fill the gaps of the largest sum. After three slots, those that are left are put together, which takes less memory. What the gossip rules find out about a vote (`Voters`: the places, the committee and its length, who decided it, the signature or the key) is all that the pools ask for. A test in `apps/speed`, which knows both, takes votes of each kind from one through the other into a state.

**The choice** takes the best attestation again and again. What a vote is worth depends on the flags that its validator has already, on chain or by a vote that was just chosen. That worth can only fall, so only the attestation that looks best has to be counted anew before it is taken. In Electra's form, all committees with the same data are one attestation. Choosing the best eight is hard in general, and this doesn't promise to find them. The tests compare it with a slow and simple version of the same steps on random pools of each fork.

What made it faster:

- **Each slot remembers who still can earn something.** On a chain, nobody loses what they have earned, so the next choice looks only at those. If a state isn't on the same branch, the slot starts anew.
- **64 members at a time.** Most members of a committee have the same balance and lack the same flags. They are counted by their bits, and only the others one by one.
- **Short lists.** Balances come from the list that the end of an epoch leaves in `transition.Context`, not from the registry. That made the choice for the next slot seven times as fast.

**From Izar on**, each vote has a signature of its own, also in a block. Nothing is put together, and the block's room for signatures is what counts: first the votes for the slot before, then those that are in time for the source, then those of the last epoch, and only votes that bring their validator something.

**Floods.** Everything has a bound: 256 different votes for a slot, 256 groups of sync votes and 64 answers of payload committees for a slot, 64 bids for a slot, 16,384 exits and as many changes of withdrawal keys, 1,024 slashings of proposers and 64 of attesters. Beyond that, different votes and sync votes give way to those with more voters, bids to higher ones, and slashings of attesters to those of more validators. Of the rest, nothing more is taken. So whoever votes for many different things pushes out others who do, but not what many voted for.

**Slashings of attesters** are chosen by the balance that they slash. From Izar on, only the part about validators who signed both votes goes into a block, since every signature takes room.

## Making blocks

`produce.make_block` puts a block together and runs the whole transition on it. So a proposer can't sign a block that others refuse for anything but its transactions and blobs. If something from the pools doesn't fit, the block is made again with only what is signed right, and then with nothing from the pools: an empty block is better than none. `Made.why` says what was wrong.

Checking the signatures of the contents again is off, since each was checked when it came. If one is wrong all the same, others refuse the block. `Wish.checks_all` turns the check on.

A block whose payload a builder has is made in the same way until Fulu. A payload that only has the parts of the builder's header stands in for the real one, so the same transition checks the header. From Gloas on, the block has a bid, and the proposer's own payload comes back as an envelope to sign.

`DepositTree` keeps the deposit contract's tree for blocks that have to bring deposits with proofs, and forgets what is final (EIP-4881). The execution layer took that over in Electra, so a public network needs it only for old blocks.

With a million validators, on one thread of a busy machine. The pools have the votes of two epochs (for each committee up to 16 sums of the right vote and of three wrong ones each), the sync committee's, 100 exits and 100 changes of withdrawal keys:

| | Fulu | Gloas |
|---|---|---|
| Choose the contents for the first time | 56 ms | 59 ms |
| Choose them again for the same slot | 20 ms | 21 ms |
| In the next slot: forget old votes | 4.0 ms | 3.8 ms |
| In the next slot: choose the contents | 34 ms | 38 ms |
| Make the block with its root | 19 ms | 19 ms |
| – the reveal's signature | 1.4 ms | 1.7 ms |
| – the transition | 11 ms | 10 ms |
| – the state's root | 5.3 ms | 7.2 ms |
| Make it, and check all signatures again | 82 ms | 74 ms |

These are the best of three to five runs. In the choice, about 5 ms go to comparing all sums with what their members lack, and in the next slot as much to those lacks. In the transition, eight attestations give flags to about 250,000 validators. The very first choice of all goes through the committees of 64 slots, and the first one of an epoch reads all balances if the end of the epoch happened elsewhere. The choice can run while the execution client builds its payload, so what a proposer waits for is the making of the block.

## Networks

`network_config.read_folder` reads the files that public networks publish. What would lead a node off the chain is refused: forks out of order, two forks with the same version, a constant with another value than the client has, a setting that is there twice, a first state with another validators' root. What is only odd goes into `Network.notes` for the log: settings that nobody here knows, forks that this client doesn't have, and settings that don't fit others that they follow from. `Network.unknown_from` is the epoch of the first fork that the client doesn't have, up to which it can follow the chain.

Mainnet, Sepolia and Hoodi need no files. `conformance networks` compares them with the published ones. A file that calls itself by one of these names, but differs, still counts, and a note says where it differs.

## Signatures

BLS is [blst](https://github.com/supranational/blst), called through a narrow binding of our own. Blood's own package `bls` refuses every point at infinity and has no batches with random factors, and Ethereum needs both.

A `PublicKey` is always a point of the right group and never infinity, and a `Signature` is always in its group, since only the functions that check this can make one. So nothing has to be checked twice. A `SecretKey` is linear: the compiler refuses a program that doesn't wipe it.

| `apps/speed` | Time |
|---|---|
| Read a public key | 69 µs |
| Read a signature | 93 µs |
| Sum of 512 keys | 175 µs |
| 64 sums of 530 keys each, anywhere in a table of 200,000 | 13.0 ms |
| The same on 6 threads | 3.1 ms |
| Check a signature | 1.19 ms |
| Check 64 signatures of 64 messages at once | 36.0 ms |
| Check 64 signatures of one message at once | 9.9 ms |
| Check 1,024 at once | 566 ms |
| The same on 8 threads | 72 ms |

A batch multiplies each signature with a random factor of 64 bits. Without the factors, two wrong signatures whose sum is right would pass. Signatures of the same message are added up after that, with their keys, so that all of them take one pairing.

**From Izar on**, a signature is a leanXMSS one, and each vote brings its own. Checking one takes 126 Keccak hashes, each of which needs the one before. So `xmss.verify_all` checks eight signatures side by side, with a lane of each vector for one of them. The digits of every signature have the same sum, so all lanes take the same number of steps, though their chains differ in length: a lane begins its next chain when it is done with one. Eight took 151 to 165 µs like this and 338 to 355 one by one, on a busy EPYC 7B12. One or two are still checked one by one. A test puts wrong ones in each lane and compares with checks of single ones.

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
| All cells from 64 cells, without proofs | 27 ms |
| The same with tables | 250 ms |

So a cell costs 0.18 ms to check among 128 and 0.87 ms among 6: columns that arrive together should be checked together. A node that only checks doesn't need the tables.

Recovery doesn't notice wrong cells. It gives back another blob, so cells have to be checked first.

The official tests don't notice if only the first cell of a batch is checked, or if a batch has no random factors. The tests in `pkg/kzg` do.

## Fork choice

`pkg/fork_choice` keeps all blocks since the last final one in a list, each after the one that it builds on. So a few passes over the list take the place of walks from block to block, which the specifications describe.

- **Votes.** Going through a million votes for each head takes longer than all the rest. So each node keeps the balance that votes for it, and a new vote only takes a balance from one node and gives it to another. If more than one in eight votes has moved since the last head, as while a node catches up, all are counted again in one pass instead. Who voted with a block's attestations comes from the state transition (`Context.take_counted`), which found it anyway. Messages and balances are in random places of the memory, so they are read in groups of 32 before they are changed, and many reads run at the same time.
- **Nodes.** From Gloas on, a block has three nodes: itself, the chain with its payload, and the chain without it. Every block has room for all three, so that the older forks take the same way.
- **What an epoch would justify.** This depends on all validators, and going through them took longer than the rest of a block. So each block keeps the balance of who attested to the right checkpoints, and the next one of the same epoch only adds those whose vote it brought. The state transition counts them while it sets their flags. Slashed ones don't count here, but they get flags, too, so the sums remember who they are. A block that slashes someone counts everything anew, on all threads. Own tests compare both ways after every block.
- **The first block of an epoch** needs the state at the epoch's start with its root, these sums, and the balances of the checkpoint that becomes justified. All of that depends only on the head, so `prepare_epoch_parallel` makes it in the slot before. Each part is kept with the checkpoint that it is for, and a block of another branch doesn't get it.
- **States.** Every block has its state, and they share all pages that didn't change. The states at the start of an epoch are made once and kept for all blocks and votes that need them.
- **States that rest.** While the chain is well, the last final block is three or four epochs old. Without finality, blocks and their states only become more: Hoodi's take 4 MiB each. So after each block, `rest(head, most)` lets the states of older blocks go. It keeps those of the newest `most` blocks and their parents, the newest ones of the head's chain, the checkpoints, the last four that came back, and the first block's. Of the head's chain, the first state in every eight epochs stays as well, and fewer of them the older they are, so that a day without finality has about ten. Whoever needs another one gets the reason `RESTING`, and can come again after the next revival: `next_revival` gives the work, any thread can `run` it with the blocks from the disk, and `finish_revival` takes the state. Nothing waits for that in between.
- **Who can ask for them.** A block on an old parent only counts if its proposer signed it, which the last final state is enough to tell. Then it costs one revival at most. Proposers together can wait for 4 states and ask for 16 in an epoch, and whatever nobody has checked for one and 4, so that strangers can't keep a node busy. The store itself always gets what it needs. All votes of an epoch and a branch need the same state, that of their target.
- **Two halves of a block.** `begin_block` does all checks, and `finish_block` adds the block with the answer of the execution layer. In between, nothing waits.

Times on one thread with a million validators and a chain of 320 blocks that isn't final. Signatures aren't checked here. Other programs used about a quarter of the machine's 32 threads at the time, and these are the best of ten.

| Step | Time |
| --- | --- |
| Head after a million new votes, which are counted at once | 1.8 ms |
| Head again without anything new | 8.9 µs |
| The attestations of a slot, one for each of 64 committees | 3.5 ms |
| Head after them | 12 µs |
| A block with the votes of a slot: state and checks | 15 ms |
| Adding it, with its votes and a head before it | 3.0 ms |
| Head after it | 18 µs |

`speed choice` repeats this.

Times with the same 374 real blocks of Hoodi, 6 threads, with all signatures checked. Before and after the sums came from the state transition, programs taking turns, three rounds, medians in ms. A shared cloud machine with about 20 other busy threads, so these are longer than on a quiet one.

| Block | | Check | Add |
| --- | --- | --- | --- |
| Usual one | before | 27 to 35 | 4.7 to 5.4 |
| | now | 13 to 14 | 2.3 to 2.5 |
| First of an epoch, prepared | before | 90 to 129 | 62 to 75 |
| | now | 14 | 8.1 to 8.6 |

Without `prepare_epoch`, the first block of an epoch still takes about 160 and 80 ms there. `conformance store … most=64 ahead` repeats this.

Memory of a store that gets 374 real blocks of Hoodi (1.74 million validators, 12 epochs) while nothing is dropped as final. One run each on a shared cloud machine with 3 threads, in MiB for the whole program, which also has all blocks in memory. `conformance store` repeats this.

| Blocks | All states | `most` = 128 | `most` = 64 |
| --- | --- | --- | --- |
| 64 | 1,148 | 1,147 | 1,149 |
| 128 | 1,394 | 1,393 | 1,245 |
| 256 | 1,878 | 1,522 | 1,292 |
| 374 | 2,372 | 1,554 | 1,299 |
| States at the end | 375 | 131 | 68 |

A state that has to be made again from 62 blocks took 1.7 to 2.0 seconds, about 30 ms for each. Each one that came back had the root that its block says. For states of the last 32 epochs, up to 256 blocks are needed, and for one from a day before up to 2,048, which would take about a minute at this pace. More states in between would take 30 MiB and more each. Fewer than two epochs of blocks (`most` below 64) would make votes on ordinary blocks wait.

## Gossip

`pkg/gossip_rules` has one function for each topic. It fails with `Ignore`, `Known` or `Reject`, and else has noted the message. `Known` counts like `Ignore`, but says that nothing is wrong. A `Gate` keeps what came, and asks the store of fork choice about all else. It has no socket and no clock, so tests can give it any time.

- **Votes come in two halves.** Attestations, aggregates, sync messages and payload attestations are most of what a node gets, and one signature alone takes over a millisecond to check. So the first half checks everything but the signatures, and gives an `Unsettled`. `which_are_signed` checks many of these together, also on another thread. `settle` notes the right ones, if no other one like it came in between. If one of them is wrong, they are checked again in groups of eight, and then one by one in the group with the wrong one.
- **Who voted.** `settle` gives the places and indices of the voters, and the signature as a point. Whoever counts or keeps the vote needn't look for the committee again.
- **Only accepted messages are noted.** Otherwise, a wrong one could keep the right one out.
- **Which state has the duties.** The head's state knows the committees of its epoch and the ones before and after, and is used if the vote's chain has the same ones. Votes for another chain are checked with its own state. If that state first has to be moved on to a later epoch, this takes long, and nobody has checked a signature yet. So it is done for only four such blocks in an epoch, and votes for others are ignored.
- **Columns that come together.** The proofs of many columns of one block take much less time together. So they also have two halves.
- **Updates for light clients** have no signature check. They go on only if the node has made the same one.
- **Blocks are noted by their proposer and slot.** A second one is ignored, whatever is in it. Nothing here makes proofs against such proposers yet.

16,384 validators, 512 votes for one block, on one thread at the same time as the ones above, best of four. `speed gossip` repeats this.

| Step | 64 votes | 512 votes |
| --- | --- | --- |
| All but the signatures, most of which is reading them | 10 ms | 80 ms |
| The signatures | 9.9 ms | 70 ms |
| Noting them | 14 µs | 89 µs |

Heze has no inclusion lists in v1.7.3 of the specs, so there is no topic for them.

## Numbers that others choose

In Blood, a sum that doesn't fit into 64 bits stops the program, in finished programs too. So a slot, an index or an amount in a stranger's message has to be compared with something before anything is added to it. `conformance numbers` looks for places where that was forgotten. It takes each operation, block and gossip message of the official tests and puts numbers at the edges, such as the largest one, in one place after another: five numbers for operations and messages, two for whole blocks. Signatures aren't checked meanwhile, and after an operation that was taken, the state goes on for two epochs.

It ran over all forks with the minimal preset: 3,225 operations, 740 tests with blocks and 1,816 with gossip messages, with 8.1 million numbers. None stopped it. Of four sums that we left unguarded on purpose, it noticed two. The other two come after a comparison that a single number doesn't pass. So it can't show that there are no such places. It doesn't try two numbers at once, it leaves out the middle of long messages, and it doesn't change the slot of a whole block, which fork choice compares with the clock before the state moves on to it.

## What others can take, and where it ends

Whatever comes from outside costs something before anybody knows if it is of use. So each thing has a limit for one peer or address, and one for all together. Three rules decide who gets what:

- Whoever has the most gives something up if there is no room, but never so that the newcomer would then have more than they. So nobody can fill all places, and a newcomer can't push out somebody who has little.
- What has to be answered at once, such as calls and packets, is limited in time: so many at once, and then so many in a second.
- What the node needs next for itself always finds room.

An address is one of IPv4, or the first 64 bits of one of IPv6. A network is the first 24 or 48 bits. Addresses in private networks and this machine's own have no limit for their network.

| What | One peer or address | All together | Beyond that |
|---|---|---|---|
| **Calls** | | | |
| New calls, over TCP and QUIC together | 16 at once and one in 5 s; a network 64 and 2 in a second | 128 and 50 in a second, of which 32 are for addresses that haven't called lately | closed before any key is used. A call over QUIC first has to prove its address if many come |
| Connections | 8, and 16 of a network | 200, 32 of them getting ready. The node sets the first number to one and a half times its target and 32 | a new one is refused; of those getting ready, the oldest of the address with the most goes |
| Peers | | the target and a quarter more. A fifth of the target is for those that the node has called | goodbye |
| Memory of ngtcp2 | 16 MiB | 256 MiB | the connection with the most is closed |
| Streams that a peer opens | 128 | | refused, or the connection ends |
| Bytes that nobody has read yet | 32 MiB over TCP, 8 MiB over QUIC | | no more room is given |
| **Discovery** | | | |
| Packets | 50 in a second, 100 at once | those beyond 8,192 addresses share 500 in a second | dropped before they are decrypted |
| Sessions, challenges, questions of ours | 16 questions for an address, 8 for a node | 1,000, 1,024 and 256 | the oldest goes |
| Table | 2 of a network in a bucket, 10 in all | 26 in each of 256 buckets | not taken |
| Nodes that are remembered | 8 at an address, 64 in a network | 4,096 | first one goes that is only known by name, then one that has answered, then one that was a peer |
| **Gossip** | | | |
| Messages without a verdict | a quarter | 4,096, 128 MiB; votes leave a quarter of the places and half of the bytes to others | not taken |
| Messages of no use | 32 MiB, and 4 MiB in a second | 128 MiB, and 32 MiB in a second | nothing of that peer is unpacked for a while |
| RPCs that have begun | 12 MB | 128 MiB | the peer that began first goes |
| Messages that wait for a peer | 32 MiB, 2 s | 128 MiB are kept | dropped |
| Ids announced, refused | 5,000 and 1,000 in 0.7 s | | passed over |
| Ids that are known, and the form in which each came first | | 1,000,000, two epochs | the oldest go |
| Topics | | 1,024, only those that exist | passed over |
| **Requests** | | | |
| Requests at once | 2 of a kind | | refused |
| What they ask for | in 10 s: 128 blocks, 896 blobs, 16,384 columns; in 15 s: 5 statuses | | has to wait up to 10 s, then refused |
| Answers from the disk | whoever has the most gives up the last one | 512 at the same time, in turn | refused |
| Bytes of answers that wait | 32 MiB | 512 MiB, 2 MB of which are there for each peer | the answer waits, and a stream that takes less than 64 KiB in 10 s ends |
| Pings, statuses and metadata | four times the quota | 4,096 errands | refused, then goodbye |
| **What the chain takes** | | | |
| Queues | the peers take turns, and whoever has the most loses a message if one is full | [see above](#which-message-comes-first) | |
| Blocks that wait | 2 of a validator; whoever has the most gives one up | 64, 64 MiB | |
| Payloads that wait | 2 for a block | 64, 128 MiB | |
| Columns that wait for a block | whoever has the most gives one up | 512, 128 for a block, 64 MiB, 64 blocks | |
| Columns that the node makes | nothing: it asks and works only for blocks that are in the chain or lack only their columns | 3 questions and 3 repairs for a block, one block at a time for each, on at most 8 threads and half of all. 64 MiB wait to be sent | the block keeps its gaps |
| Final blocks that lack columns | nothing: only the disk says which | one block and one blob at a time, on one thread, and one attempt for each after a start. One that waits for a newer block keeps what is done, 28 MiB for 72 blobs | the block keeps its gaps until the next start, or until columns come from others |
| Columns of final blocks from others | one request, 4 MiB, and three failures for a few blocks | 4 requests, 16 MiB until they are checked, 8 blocks at a time, 128 answers for each block. Only the disk says which blocks | a request ends after 30 s. The block is given up, and comes again after 1, 2, 4 and 8 epochs, and then with the next start |
| Votes that wait, and those whose verdict is open | 256 open ones | 4,096 and 1,024 | `Ignore` |
| Blocks that votes ask for | 4, one of which is always possible | 64 in a slot | not looked for |
| What waits for a state that has to be made again | 8 blocks, 8 payloads, 256 votes | 32 blocks, 2,048 votes, 8 MiB of them, and the states that [fork choice makes again](#states-that-rest) in an epoch | the last one goes of whoever has most of them |
| **Search** | | | |
| Names that peers give | 8 | 64 | whoever has the most gives one up |
| Bytes of answers | 16 MiB for one, 2 requests at once | 256 MiB, 128 of them for single blocks, and 96 requests | nobody is asked |
| Older blocks | 16 MiB for an answer, one request of a kind at once | counted with the bytes above. 4 ranges of 32 slots, 3 parts that wait to be checked, one piece of 4 MiB on its way to the disk, or one block with its columns | nobody is asked |
| Checkpoint server | | 1 GiB for a state, 32 MiB for a block | the start fails |
| **Pools** | | | |
| Votes, their data, their sums | | 256 MiB with signatures of their own, 256 in a slot, 16 for a committee | not taken |
| Bids, answers about payloads, groups of the sync committee, in a slot | | 64, 64, 256 | not taken |
| Exits, changes of credentials, slashings of proposers and attesters | | 16,384, 16,384, 1,024, 64 | not taken |
| **Beacon API** | | | |
| Clients, listeners | | 256, 64 | whoever takes more than 2 s for a request, or 20 s to read, goes first |
| A head | 16 KiB, 100 fields, 10 s | | refused |
| A body | nothing, 8 MiB, or 32 MiB for a block, by the path | 256 MiB | a slow one goes first |
| Answers | 64 KiB in each second at least | 1 GiB, 4 MiB of events for a listener | cut off |
| Requests that wait for a worker | | 256 | 503 |
| Web pages from elsewhere | none | | 403 |
| The key manager | the same, 64 MiB of bodies | 32 clients, no listeners, 16 requests that wait | the same |
| **Execution client** | three tries for a question, and as long for each as its specs say | 64 questions, 256 MiB | the payload stays unchecked for now |
| **Builders** | | 65,536 registered validators, 64 hosts, 16 blocks whose payloads are awaited, 16 that wait to be sent | the oldest goes, or the new one isn't taken |
| **Disk** | 1 GiB for a record | blocks, blobs and columns stay as long as the specs want them to be given to others, and [states](#states) as said below. Only what was checked is written | |
| **Log** | 4 KiB for a line, only printable ASCII | in a slot 3 lines about wrong messages, 8 about blocks, 8 about peers, and how many more there were | counted |

Some numbers from tests with peers of our own on one machine, before and after there were such limits:

| | Before | After |
|---|---|---|
| Handshakes over TCP that one address gets with 2,000 calls in 20 s | 2,000 | 19 |
| The same over QUIC | 2,000 | 31 |
| Those that 40 addresses get with 4,000 calls | 4,000 | 1,128 at most |
| Honest newcomers that get through meanwhile | | 20 of 20 |
| Memory that 200 connections over QUIC can take | 3.2 GB | 256 MiB |
| Honest nodes left in the book after 12,288 made-up records | 0 of 200 | 200 of 200 |
| Time for 100 copies of a message of 10 MB, 469 KB when packed | 911 ms | 54 ms |
| How long the API keeps somebody waiting if heads that never end have all places | 12.1 s | 2.0 s |
| Lines about 100 wrong blocks that come within five slots | 100 | 41 |

A call costs this side about 0.18 ms over TCP and 0.36 over QUIC. So before, 2,800 calls in a second kept a thread busy.

Honest traffic costs as much as before, as far as this can be measured beside other programs. A gossip message that comes from 8 peers takes 18 µs instead of 19 (medians of three runs, which lay between 18 and 22), and answers go from one node to another with 431 MB/s instead of 436 (medians of 27 runs between 407 and 476).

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

## Payloads from builders

A builder is a stranger. It may be slow, silent, wrong or hostile, and all of that must cost no more than its bid. So `builder_link` works on one rule: if anything is in doubt, the block gets the node's own payload.

Like `engine`, most of it has no connection: requests and answers are bytes, and the checks need only the state. `link.blood` sends them, and holds the time.

### Up to Fulu

A builder offers the header of a payload. The proposer signs a block with that header, and then the builder gives the payload, or publishes the block itself from Fulu on.

`check_bid` compares all of the header that the state decides: the parent, the randomness, the time, the number, the withdrawals and the gas limit. Then come the number of blobs, for which the header has to have the gas, the value and the signature. An empty payload is refused, since it would only take the slot away. `blind` runs the transition with a payload that has all that this looks at, puts the header in its place, and so gets the state's root without the payload.

After the signature there is no way back. The builder can publish the block at any time, so a second one for the slot could be slashed. `Promises` remembers what was signed, and `reveal` sends the same block again until the builder takes it or the time is over. If the payload doesn't come, the slot is lost, and `Grudges` keeps the builder away from the next slots.

### From Gloas on

A bid is part of the chain. `find_direct_bids` asks all builders that the proposer named, at once, and checks each answer against the state: whether the builder is active, can pay, and has signed. What it promises to pay outside the chain counts only as far as the proposer says.

### The choice

`is_worth_more` has the rule of the Beacon API for the boost factor, in 256 bits. `choose` does the same for several offers. If both are worth the same, the own payload wins, and it also wins if the execution client advises against builders.

`breaks` says when nobody should be asked: after more than 3 slots in a row without a payload, or more than a quarter of the last slots, or if the chain hasn't been final for more than 3 epochs. The number of slots that it looks at is random for each node, between one and two epochs, so a builder can't know when it may miss the next one.

### In the node

`apps/beacon` has this in three files: `market.blood` with what the node remembers of builders, `blinded.blood` for blocks until Fulu, and `bidding.blood` for those from Gloas on. `--builder URL` names a relay, or MEV-Boost in front of some. Without it, nobody is asked until Fulu. From Gloas on, validator clients name the builders, and the option isn't needed.

**The own payload always comes too.** While the kitchen chooses the votes and fetches the own payload, a task of its own asks the builders. They have a sixth of the slot, at most 950 ms (a relay) or 500 ms (builders from Gloas on), and nobody is asked if less than that is left. So the slowest builder costs the block that time and nothing else. If the own payload doesn't come, a good bid is taken, whatever it pays. If a block with a bid can't be made, the own payload is taken. Without the proposer's reveal nobody could sign the block, so nobody is asked for it. No builder is asked either while `breaks` holds, or if it has kept a payload lately, or if the proposer hasn't registered.

**Registrations** are taken from validators that the head's state knows, that haven't left, and that signed them. Those that are wrong get a 400 with their numbers, and the others count all the same. The relay hears of each once per epoch, and at once if something changed.

**A signed blinded block** is checked first: the proposer, the signature, and that it's the first one of its slot. From then on, the node makes and publishes no other block for the slot, also after an error. Until Electra, the relay gives the payload, and the block goes the way of all others. From Fulu on, the relay publishes it. The node waits up to two seconds until it has the block itself, and answers 202 if it hasn't. If the slot ends without the block, the relay isn't asked for as many slots as an epoch has.

**From Gloas on**, bids come by gossip and from the builders that the proposer names. All are counted together, and a bid by gossip wins if two are worth the same, since everybody could see that one. The signed block goes out by gossip and also to its builder, by a task for which nobody waits. If the payload doesn't come, neither the builder nor its address is asked for as long. A block without its payload still counts, so what is lost is the payment and not the block.

**Private addresses.** Validator clients name builders by URL, and whoever can use the API can be a validator client. So the node connects to addresses of its own machine or network only with `--allow-private-builder-urls true`. The relay comes from the node's user and may be anywhere.

**What nobody can prevent.** Up to Fulu, a relay can sell a payload, have the block signed, and then keep it. The slot is lost, since a second block could cost the validator its stake. All that a header shows is checked before, so a relay can't do that by mistake as easily: for instance, blobs that the header doesn't count can't be sold.

### Time

A request's time covers the connection, the head and the whole body, so a builder that sends one byte at a time gains nothing. All requests are under way together. The last 100 ms are kept for the checks, or a silent builder could use up the time of the others. Once the time is over, no further check begins.

Blood's HTTP client looks up names before a request's time starts. A slow name server would hold up the block, so names are looked up by a task of their own, and a request only uses what that has found.

### Tests

The builder specs have 19 examples, each in SSZ and JSON. Answers read from both are the same value, and requests come out as in the examples. A whole block goes from the bid to the state after it, in all forks from Bellatrix to Fulu, and direct bids that are taken also pass the transition in Gloas and Heze. Small builders on this machine are silent, send one byte at a time, flood, break off, redirect, or answer with something else. With eight of them at once, five of which misbehave, both good bids were found after half a second, which is the limit. Of 101 mistakes made on purpose, one at a time, each is noticed by a test.

`apps/stall` is a relay and a builder that can be bad in the ways that come to mind. A node with a made-up chain sells blocks to it over real connections: in Electra and Fulu blinded ones, and in Gloas and Heze those that the validator names it for. One slot after another, its bids are missing, late, forged, for another block, too low, or with blobs that nobody has, and the block comes each time with the own payload. Then a good bid is taken, a payload is kept, a relay says that it can't bid, and four slots stay empty, after which nobody is asked. In private networks it stands beside each node: [PRIVATE_NET.md](PRIVATE_NET.md#with-builders).

## The validator client

`pkg/validator_core` has everything that needs neither a network nor a clock: duties, times, signing roots, the checks of what a node gives, and the way to a signature. `apps/validator` adds the nodes, the clock, the files and the tasks.

**One way to a signature.** A key signs only a `Permit`. The module of signing roots gives blocks and votes as `Slashable` and everything else as `Harmless`. A `Harmless` becomes a `Permit` at once. A `Slashable` does only in `Guard.approve`, which needs an `Approved` of `slashing_protection`, and that is made when the disk has the message. So a program that signs a vote before it has written it down doesn't compile. If the disk refuses a write, the program ends, since nobody knows then what the disk has.

**Nothing from a node is believed.** The slot comes from our own clock. A vote has to be of the duty's slot and committee, its target has to be the epoch of the slot, and its source an earlier one. A block has to be of the slot, the proposer and the reveal that were asked for, on an earlier parent, and must pay whom the options say. From Gloas on, its payload has to be the one that it promises.

**Never twice.** What was done in the last 64 slots is remembered for each kind of duty, slot and validator. Slashing protection outlasts a restart. After one, the program starts with the next slot, as nobody knows what was done in the one that is running. If the record's last write was cut off, no blocks and votes are signed until the next epoch. A second program is refused by locks on the folder of the record and on that of the keys.

**Nobody waits for the slow one.** Each kind of duty has a task of its own, and each node two. A question goes to the best node. The next one is asked too once it has failed, or after 400 ms, and for blocks after 1.5 s. The first answer that passes the checks counts. What was signed goes to all nodes at the same time.

**Duties that come late.** Who proposes in an epoch is only fixed ahead from Fulu on, and the first payload committees of Gloas are drawn when it begins. So the first slot of an epoch may be there before anybody can say who has to do something in it. Whoever does duties of that kind waits until it's known, or until the slot is over, and what may be due at once is asked for first. If a new head changes who proposes in the slot that is running, the new proposer still gets their turn. What nobody can know yet isn't asked for. The slot 0 has the block that the chain began with, so nobody proposes there.

**Duties that change.** A node says with each new head which blocks decide about this epoch and the next. If an answer hangs on another block, it is asked for again: that happens after a fork of the chain, and also when a node has given it before it had the last blocks. From Fulu on, the proposers hang on the same block as the votes. Only the second version of the API names that block with them, and it is used from Gloas on. Before, the proposers are asked for again whenever the votes are.

**When no blocks come.** A head a few slots old is no fault of the node if no other one knows of a newer block. If validators stopped then, no block would ever come again. So a node that lags behind another one is asked after it, and one that is more than 8 slots behind the clock is asked only if there is no better one. A node that still has to catch up refuses by itself.

**Doppelgangers.** With `--doppelganger-detection`, a key signs nothing until the network was silent about it for the whole epoch after the one in which the program began. Only an answer of a node counts for that. If somebody else is heard of, the program ends, whichever of its keys it is.

Nobody can sign with a post-quantum key before Izar, but as soon as it begins, two programs with the same key would. That is worse than with the old keys: a leaf that signs two different things gives the key away. So with this option, the post-quantum keys of a program that is there before Izar wait again when it begins, until the network was silent about them for Izar's first epoch. That epoch counts already, since the program can't have signed in it, so they begin at the end of the second one. Until December 29, 2026 they signed at once. If all validators of a network had the option, it would have no blocks in that time. Two programs with the same keys that both wait begin together, and neither notices the other. If they have the same old keys, too, the one that came later has noticed that before.

**Leaving.** `validator exit` lets named validators leave: all of them or none. It asks the chain first whether each may go: active for long enough, not slashed, not leaving already, and since Electra without a withdrawal that waits. Then it says who leaves which network, and signs only if the user types `Exit my validator`, or has said `--yes` for a script. All nodes that are up to date have to agree on the network, since an exit that was signed for another one would be good there. The epoch in the exit is that of the node's head, and from Deneb on its version is Capella's for good. It waits until the exits are in the chain, and says when each validator may be withdrawn. The program that does their duties can go on meanwhile, and has to until they have left.

**Keys that come and go.** With `--http`, `validator run` has the [key manager API](https://ethereum.github.io/keymanager-APIs/): keystores with what they have signed, a fee recipient, gas limit and graffiti for each key, and exits that are signed and given back, but not sent. There are no remote keys. It listens on 127.0.0.1 unless `--http-address` says otherwise, and has no TLS. A request needs the token from `DATA/api-token.txt`, which is made at the first start and which nobody but the user may read. It also has to call the server by a name of its own, so a web page can't get at it by a name that leads here. Until both are right, nothing else of a request is looked at, and its body isn't even read.

A new key signs only once all this is on disk, in this order: what it has signed elsewhere, its password, its keystore. If the file with the past isn't right, no key of that request is taken. So after a crash at any step, the program starts, and no key is there without its past. With `--doppelganger-detection`, a new key first waits like the others did. A key that is deleted signs nothing more from the first moment on. That waits for a signature that is being made. Only what `Keys.remove` gives opens the past of a key, so nobody can give that out too early. If its files can't be deleted, the answer says so and has no past, since the key would come back with the next start.

Fee recipients and the like are on disk before they count, and the nodes hear of them at once. A node or a builder may still have the old recipient for a while, so a block with it is taken until the end of the next epoch. A key that is deleted takes its choices along.

**Izar.** From Izar on, a validator signs with a post-quantum key (`pkg/xmss`). Such a key has a fixed number of leaves, each leaf signs one message, and whoever sees two messages by the same leaf can forge others. So the record's folder has a file `leaves` with a count for each key, and a leaf is used only once the disk has it as used. 64 are taken at a time, which costs a crash some leaves and never one twice. If the count can't be written, nothing is signed any more with any of these keys. A key without a count doesn't sign at all: it may have been used elsewhere, so its owner has to import the count from there, or make the key with `validator make-key`, which counts it before its keystore gets its name. `validator export-leaves` gives out the counts, and only while no program uses the folder.

Making a key of full size takes hours, and on a small machine days, so `make-key` writes down each finished piece and goes on after a crash. `make-registration` makes the bytes for the contract with which a validator says ahead of Izar which key it will have. `validator run` says long before Izar how many post-quantum keys there are. Both kinds of keys lie in the same folder. Which one signs hangs on the slot's fork alone, so a validator whose new key isn't here does nothing from Izar on. There are no aggregates and no sync committee then, and every validator votes in each slot that its duty names, with a signature of its own.

Who proposes in Izar's first epoch is only known when it begins, since only registered validators go on. The state of the slot before still has the old keys. So the program asks for its validators in that epoch's own state until it finds them, and sends the fee recipients again. What a block reveals in place of the RANDAO signature is a part of a second tree (`pkg/vrf`), which takes a good part of a second to work out. It's done in the slot before, or the node would have no time left for a payload. For Izar's first slot nobody knows the proposer that early, but what a key reveals depends only on the slot. So in the four epochs before, each of our keys works out what it would reveal there, in the first half of each slot until all are done. That stays in memory. In a private network with slots of 2 s, on a machine with little else to do, that first block came 126 to 154 ms after its slot began in five runs, and 105 to 262 ms without this.

Whatever isn't slashable but takes a leaf is signed once and kept. If no node takes a proposer's preferences, the same signature is sent again.

**Builders.** With `--builder-proposals`, a block may take a builder's payload if that pays more. `pkg/builder_link` is for the node, which talks to the builders. The validator client decides what it wants of them, signs that, and looks at what comes back. Until Fulu, it signs a registration for each validator that has duties. The nodes hear of it in each epoch, and again when a fee recipient or gas limit changes. If nothing has changed, it's the old signature. From Gloas on, a proposer signs a request for its slot, one for all builders with the same data, up to an epoch ahead. Only builders with such a signature are named to the node. They also hear how much they may pay outside the chain. If one can't be told, only that one is told again. Post-quantum keys sign no such requests, since nobody has said how, so from Izar on only bids from the network count.

Before a block with a builder's payload is signed, it's checked like any other. A blinded block doesn't show whom it pays, but a bid does, and it has to be our recipient. If something isn't right, nothing is signed yet, so the node is asked once more for a payload of its own. Once such a block is signed, it's that one or none. The payload is the builder's to publish. The node says which builder waits for the block, and we tell that to all nodes, but only if it's an address that the user has given: otherwise a node could have all others connect to any place.

`--builders FILE` has the builders, and what single keys want instead:

```json
{
  "min_bid": 0, "builder_boost_factor": 100,
  "builders": [{"url": "https://builder.example", "max_execution_payment": 0}],
  "validator_configs": {"0x…": {"builder_boost_factor": 90, "builders": []}}
}
```

A builder can also have `auth_data`, `builder_pubkeys`, `min_bid`, `builder_boost_factor` and `enabled`. If there is no `auth_data`, it's the name of the host in small letters. All amounts are in gwei. A member that isn't known, or that is there twice, ends the program at its start.

**Numbers from outside.** An addition that doesn't fit stops a program in Blood, also a finished one. So a node could stop all validators with one large number. Settings have a least and a most each, chosen so that products of them fit. A validator's number has to fit into a state's list. Everything else is compared with the clock or with the duty before it's used, or added with a limit.

**Tests.** The program's effects are services, so a test gives it a made-up network, a disk in memory and a clock that jumps. Six seconds take no time then, and each test runs through many slots: nodes that are slow, hang, lie, contradict each other or are on another branch, a disk that refuses a write, a program that is stopped between writing and sending, and a fork in between. In others, a node changes one number after another in all that it says, a disk loses what wasn't synced, and each leaf that signs is compared with all before it. One test runs the whole program over real connections with real signatures. Another puts every question to our own `beacon_api`, for each fork from Electra to Heze, and compares both sides. `conformance validators` compares the signing roots and duties with the messages in the official tests of blocks and gossip.

## Getting the chain from peers

`pkg/sync` decides which blocks, payloads and columns to ask which peer for: from a checkpoint to the head, back to the oldest that a node has to keep, and single blocks that it hears of. It has no socket, no thread and no clock. A program tells it what happened and when, and does what `next` says. So a test can play a whole network in memory, and every run can be repeated from its seed.

It never looks at a block. The program gives it a few facts of each (slot, root, parent, number of blobs, hashes of the payload) and the data as something that is only moved.

### Peers

Each peer has points for its faults: slow 1, nothing useful 5, wrong 10. They halve every ten minutes, and four good answers take one away. At 20 a peer has to go. The one to ask next is the one that should answer first, by its last times and by how much it has to do already.

After twice its usual time and a little more without progress, someone else is asked too. A chunk that comes in time starts that wait again, up to ten seconds from the request. An answer ends after ten seconds of silence or thirty seconds in all.

When the node is more than an epoch behind and has only its minimum number of outbound peers or fewer peers in total, it may retry a slow peer after one minute instead of five. This does not shorten a ban or apply to peers that gave wrong answers.

Somebody is only blamed for what is certain. A peer that says that slots are empty may be on another branch, so this is noted. It is blamed when a block in these slots turns out to be one that its own head or its own final block builds on.

### Forward

Payload envelopes can be much larger than the blocks. Requests by root and by range share a connection. The search favors peers with neither kind under way. Until it has timed a peer's first answer of a kind, it allows at least the time it expects that peer to take for a batch of blocks, subject to the usual four-second limit on the initial wait.

The search starts by asking for up to two batches of envelopes at once. Each late request halves that allowance down to four envelopes. Each complete answer in time adds one, up to the number of slots in all batches. Only for the first batch can a second peer be asked for an envelope while the first is still answering. After four seconds since the request or its last timely chunk, a late answer in that batch no longer counts against the envelope allowance. Its full byte reservation stays in place until it ends.

Up to 10 batches of 32 slots are under way at once. Their blocks can come in any order, but the program gets them in the order of the chain, and up to three parts at a time, so that it can check one while it applies another. If the first block of a batch builds on something unknown, its peer has to show where that branch leaves ours. If it can't, all that it gave is dropped. The same goes for a branch whose payloads or columns nobody has, and then its peer isn't asked for blocks for five minutes if there are others, on this node's branch or ahead on another one. When all who are ahead are on other branches, the node starts again from the last final block, which all share, and first asks those whose head it doesn't have.

Whoever gave a block has to have what belongs to it. So with each peer that doesn't have it, that one counts for more, and its blocks are only given back after it was asked itself. If it keeps other columns than this node, any half of them will do.

A status is only a claim. For all that peers say to have, the node goes forward and says that it is syncing, so a single one that says to be ahead and never gives a block could keep it so for ever. So the node counts for how long it waited in vain for the next blocks, or for what belongs to them if nobody has it, while a peer said to be ahead. After a minute in all, that peer's head doesn't count for a minute, then for two, and so on up to 32. It doesn't count either if the peer says that there is nothing in the slots up to its own head, or doesn't have the block that it calls its head. Another status changes nothing of it, but blocks that get into the chain do. Meanwhile the peer stays, and is asked for what others have too, since an honest one that is too busy looks the same.

### Backward

Every block names the one before it, so an older block is right for sure once the next one is, but for its signature. Four batches are under way, from new to old. All that a program has to store to go on later is a record of 121 bytes. The specs let a peer cut an answer short without saying so. So where a parent is missing, the slots between are asked for once more before anybody is blamed. A peer whose blocks didn't fit four times in a row is only asked again when the others are no better: which side is wrong isn't known at that point, but a quick peer of another chain would answer first each time.

The slots before the oldest block that anyone gave may be empty, or somebody hides what is in them. So four peers have to say that there is nothing older, each about all of these slots at once. After a minute, one is enough.

### Single blocks

A name costs nothing, and anyone can make up many. So a peer can begin 8 searches, all together 64, and if there are so many, one of the peer with the most ends for one of a peer with fewer. What the node needs itself always finds a place. Whoever named a block is asked first, and nobody is asked for a name again for 30 seconds after four peers didn't have it. A search goes back 32 blocks. A longer branch is looked for from the last final block on.

### If it stands still

Something may still be wrong in all this. So if anything is left to do and somebody could be asked, but nothing was asked or applied for two minutes, the search begins again from the last block and the record, and counts that as `standstills` in the report. Every wait that has a reason is shorter. In the tests, one standstill is a failure.

### Limits

Every request says how many bytes its answer may have, and these count as taken from the moment when it is sent. The chain may take 256 MiB and single blocks 128 MiB. Only what the program needs next may take more, and at most 80 MiB, so that a full memory can't stop everything. If it still does, what is needed last makes room. Of the searches for single blocks, the first that doesn't wait for another one may take more, and each ends after a minute. There are never more than 96 requests.

### Numbers that make no sense

Peers and checkpoint servers can send any number, and in Blood a sum that wraps stops the program. So slots, blobs and places of columns are checked where they come in: a block of a slot that hasn't come yet, with more blobs than any fork plans, or not later than the block that it builds on is refused. If it came as an answer, that costs its peer 10 points. One slot more than the clock says is fine, since clocks differ. The oldest slot of a peer counts as at most the next one. After that, all sums over slots and bytes here stay small. The tests give the largest numbers to each function that takes some, and play 1,500 rounds of random answers with odd numbers in them.

### Checkpoints

`check_start` compares a state and a block from someone else with each other, with the network's settings and with a block that the user trusts, and refuses a state that is older than the weak subjectivity period. The periods are those in the specs' tables from Phase0 to Gloas.

### Tests and times

The tests play networks with honest, slow, silent, lying and withholding peers, invalid blocks, branches, empty slots, blocks of megabytes and restarts at any point. Each run has to end with the whole chain and without a good peer lost, and may never go over a limit.

Rare faults only show in many of them. Of 1.76 million networks with random seeds, one stood still for two minutes: a branch left in the middle of a batch, and the peers that gave the batch were doubted for a payload that only the branch had. That is corrected and has a test, and 735,000 more had no trouble. Earlier rounds found others, each of which has a test too.

354 mistakes were made on purpose, one at a time, and a test notices 346 of them. Of the last 116, 22 went unnoticed at first, and 19 of these needed a new test. Four hit code that did nothing, which is gone. The last four only cost time: they skip a check that saves work, or leave a value that is set anew before anybody reads it.

| Benchmark, on one thread of an AMD EPYC 7B12 | Time | For each block |
|---|---|---|
| 4,095 blocks | 1.0 ms | 0.24 µs |
| The same with 8 columns each | 3.2 ms | 0.79 µs |
| The same with all 128 columns | 18.4 ms | 4.5 µs |
| 4,095 older blocks with 8 columns each | 2.5 ms | 0.62 µs |
| A vote for a known block | | 0.04 µs |

The machine was quiet for this table. When it was measured again next to a later version, in turns and with other work on the machine, both took the same but for the noise. This includes making the answers, which takes 0.6 ms with 8 columns. All 128 columns are 528,000 messages, so one takes 35 ns. To check a signature takes 1.19 ms, more than a thousand times what this part needs for a block.

### What could be better

- It was only tried in made up networks. How long a batch should be, and how many should be under way, has to be measured on real ones.
- Memory is counted by the bytes that messages have, not by what the program needs for them after reading.
- If half of the columns are there, no more are asked for, and the program makes the others. That takes 250 ms for each blob. Where bandwidth is cheap, it may be quicker to ask for all.

## What a node keeps on disk

`storage` keeps signed blocks, payload envelopes, blobs, data columns, states and small named values in files of its own. Blood has two databases, `kv` and `bsqlite`. Both write a large value at least twice, free the space of old ones only by writing the rest anew, and have one user at a time. What a node stores is mostly large, never changes, and gets old all at once. So files that only grow, and that go as a whole, are simpler and write less.

### Files

    format                              version, network, a random number, how many slots a file has
    lock                                held by the program that has the folder open
    values/000000000000-000003.log      named values, and which block is final
    blocks/000015924224-000001.log      the newest blocks, in the order in which they came
    blocks/000015923200-000002.pack     final blocks, in the order of their slots, with an index
    envelopes/ blobs/ columns/          the same
    states/000015924256-52ad84…60.state one state
    keys                                half of each validator's public key as a point

A name has the first slot of the file, and then how often its slots were written anew. Blocks have 1,024 slots in a file and columns 64.

Each record has a head with a check of its own, a check of its body, its root, and its place. The checks (XXH64) start from the folder's random number, the file and the place. So a record that lands in the wrong place, or a file from another folder, is never taken for a good one. These checks find damage. They don't stop somebody who writes to the disk on purpose.

### What is final

Only one thing on disk says so: the finalized checkpoint, which is a named value. A node may set other values with it, such as the justified checkpoint, and they change together. Everything else follows from the parents that the blocks name, so no list of the chain can contradict the blocks. Blocks beside the chain are gone for readers at once. Their bytes go when their slots are packed.

The first block of the chain names the one before it. So when a node that has started from a checkpoint gets that one, it is final, too, and so is each one before it. Older blocks have to come in this order: those below a gap stay in logs, and nobody knows whether they are final.

### The order of writes

Each step is on disk before the next one begins:

1. A new file gets its content under a name that ends with `.part`, then `fsync`, then `rename`, then `fsync` of its folder. Only then is it used. When the node makes its folder, all folders above it are synced, too, as far as it may open them.
2. A batch goes to the end of its log, then `fsync`, then it is reported as stored.
3. The finalized checkpoint is on disk before anything goes because of it.
4. A pack is on disk before the log goes that it was made from. If a crash brings the log back, the pack's higher number says that it isn't needed.
5. States that are stored as a difference go first, then `fsync` of the folder, then the whole states that they needed.

Older blocks can make many windows final at once. `Store.trim` only finds out which, and `Store.pack_one` packs one of them. The task at the disk calls that only while nothing else is to be written.

After a crash only the last batch of a log can be torn. Each record says how much of the file was on disk before its batch. So if something is wrong before that place, it is damage, and it is counted. Behind it, it is a torn tail, and it is cut off. Two things can't be told apart: a last batch that was damaged later looks torn, and a log that was cut exactly between two batches looks like one that was never longer.

After an `fsync` that failed, nobody knows what the disk has, and trying again may answer that all is well. So the store then takes nothing more until it is opened again, and opening writes the last batch of each log once more. A write that the disk refuses, because it is full for example, is cut off, and the store goes on.

Damaged records are never packed, since that would give them a new check. `Reader.damaged` names them, and storing them again mends the file.

### States

A state is stored whole if there is no whole one of its fork in the 8,192 slots before it. Else its file has only what differs from that one: differences of balances, changed bits of participation, and changed stretches of the rest. So getting any state back takes two files and no chain of differences, and then the blocks up to the slot that is wanted.

Where the lists are in a state follows from the encoding of a state of zeros, in which only offsets aren't zero. A new fork needs nothing here. If this ever finds a wrong place, the difference gets longer and not wrong, and the check of the whole state is compared in any case.

Making a file for a large state takes a second. So a `Reader` does that, in a task of its own, while the store goes on with blocks. `Store.put_state` then only gives the file its name.

At a start, all threads help to get a state back (`Reader.state_parallel`). One reads 16 pieces of the file at a time, and all of them unpack these to where they belong. If the file is a difference, they copy what is as it was, a MiB of the new state each. Then every thread makes the pages of a part of the six longest lists, and those pages stay where they are. Most of the time goes into memory that nobody has touched before, so it helps that no page is copied afterwards. Whatever is wrong in a file or a list is still found, wherever it is.

Of the final states, the two newest stay, and older ones if the node asks for them. Of those after the finalized block, the newest 64 and all whole ones stay.

### Several tasks at once

One program has the folder, and one task writes. Any number of tasks read meanwhile, each through a `Reader`. What a reader looks for may move into a pack just before it opens the file. Then the file has gone, and it looks once more where the record is now. An open file stays readable until it is closed, so nothing changes under a reader.

### Times and sizes

Measured with real blocks of mainnet, 450 in 452 slots, and with states of 2,425,613 validators (341 MB in SSZ). One thread on a shared cloud machine (AMD EPYC 7B12) with lowest priority and other work on it. The disk is a network disk with ext4. What was read had been written just before, so the system still had it in memory.

| `conformance storage-times` and `storage-start` | In memory | On the disk |
|---|---|---|
| Store a block of 211 KB on average, with its `fsync` | 0.39 ms | 3.4 ms |
| Read it | 0.09 ms | 0.08 ms |
| Store 8 columns of a block, 103 KB in all, with one `fsync` | 0.09 ms | 3.0 ms |
| Read a column | 0.006 ms | 0.013 ms |
| Store the first state, whole | 1.0 s | 1.6 s |
| Store a state as a difference | 0.86 to 1.4 s | 0.6 to 2.0 s |
| Give its file the name, which is all that the store waits for | 0.05 to 0.2 ms | 1.5 to 5.0 ms |
| Get a state back | 0.4 to 0.8 s | 0.4 to 0.9 s |
| Make a block final, with 450 blocks before it | 13 ms | 19 ms |
| Pack 450 blocks and 960 columns | 16 ms | 45 ms |
| Open a folder with 1,056,768 blocks and the columns of 131,072 | 0.2 s | 0.2 to 0.3 s |

| What | Size |
|---|---|
| Blocks of a day, from these 452 slots | 0.58 GB, 1.51 GB without compression |
| 8 columns of a day, if each block has as many blobs as these 120 | 0.69 GB |
| A whole state | 157 MB |
| Difference to a state one epoch before | 0.5 MB |
| 14 epochs before | 0.8 MB |
| 32 epochs before | 1.2 MB |

Differences grow with the distance to the whole state. Up to 256 epochs may lie between them, and more than 32 weren't measured. The blocks of the large folder have 148 bytes and were made up for this. Opening reads only the index of a pack, so their size matters little. The program for the states needed 3.2 GB of memory at most, since a difference needs both states in memory; opening the large folder needed 0.2 GB.

## Validators that break the rules

`slasher` compares every vote and block that a node sees with those of the last 4,096 epochs. It finds two blocks of a validator for one slot, two votes for one target, and votes that surround others, and makes the slashings that prove it.

### One file for each epoch

Other slashers keep two tables: for each validator and each source, the lowest target above it and the highest one below. A new vote then needs one look into each. But a vote that comes in order changes a number for each validator, and one that comes late changes long rows. The tables are cut into thousands of pieces, and all of those with votes in them are written anew in each epoch.

Here, a file has the votes for one target. As long as a validator did nothing wrong, its votes have rising sources if they are in the order of their targets. So if a new vote excludes any of them, it also excludes the one right before it or right after it, and no other one has to be looked at:

- For a vote that comes in order, that's the validator's newest vote. One number for each validator in memory says what it was.
- A vote that comes late, or that surrounds something, starts a search in the epochs around it. It ends at the first vote of this validator.

All searches go through the epochs together, like a lift, and a step reads 64 epochs at most. So a stranger with many old votes makes the searches longer and not the steps, and holds up nobody else's. A search that isn't done is on disk with the rest.

An epoch keeps only votes that name somebody whom no other one there names, the longest first. The rest of a slot's votes name nearly the same validators as the longest one, so the file only says where they differ. The signatures stay as they came, for the slashing needs them.

### Files

    format                           version, network, a random number
    lock                             held by the program that has the folder open
    000000000812-000000041.page      votes and headers of epoch 812, from the 41st writing
    000000041.state                  the newest vote of each validator, open searches, and what was found
    000000041.log                    what came since then

`storage` keeps many records in one file, each with a life of its own. Here everything is written anew at the start of an epoch, and counts together or not at all. So these files have a folder of their own, with the same rules: `.part`, `fsync`, `rename`, `fsync` of the folder, and a check for everything that is read.

A step ends when the log has what it kept, after an `fsync`. When an epoch begins, the changed epochs get new files, then a new log and the state, and then the old files go. The state is what counts: files with a higher number are from a writing that never ended. So a stop at any moment loses only the batch of the step that it interrupts. After an error of the disk, the slasher takes nothing more until it is opened again.

Damage is counted and never accuses anybody. A damaged page loses its votes. If the state is damaged, the newest votes are found again in the pages.

### Limits

All are in `Config`. Memory is shared out between the newest votes, epochs that are in memory, votes that wait, searches and findings. If the files take too much, the oldest epochs go. Short votes get half of an epoch's room at most, so the long ones of blocks always fit. `Counts` says what there was no room for.

A slashing leaves only after `transition` has agreed with both signatures and the state. Findings stay on disk until a state refuses them, which it does when everyone in them has been slashed, or until they are older than the history.

### Tests and times

Random histories are compared with a slow search that looks at every pair of votes. The tests do this with 6,600 histories, of four types: with everything in memory, with little memory and few reads, with a short history, and with validators that vote seldom. Another 268,800 histories of the same types gave the same findings too. A simulated disk is stopped before and after every one of its steps, and each byte of the files is changed once. Of 51 mistakes made on purpose, one at a time, each is noticed by a test.

Measured with 1,000,000 validators, each of which votes once in an epoch, over 12 epochs, on a shared cloud machine (AMD EPYC 7B12) with the lowest priority and other work on it, on a network disk with ext4. The slasher uses one thread. Its limits are the defaults.

| `speed slasher`, for one epoch | Votes in blocks | Also what gossip brings | Every vote on its own |
|---|---|---|---|
| Votes | 256 | 61,370 | 908,589 |
| Votes that named somebody new | 101 | 4,256 | 908,397 |
| Taking them | 37 ms | 129 ms | 133 ms |
| 32 steps, one in a slot | 0.32 s | 0.62 s | 1.87 s |
| of these, the first, which writes the last epoch | 68 ms | 89 ms | 121 ms |
| the longest other one | 23 ms | 150 ms | 147 ms |
| Written | 6.0 MB | 9.8 MB | 225 MB |
| Files | 1.1 MB | 1.4 MB | 1.7 MB |
| Memory | 113 MiB | 114 MiB | 103 MiB |

Files are smaller than what was written, since longer votes take the place of short ones when the epoch gets its file. The second column has the votes in blocks, 16 aggregates for each of 64 committees in a slot, and each vote of two committees. The third has the votes in blocks and each vote alone, as a node gets them that listens to all subnets.

With the votes in blocks, 300 epochs came to 1.07 MB each, so 4,096 epochs would take about 4.4 GB. That many weren't measured. Each epoch took as long as with 12, but one step took 244 ms. Epochs stay in memory up to the limit, 512 MiB by default, and at the end there were 354 MiB. Opening the folder took 0.09 s. When 100,000 validators voted for an epoch 300 epochs back, the comparison took 32 ms, with all epochs in memory. How long it takes with most of them on disk wasn't measured.

## The HTTP server

`web` is a server and a small client for HTTP/1.1, on Blood's `std` alone. Blood has a package `http`, which `engine_link` uses. It keeps a whole answer in memory before it sends the first byte, and brings TLS and its cryptography along. A state has 248 MB on Hoodi as SSZ and 749 MB as JSON, so this server sends an answer while it is made.

One task looks after all connections, and none of them can hold it up, since it never waits for a single client. A request goes to one of 8 workers when all of it has come. The worker gives the connection back with whatever the client has not taken yet. Only an answer that is sent while it is made keeps its worker, and at most half of the workers do that at a time. Past that, a long answer is collected in memory first. So small questions are answered while others fetch states.

What a stranger can send has limits, all of them in `Settings`:

- **Room.** 256 connections, 64 of them listeners; 16 KiB for a head; 8 MiB for most bodies and 32 MiB for blocks with blobs; 256 MiB for all bodies that are on their way in or whose requests have no answer yet, and 1 GiB for answers that are being collected or on their way out. If there are too many clients, whoever takes longest goes first: one that has been silent for two seconds, that has sent half a request for as long, or that hasn't read its answer for 20. If there are too many bodies, one that is on its way for more than two seconds goes.
- **Time.** 10 seconds for a head. Bodies and answers get 20 seconds and then have to move at 64 KiB per second, or at 512 KiB per second if they keep a worker.
- **Form.** Two lengths, a length beside chunks, spaces in the names of fields, or a bare line feed end the connection, for these are how requests are smuggled past others. An answer that fails halfway is cut off, so nobody takes it for a whole one.
- **Names.** The server listens on 127.0.0.1 unless told otherwise, and can be given the only names that it may be called by. That keeps out web pages whose own name leads to this machine. A page can also send plain forms anywhere without asking, so a body has to say that it is JSON or SSZ.
- **Web pages.** Browsers say which page a request comes from. If that isn't a page of this server, the answer is 403, before the request does anything. The page couldn't read the answer anyway, but making it takes time. All servers do that, the key manager as well as the node, for 127.0.0.1, `::1` and all other addresses.

Listeners get each event once it is there, and a comment every 15 seconds. One for whom 4 MiB wait is cut off, and the others notice nothing. `Remote.stop` lets the answers that are being made go out, for at most 5 seconds.

The client keeps one connection and has limits of the same kind. It asks again on a new connection only if the old one ended before any of the answer came, and only what may be asked twice.

## The Beacon API

`beacon_api` answers 99 kinds of requests of the [Beacon API](https://github.com/ethereum/beacon-APIs). It doesn't know where a node has its blocks and states. What it asks is in three services: `Chain` for blocks, states and the node itself, `Work` for whatever validators ask for and hand in, and `Records` for what explorers and light clients want. A node can start with `Chain` alone: the others have layers without anything, which answer 501.

The JSON of every container comes from the same derive as its SSZ. Fields, their order and the forks they belong to are written once. Two marks are for names or numbers that the API has in another way than the specs. Numbers are text in this JSON, and the reader takes nothing else.

Long answers are never whole in memory. A `Walk` remembers how far a state has been written, in JSON or in SSZ, and the writer goes on from there once the last part is sent. The offsets in SSZ stand before the data that they lead to, so the length of each list is worked out first. With Hoodi's state, SSZ in one piece took 666 and 714 ms and in parts 294 ms. Even copying it once into new memory takes half a second on that machine.

`conformance api-speed` asks over real connections for a state of Hoodi with 1,737,025 validators. The server and the client were in one program, on a shared cloud machine (AMD EPYC 7B12, 32 threads) with other work on it, with 6 threads and the lowest priority. The times are medians of five, from the question to the last byte.

| | Size | Time |
|---|---|---|
| All validators, JSON | 833 MB | 841 ms |
| All active validators, JSON | 519 MB | 579 ms |
| One validator in 1,000, JSON | 0.8 MB | 4.5 ms |
| All balances, JSON | 73 MB | 191 ms |
| All balances, SSZ | 28 MB | 103 ms |
| The state, SSZ | 248 MB | 294 ms |
| The state, JSON | 749 MB | 735 ms |
| Committees of an epoch, the first time | 10 MB | 140 ms |
| The same again | 10 MB | 35 ms |
| Attester duties of one validator in 1,000 | 0.3 MB | 1.6 ms |
| Proposer duties | 5 KB | 0.3 ms |
| Sync committee duties of one validator in 1,000 | | 1.1 ms |
| Whether the node is synced | | 0.3 ms, 99 of 100 within 0.5 ms |
| The same while all validators or the state are sent | | 0.3 ms, 99 of 100 within 0.5 ms |

The machine's other work matters a lot: in two earlier runs, all validators took 1.2 and 2.8 seconds. Nothing here computes roots or blocks beside the API, as a real node does, so these times can't be compared with those of whole clients.

The description leaves some things open, and clients differ in them. Here, a validator whose balance is gone is `withdrawal_done` if its effective balance is zero, as in Lighthouse and Nimbus. Duties leave out validators that the state doesn't know, so one new validator doesn't cost the others their duties. If some things in a list are refused, the rest is taken, and the answer names each that failed. A block that was published but can't be imported gets 202.

`conformance api` asks for the states, blocks and duties of 751 chains from the official tests (`sanity` and others of the minimal preset, all forks), and compares the answers with the files: SSZ byte for byte, JSON by reading it back, and votes and proposers with what the blocks say.

Not there yet: the selections for committees and sync committees, which are for validators with split keys, answer 501. Of old versions of a route, only those are there that programs still use.

## Keys of the network

Node records, discovery and libp2p use the curve secp256k1. `pkg/secp256k1` binds [libsecp256k1](https://github.com/bitcoin-core/secp256k1) for that, since secret keys are used on data that others choose, and that library is built and tested to take the same time for all of them. Its own test for this (`ctime_tests.c`, under MemorySanitizer) reports nothing for the build that `tools/get_secp256k1.sh` makes, except that this test has no assembly.

The library hashes the point of a key agreement. Discovery wants the point itself and RLPx its coordinate x, so a C file of a few lines (`shim.c`) gives the library a function that hands the point out. It has no branch and no table.

A public key is kept as its two coordinates and not in the library's own form, which may change with each release. So keys can be compared, and a node's ID is the hash of the bytes that are there. A `SecretKey` holds its own blinded context and its public key, and has to be wiped.

## Node discovery

`pkg/discv5` speaks [discovery v5.1](https://github.com/ethereum/devp2p/blob/master/discovery/discv5/discv5.md) and knows nothing of the consensus layer: `eth2`, `attnets` or `cgc` are entries of a node record like any others, which the caller sets and reads as bytes, numbers and bits. So an execution client can use it as well.

The beacon node uses the same fork schedule for `eth2` and `nfd` in its signed record. A [blob parameter change](https://eips.ethereum.org/EIPS/eip-7892) can change the next digest while keeping the fork version. When choosing between otherwise equally useful peers, it prefers one whose next epoch, version and digest all agree with its own. A missing digest ranks between agreement and conflict. A difference alone never causes a disconnect before the fork.

`Discovery` is a value without a socket, a clock or random numbers of its own. The caller brings packets with the time and gets back packets to send and events; all random numbers come from one seed. The package has no capabilities, so the compiler refuses code in it that would touch the network. `pkg/discv5_udp` adds the socket in about 100 lines. The tests run whole networks of nodes in one thread, lose packets, send them twice and change them.

What keeps others from using or stopping a node:

- **No amplification.** A packet that can't be decrypted is answered with 63 bytes, and is itself at least that long. Everything longer goes only to a node that has answered a challenge from its address.
- **Floods.** Each IPv4 address, and each 64 bits of IPv6, may send 50 packets per second and 100 at once. That is checked before anything is decrypted. At most 8192 addresses are watched, and all others then share one limit. Answers to our own questions always get in.
- **A bound for everything.** 1000 sessions, 1024 open challenges, 256 open questions, 8 of them to one node and 16 to one public address, 8 lookups with at most 64 questions each, and 16 nodes in each of the 256 buckets. The oldest goes first.
- **Packets in another node's name.** A session belongs to a node and its address. It stays when a packet can't be decrypted, and a wrong handshake doesn't end the challenge.
- **False nodes.** A node is named to others only after it has answered us. Nodes that others name count only at the distances that were asked for, with an address that the sender can know, and with a port above 1024. At most 2 nodes of one network (24 bits of IPv4, 64 of IPv6) are in a bucket and 10 in the table, except in private networks.

A node sends the same packet again after a second without an answer. If that was a handshake, the message follows it in the new session, since the handshake may have come and only its answer may be lost.

**Two addresses.** A record can name an IPv4 and an IPv6 address. A node that calls gets into the table if its packet came from the address of that kind in its record. A node with both is asked over IPv4 first, since a socket for both says nothing about whether the network behind it has IPv6 too. If it is silent there, the same question goes to its other address, and the table keeps the one that answered. So a question to a node that is gone takes four seconds and not two if it has both. The second address counts as named by the node at the first one: a record with a public and a private address doesn't make anybody send into their own network. The limits for networks also hold when a node gets another address, by a new record or by being silent.

**Checks.** The table pings a node ten seconds after it answered a ping, then after 20, and so on up to five minutes. Only a pong puts that off, because only a pong says which record the node has: in a small network the nodes answer each other's lookups all the time. The ping carries the number of the own record. So a node whose record has changed is due to ping all others at once, four with each tick and none twice within ten seconds, and they then ask for the record. In simulated networks, this is the time until all others have a changed record, for ten changes, and the number of checks in an hour without changes, of all nodes together:

| Nodes | Time, mean | Time, longest | Checks in an hour |
|--:|--:|--:|--:|
| 2 | 1.1 s | 9.1 s | 24 |
| 5 | 1.1 s | 9.1 s | 240 |
| 12 | 1.3 s | 9.1 s | 1,584 |
| 24 | 1.5 s | 9.1 s | 6,624 |

The longest times are those of changes that came within ten seconds of a check.

The mask over the header isn't a secret, because everybody knows the node ID that is its key. So that part of AES uses a table. The messages are encrypted with `std.crypto`'s AES-GCM.

Times, the best of five runs while other programs kept the machine busy (`speed discovery`):

| | |
|---|---|
| A ping with the handshake for it, four packets, both nodes together | 0.30 to 0.33 ms |
| A ping and its answer in a session, both nodes together | 3.4 to 5.6 µs |
| Write or read one packet, from a ping to 1280 bytes | 0.4 to 1.4 µs |
| Challenge an unknown node | 0.7 to 1.1 µs |
| Read a node record | 46 to 61 µs |
| Sign, verify, agree on a point | 38 to 48, 46 to 65, 45 to 54 µs |

Not written: the topics that the specification sketches, whose messages are ignored.

## Connections between nodes

| Package | What it does | What it may do |
|---|---|---|
| `pkg/libp2p` | Addresses, names of peers, multistream-select, Noise, yamux, mplex, identify and ping: `Connection` is one whole connection | Nothing |
| `pkg/libp2p_gossip` | Gossipsub 1.0 to 1.2: `Gossip` is the router of all topics and peers | Nothing |
| `pkg/libp2p_reqresp` | The consensus layer's requests and responses as bytes, with a limit for each kind and fork | Nothing |
| `pkg/libp2p_node` | `Host` brings these together for all connections. `Node` has the sockets for TCP and QUIC, and `Service` runs a `Node` in a task of its own. | Network, clock, random numbers, tasks |
| `pkg/libp2p_quic` | The same connections over QUIC, see below | Network, clock |
| `pkg/libp2p_ngtcp2` | The C code for QUIC | Calls of ngtcp2 and OpenSSL |

All but `Node` and `Service` are values that get bytes and the time and give bytes and events, so the tests connect whole networks in one thread, cut their bytes at any place and say what time it is. The caller says which streams it wants and how much of a response it has used.

**Encryption.** The library's X25519 and ChaCha20-Poly1305 say of themselves that secrets don't change how long they take. We haven't checked that. The key of the node signs the key for Noise once, at the start.

**Two ways to have streams.** Over TCP this node names yamux first and mplex second. The specification wants every node to have mplex there, and Teku (as it is set up by default), Nimbus and Lodestar have nothing else. With mplex nobody can tell the other side to wait. So a stream gets the same window as with yamux and one message of 1 MiB more, and one that brings more than that is cut off, but the connection stays. Only a peer that goes beyond the limit for all its streams loses it. What comes for a stream that has gone is passed over, since the other side can't have known.

**One slow or hostile peer can't hold up the others.** Everything that waits has a limit in bytes:

- A stream has a window of 256 KiB, or 1 MiB for a response, and all streams of a connection may hold 32 MiB. A window grows again only when the caller has used the bytes. With yamux, a peer that sends more than its window loses the connection.
- 128 KiB are encrypted ahead for each connection. The rest waits as it is, so a small message can pass a large response, because the streams take turns.
- A buffer for more than 64 KiB of which less than a quarter is in use gives the rest back. Each connection looks at that every 700 ms, so a long message costs its room only while it is there.
- A peer may have two requests of a kind open, and as many of ours. After ten seconds without progress a request has failed.
- At most 32 MiB of responses wait for a slow reader, and one more chunk, however many it has asked for, and 512 MiB for all peers together. 128 MiB of these go to whoever comes first, and each of 200 peers has 2 MB for itself, which nobody else can use up. A caller hears of a request, and after each chunk of the next ones, once there is room for 1.5 MB of them or for one chunk of any size. What was promised to one stream counts as sent for the peer's others, so none of them can take the room of a chunk that was asked for, and they take turns. Who doesn't wait may find no room. A stream on which so much waits has to take 64 KiB in every ten seconds, or it is given up.
- 200 connections over both transports together, 32 of them getting ready, 8 from one address, and 16 from one network (24 bits of IPv4, 48 of IPv6). An address can call 16 times at once and then once in five seconds, a network four times as often at once and ten times as often after that, and all together 128 times and then 50 times in a second. A quarter of the 128 is there only for addresses that haven't called lately. Whoever calls more often is cut off before any key is used. If somebody new comes when 32 are getting ready, one that came over TCP has to go: the oldest one of the address that has the most of them. So silent sockets keep nobody out. A quarter of the 32 places is always there for QUIC.
- A peer may begin an RPC of 12 MB, but what has come of all RPCs that aren't whole may have 128 MiB together. Every 700 ms this side looks at that, and as long as it is more, the peer whose RPC began first has to go.
- 8,192 commands with 64 MiB may wait for a `Service`. Beyond that `tell` gives the command back, and `tell_in_turn` waits for room. `backlog` says how much waits. If nobody takes a node's events, it reads nothing from the network any more, but it still obeys commands: whoever takes the events may be waiting for room for one.
- `libp2p.reqresp.Limiter` says how long an answer has to wait when a peer asks for more than its quota. The caller has to ask it, since only the caller knows how much an answer will be.
- Gossip that waits for a peer is limited to 32 MiB and to two seconds, or five for our own messages. After that the peer has it from somebody else. Messages without a verdict and those that are kept for others have 128 MiB each, counted with all copies of them. One peer gets a quarter of the room for a verdict, and votes leave some of it to blocks, payloads and columns. After 30 seconds a message waits no longer.
- What was announced as longer than its kind can be is refused before anything of it is unpacked.
- Whether a message is of use is only known once it is unpacked and hashed, unless it came in the same form before. So a peer may send 32 MiB of what nobody needs, and 4 MiB more in each second: copies of its own messages, copies that come when the message is long gone, and what gets the verdict `Ignore`. After that, nothing of it is unpacked for a while. If all together have sent 128 MiB of it, those above the average have to wait.
- If a peer cuts off the stream for this side's gossip, it gets another one and hears again what this side follows. After the fifth time the connection ends.

**One connection for each peer.** If two nodes dial each other at the same time, both keep the one that was dialed by the node with the smaller name. So they agree without a word. A peer that comes a second time in the same direction is turned away, unless it comes over QUIC and was there over TCP.

**Gossip.** Peers get scores with the formulas that Lighthouse has published and Teku uses too. Unlike in Teku, it costs nothing here if a peer delivers too few messages, since wrong numbers for that would punish good peers. Once a minute a mesh for blocks, payloads or columns swaps its slowest peer if that is 40 ms slower than the quickest, as in libp2p-rattle.

Who leaves a topic asks not to be grafted there for ten seconds, and each graft before that costs points. That word comes right after the one that the peer doesn't follow the topic any more, so by then it's out of the mesh. Until December 29, 2026 this node took it as meaningless in that case and grafted too early. With slots of 12 s, hardly any topic is followed again so soon. With slots of 2 s, validators change their vote topics in each slot, and after 20 slots two nodes had lost so many points with each other that all meshes between them ended for a minute. If one was started again in that minute, it grafted about 290 topics, of which it couldn't know that. Then the other one didn't listen to it for almost a minute, and it made blocks for a chain of its own. Now the rest counts in any case. This side also waits a heartbeat longer than it was told, since the other one has noted the rest later. Rust-libp2p does both.

Times, each the best of five, from six runs on an AMD EPYC 7B12 with 32 threads (`speed libp2p`, lowest priority). Other programs made a load of 15, so the runs differ much:

| | |
|---|---|
| Open a connection until streams can be opened, both nodes together | 0.54 to 0.93 ms |
| One stream in memory, encrypted and decrypted by one thread | 520 to 930 MB/s |
| Write, and read, a response of 8 MB that can't be compressed | 1.5 to 2.4 GB/s each |
| A response of 32 MB between two nodes over loopback, one thread for each, until the caller has it | 303 to 417 MB/s |
| Check a gossip message of 240 bytes, unpack it and pass it on to 7 peers | 1.2 to 2.3 µs |
| Each further copy of it, before the hash below | 0.3 to 0.6 µs |
| The same for 100 KB | 101 to 113 µs |
| Each further copy, before the hash below | 68 to 69 µs |

With a load of 21 the response between two nodes came with 228 to 331 MB/s.

The times for gossip leave out encryption and the checks of the consensus layer. IDONTWANT keeps most long copies away.

**Copies.** A message's name is a hash of what is packed in it, so whoever wants to know if a message is there has to unpack it first. Most copies come with the very same bytes, though. So `Messages` also keeps a hash of the packed bytes of each message, as it came first, and a copy in that form is known without unpacking. The hash is SipHash with a key that only this node knows, so nobody can make two messages that look the same. The topic belongs to it, because a message for another topic is another message even if its bytes are the same. A message in another form is still found by its name. Only the first form of each is kept, so nobody can fill the memory with others, and it is forgotten together with the name. What a copy costs its sender stays the same: the bytes that it would have when unpacked count against the limits above, and a copy of a wrong message counts as a wrong message. An own test sends the same RPCs at random to a router with these hashes and to one that always forgets them, and compares all scores, events and counts.

Programs from before and after took turns five times on the same machine with 32 threads, at a load of 2.8 to 2.9. These are the medians in µs, each a program's best of five:

| `speed libp2p` | Before | Now |
|---|---|---|
| A message of 240 bytes, passed on to 7 others | 1.3 | 1.4 |
| The same, and 7 copies of it | 4.2 | 2.6 |
| 100,000 bytes, passed on to 7 others | 104 | 122 |
| The same, and 7 copies of it | 581 | 274 |

So the first copy already pays for the hash. A long one takes 22 µs in place of 68, most of them for the hash.

Not written: exchange of peers through gossipsub, which the consensus layer doesn't use.

**With others.** `apps/peer_probe` talked with eth-cl-rattle and eight other clients; [the table](TESTS.md#with-other-clients) says what worked. Four things came out of it: nodes without yamux, which had no way to speak with this one, peers that name the first slot of which they have blocks, a peer that cut off the stream for gossip, which ended the connection here, and calls over TCP that nobody took, which looked like connections that broke. A request for blocks before that slot is refused, so the probe asks for none. Before a peer lets another one stay, it looks at the status: the digest has to be the same, the head may be at most a slot ahead of the clock, and what is final has to be on the same chain. The probe's status is true: its head is the last block that it has been given, however old. All peers took it. It passes no gossip on, because it can't check any signature, and says goodbye before it goes.

## Connections over QUIC

`pkg/libp2p_quic` is the second way to a peer. With QUIC, encryption and streams come from one protocol over UDP, so a connection is there at least one round trip earlier, and a lost packet holds up only the streams that it was for. Many nodes offer both ways.

| | |
|---|---|
| `Endpoint` | All connections over QUIC of a node. It gets packets and the time, and gives packets, events and the next time at which something is to be done. It has no socket and no clock. |
| `Connection` | The streams of one of them, with the functions and events of `libp2p.Connection` |
| `Port` | The one UDP socket of an endpoint. Packets are read and written in batches. |
| `Wire` | A connection over either transport, so that a node can treat all alike |
| `read_certificate` | Who the peer is, or why its certificate is refused |

**What is trusted.** [ngtcp2](https://github.com/ngtcp2/ngtcp2) 1.27.1 speaks QUIC, and [OpenSSL](https://github.com/openssl/openssl) 3.5.10 does TLS 1.3. `tools/get_quic.sh` builds both without what isn't used. Between them and Blood is `shim.c` in `pkg/libp2p_ngtcp2`, 1,350 lines of C. Bytes are copied at this border in both directions, so C never keeps an address of Blood's memory. Connections and keys are linear values there, and the compiler refuses a program that doesn't free them. The C code decides nothing: it takes any certificate, and Blood refuses it before the next packet goes out. ngtcp2 stops the whole program if one of its own checks fails, which is better than to go on with wrong memory. One such check is that time never goes back, so `shim.c` sees to that.

**Certificates.** Each side shows one certificate that it has signed itself. An extension in it has the key of the node and its signature over the certificate's key. This is read in Blood: DER in its strict form, one certificate of at most 8 KiB, version 3, valid now, its own signature right, libp2p's extension there once and its signature right, no other critical extension, and only the algorithms of TLS 1.3. After that the peer has a name, which has to be the expected one. Peers with keys of other kinds than secp256k1 are named but not taken, since no Ethereum node has one.

**Strangers cost little.** Everything has a limit:

- 200 connections, 32 of them getting ready, and 8 from one address, or from one network of IPv6 (/64). New calls are counted together with those over TCP. An address that hasn't been proved can make this side answer 16 times at once and ten times in a second, all such together. If all places for handshakes are taken, somebody new whose address is right gets that of the oldest one, first from the address that has the most.
- From 16 open handshakes on, or two from one address, a peer first has to come back with a token, which it only gets if its address is right. For that this side keeps nothing.
- Before an address has proved itself, it gets at most three times as many bytes as it has sent. A first packet of less than 1,200 bytes gets no answer.
- A peer may have 128 streams open, 256 KiB on the way on each and 8 MiB on all together, until the caller has used some of it. At most 64 KiB of a stream that aren't sent yet are in C, and the rest waits in Blood. A stream on which so much waits has to take 64 KiB in every ten seconds, or it is given up.
- ngtcp2 limits the bytes of a stream that come before others, but not in how many pieces, and it keeps 28 bytes for each byte that lies alone. So `shim.c` counts what each connection takes up. One that wants more than 16 MiB is over, and if all together want more than 256 MiB, the one with the most is. What the peer hasn't acknowledged counts, too.
- A handshake may take ten seconds, and a peer that is silent for 30 seconds is gone.
- A connection that has ended is remembered for a moment. Packets that still come are answered with the last one again, ever more seldom.

**Both ways in one node.** `Node.open_quic` gives a node of `pkg/libp2p_node` its socket for QUIC, beside the one for TCP. From then on both kinds of connections are the same for the rest of the program, but for the address in `Connected`:

- `Settings.most`, `most_unready` and `most_from_one` count both together. The endpoint knows how much room TCP has left, so a call that finds none costs no handshake.
- There is one connection for each peer, whatever it runs over. If both nodes dial, the one with the smaller name has its way, as over TCP alone. If one of them dials both ways, QUIC stays.
- `Node.dial` takes both addresses of a peer. It tries QUIC alone. If the peer isn't ready after two seconds, or the attempt fails before, it goes on over TCP, and the connection keeps its number, so the caller sees nothing of it. If somebody else than expected answers, it's over. 1,024 peers that took too long are remembered for an hour and dialed over TCP at once.
- The node waits no longer for its sockets than until QUIC has something to do. When the UDP socket takes no more, it waits for the word that there is room.
- What a node says just before it leaves goes out before the end. A node that closes tells its peers over QUIC, since the system does so only for TCP.

The program puts the addresses that others may use into `Settings.addresses`, which identify gives out: `Multiaddr.from_tcp` and `libp2p.quic.quic_address` make them. The node record is for `pkg/discv5`: `Entries.set_address(name, address)` with the names `tcp` and `quic` writes the entries, `quic6` for an address of IPv6, and `Record.address_v4` and `address_v6` read those of others, as `Node.dial` takes them.

**Without QUIC.** All that is C is behind the service `libp2p.quic.Engine`, and lies in a package of its own. A program that wants QUIC depends on `libp2p.ngtcp2` and provides `libp2p.ngtcp2.Live`. Any other provides `libp2p.quic.Engine.Missing`. Then `open_quic` fails, the rest works over TCP, and neither ngtcp2 nor OpenSSL is needed or linked. `apps/speed` is such a program.

**After a restart** a node has the same secret for telling peers that it has forgotten them, so they don't wait until the connection is silent for too long. The secret is made from the node's key.

**With others.** eth-cl-rattle v0.5.1, whose QUIC and TLS are its own, was dialed by `apps/quic_probe` and has dialed it, both on one machine. Each side found out who the other is, and the Rattle node asked for identify and got its answer. No other client was tried, and with others there were only single connections so far, not a whole node with gossip over QUIC.

**How it is tested.** Whole networks run in one thread, and lose, repeat, reorder, cut and change packets. `check_shim.sh` runs the C code alone with sanitizers for addresses, leaks and undefined behavior, also with both libraries built like that; memory and random numbers fail there at each place in turn. For each of the checks and limits above, a mistake was put in on purpose, and a test has noticed it.

Times, the best of five, from three runs on an AMD EPYC 7B12 with 32 threads and a load of 12 from other programs (`quic_probe speed`, lowest priority). The same program gave TCP the same work:

| | QUIC | TCP with Noise and yamux |
|---|---|---|
| Open a connection until streams can be opened, both sides together | 1.5 to 1.6 ms | 0.56 ms |
| One stream of 32 MB in memory, encrypted and decrypted by one thread | 405 to 435 MB/s | 744 to 772 MB/s |
| The same over loopback, one thread for each side | 460 to 647 MB/s | 776 to 918 MB/s |
| A response of 32 MB from one whole node to another over loopback, one thread for each | 355 to 379 MB/s | 408 to 440 MB/s |

So QUIC costs more in all of this: one thread does about 640 handshakes in a second, both sides counted, and moves a little more than half as many bytes. Between whole nodes less of that is left, since they also unpack the response and hand it on. What it saves is time on the way. OpenSSL and ngtcp2 take about 70% of a handshake, a fifth of that for a key exchange that quantum computers can't undo (X25519MLKEM768), and reading both certificates takes about 17%. Each packet of at most 1,452 bytes is encrypted by itself, while Noise has records of 64 KB. With a load of 19, QUIC took 2.1 to 2.4 ms for a handshake, and these shares are from then.

Not written: moving a connection to another address of this side, QUIC version 2, and data in the first packet. A socket for all addresses of a machine that has several doesn't know at which of them a packet came in, so the answer may leave from another one. IPv6 was tested without a network.

## Port mapping

In a home network, others can only connect to a node if the router passes their connections on. `portmap` asks it to, with UPnP or with NAT-PMP, and most of it is functions from bytes to bytes: the search, the description, the requests over SOAP, the datagrams of NAT-PMP and Linux's table of routes. `Mapper` adds the sockets. A program calls `step` from a task of its own, and it says when it wants to be called again. The time comes from the caller, so a test runs through an hour at once.

The router is trusted no more than another node:

- Only the default gateway counts. A datagram from another address is thrown away, and so is one from another port with NAT-PMP.
- What it says about where to go next has to be on its own IPv4 address. Names, other hosts, TLS and redirects are refused.
- Answers have limits: 2 KiB for the search, 64 KiB and 2,048 elements for the description, 16 KiB for the rest. The small XML reader knows no types of documents, so nobody can define entities.
- Each exchange has 3 seconds at most, and a step no more than its caller gives it.
- It can't keep the node busy. A restart is believed once in a minute at most, a mapping is renewed after a minute at the soonest, and a router that left ports unmapped is searched for with pauses that grow from half a minute to half an hour.

A mapping is asked for an hour and renewed after half of it. If the router only maps for good, it is asked again every half hour, for it may have lost the mapping. If a port is taken, a router with version 2 of the service looks for another one, and for others three high ports are tried. A gateway with NAT-PMP says how old it is. If that goes back, it was restarted, and all mappings are asked for again. After three exchanges without an answer, the router is searched for anew.

The address of this machine that goes into a mapping is the one in the closest network that has the gateway in it. In many clouds a machine is alone in its network, so then it is the only one that belongs to no other interface. If there are several, nothing is asked for, and the program needs the setting.

`outside` gives the ports for the node's record, and the address that the router names. The address is only a hint: the router may lie, or stand behind another one. In the second case it isn't public, and `outside` leaves it out.

The tests use a made-up router on 127.0.0.1, which speaks UPnP or NAT-PMP, has ports that are taken, maps only for good, starts anew, falls silent, floods, redirects, or shows a page to log in. No real router was asked yet. Of 87 mistakes made on purpose, one at a time, each is noticed by a test.

## Fast confirmation

A block is final after two epochs. The fast confirmation rule says after about a slot which block can no longer be replaced. It holds if votes arrive within their slot and no more of the balance is dishonest than the network's settings say, which is a quarter. The execution client gets the answer as its [safe block](#the-safe-block).

**No pass over the validators in most slots.** The specs go through committees, and through all votes, again for each block and each question. But fork choice has the votes for each block already, weighed with the same checkpoint. And a validator attests once in an epoch, so at most twice in the slots that matter, which are those of the last slot's epoch and of the epoch before. A table with a row for each slot of one epoch and a column for each slot of the other says how much balance has which pair of seats. Whoever attests twice counts in the later slot as soon as that is over. So the sums of all ranges come from that table, which stays the same for an epoch: how much could vote against a block, and how much attests in the slots that stayed empty before it. Validators that are known for two votes at once are few, and are looked at one by one. So are the votes of single slots, but only after an empty slot, and for the target of an epoch that has just started. There are at most three sets of balances: those of the two checkpoints, and those of the head.

If a block's parent is from before these two epochs, everyone's balance counts as what could vote against it. Before Izar that is what the specs say too, since such a range has a whole epoch in it. From Izar on it makes the rule a little more careful.

**What stays between slots.** The balances at a checkpoint, the slot in which each validator attests, and the table of both. They only change with the epoch, the branch, or a slashing in the head's chain. `prepare` makes one of them at each call, so that a node can do it ahead of time and stop between any two.

**Where a node isn't like the specs' examples.**

- `on_slot` can be called more than once in a slot. The variables move on once, and what is confirmed can become more.
- If a node was off when an epoch started, nobody has confirmed the chain again. It goes back to the final block then, and waits for the next epoch. The official cases of Fulu, which were looked through for it, have a call in each slot, so they don't say anything about this.
- If something fails, or the confirmed block is no longer in the store, only what is final counts. Only one thing is no failure: a state that rests and has to be made again. What was confirmed stays then, and the rule has another try in the same slot.

**Tests.** The official cases are passed with and without forgetting what is final. A slow version has the names and the steps of the functions in the specs, and is compared after each slot on random chains: with votes that are late or missing, empty slots, branches, slashings, optimistic payloads, late payloads, and upgrades to Gloas and to Izar in the middle. In half of the slots, each number that a decision could ask for is compared too, since most wrong numbers don't change what is confirmed. In half of the chains, the rule's variables are sometimes set to other blocks and checkpoints, for conditions that hardly ever decide by themselves. A third kind of test tries the promise itself, in a network with two views: honest validators see one, and the node with the rule sees the other. To the node, the dishonest ones vote for the head. To the others, they vote for a rival, which they often keep back until it has more votes. Almost half of the proposers help them. What was confirmed once has to stay in the chain of those who vote.

Then 63 mistakes were made on purpose, one at a time, and at least one test notices each. The first version of the tests had missed 15 of the first 43. The comparison of all numbers, and tests that set up single conditions, came from that. One of the 15 changed nothing at all, because the code was of no use, and that code is gone.

How a node uses the rule has tests of its own in `apps/beacon`: which block is the safe one in each slot, when the rule may run, a pause, a restart, and a state that has to be made again.

Times with 1,700,000 validators in Fulu, `speed confirmation`, 12 threads of an EPYC 7B12 with 32 on 16 cores, at a load of about 3, the middle of each kind of slot over two epochs, in the best and the worst of three runs. Before, nothing was made ahead, and each slot went through all votes; that is from one run on the same machine:

| Call | Before | Now |
|---|---|---|
| In most slots | 22 ms | 14 to 15 µs |
| The longest of these | | 4.4 to 5.1 ms |
| In the first slot of an epoch, in which the chain is confirmed again | 91 ms | 1.0 to 1.7 ms |
| In the slot after it | 94 ms | 3.7 to 4.8 ms |
| One piece of the work ahead, 12 in two epochs | | 9.4 to 10 ms |
| The longest of these, the shuffle for the next epoch's committees in the last slot of an epoch | | 113 to 118 ms |

What could be better: the shuffle has one thread. It runs in the last quarter of a slot, and only if there is nothing else to do, but what comes while it runs has to wait for it. The chain needs the same committees for the votes of the new epoch, so it is work that comes earlier, and not more.

