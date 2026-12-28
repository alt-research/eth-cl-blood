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

## Slots and blocks

`transition.process_slots` and `process_block` change a state in place, and `state_transition` is both with the block's signature and state root. What many of their steps ask for stays in a `Context`: the proposer, the balance and the effective balances of an epoch, committees, the places of keys, and public keys as points. Each of these notes the block that decided about it, so one context can serve several branches.

Processing doesn't check signatures. It leaves claims in the context, each with who signed what, and `Context.verify_claims` checks all of them in one batch. A caller that refuses a block drops them.

Most of that check goes into adding up public keys, since a block of a large network has votes of more than 30,000 validators. The sum of a whole committee is kept, and the keys of those who didn't vote are taken off it. `Context.learn_committees` makes the sums of a slot while a client waits for the block.

Made up states are small, so `conformance replay` also applies the blocks of a real network and compares each state root. It found two mistakes in what the context keeps from one epoch to the next, before the official tests ran again on that version. They notice the first one, with old effective balances, in 20 cases. The second one, in `learn_committees`, only shows when a client works ahead.

| Blocks of real networks, one after the other, on one thread | Hoodi, 1.74 million validators | Sepolia, 2,089 validators |
|---|---|---|
| Blocks with the right state root and signatures | 403 of 403 | 423 of 423 |
| A block, if nothing is done ahead | 71.0 ms (50.7 to 206.8) | 5.9 ms (4.9 to 9.9) |
| A block, with its committees added up before | 24.5 ms (18.4 to 129.2) | 5.9 ms (4.8 to 9.8) |
| Adding up the committees of a slot | 37.9 ms (31.3 to 49.8) | less than 0.1 ms |
| The first block of an epoch, with the end of the last one | 361.5 ms (317.5 to 616.8) | 39.6 ms (33.6 to 43.8) |
| Our Rattle client v0.1.0, all blocks | 56.0 ms (47.9 to 862.3) | 7.3 ms (6.0 to 110.5) |

These are the middle and the range, without the first 32 blocks, which read public keys for the first time. Other programs ran on the machine, fewer of them while the Rattle client had its turn. Its times also have the reading of the block, which ours leave out. So on Hoodi ours is slower, unless the sums are made ahead.

## The program

`beacon apply` takes a real state and the blocks after it from files. It checks all of a block but what its transactions do: the transition, the signatures, the state's root, and before Gloas the payload's hash. Each block names its parent by a root that contains the state's, so a chain of valid blocks also says that every state between them is right, across epochs too.

With more than one thread, the state's root is worked out beside the signatures. Neither needs the other, and the copy that is hashed shares its memory with the state that the signatures are looked up in.

Medians in milliseconds, without the first 32 blocks, one number for each run. The programs ran one after the other on an EPYC 7B12 with 32 threads on 16 cores, at the lowest priority beside other programs. The load average was between 10 and 27 where it was noted, so runs differ a lot:

| 403 blocks of Hoodi, 423 of Sepolia, all valid | Threads | Hoodi, a block | Hoodi, first of an epoch | Sepolia, a block | Sepolia, first of an epoch |
|---|---|---|---|---|---|
| `beacon apply` | 6 | 57, 82, 81 | 270, 387, 501 | 6, 8, 8 | 41, 49, 52 |
| `beacon apply` | 1 | 66, 73 | 338, 407 | 6, 10 | 40, 61 |
| Our Rattle client v0.5.1, `beacon blocks` | 1 | 66, 60 | 490, 461 | 11, 10 | 149, 125 |

So the first block of an epoch is faster here. Other blocks take less time on Sepolia, but as long or longer on Hoodi, which has 1.74 million validators. The Rattle client's command applies each block on one thread, however many it may use, so there is no row for six.

The first 32 blocks of Hoodi are much slower here: 81 to 108 seconds, where the Rattle client takes 43 to 44 on one thread, and 16 to 20 if six read the public keys. Ours reads each key when a block first needs it, on one thread.

Of a block of Hoodi on one thread, adding up public keys takes 48 to 51 ms, the root 8, the signatures 6 to 8, and the block itself 4. Six threads don't help with the keys yet.

All these blocks are of Gloas, where payloads come apart from the blocks. So the payload's hash is only tested on a small chain that the tests make.

## The chain and its queues

One task owns the store of fork choice and the gate of the gossip rules, so neither needs a lock. All else is told to it through an `Inbox`, and it tells others through an `Outbox`, a `Board` and queues to the tasks beside it. It has no socket, no file and no clock of its own.

    network, API ──> Inbox ──> Desk (the chain's task) ──> Outbox ──> network, sync, pools
                                 │  ▲
                                 │  └── answers ──┬── checks of signatures and columns, several tasks
                                 │                ├── the execution client, one task
                                 │                └── the disk, one task, and one that writes states
                                 └──> Board ──> any number of readers

### Which message comes first

The chain takes one thing at a time and then starts from the top of this table again. So nothing waits longer than for one block. A queue that is full never blocks who sends: `Inbox.tell` answers `Full`, or the oldest message goes. Each queue counts both.

| Queue | Most | If it is full |
|---|---|---|
| Answers of the other tasks | as many as were asked for | can't happen |
| Whatever comes from our own validators | 1,024 | refused |
| Blocks | 64, 64 MiB | refused |
| Payloads | 64, 128 MiB | refused |
| Columns | 1,024, 128 MiB | refused |
| Parts of a search by `sync` | 4 | refused |
| Votes of the payload committee | 2,048 | the oldest goes |
| Aggregates | 4,096 | the oldest goes |
| Single votes | 16,384 | the oldest goes |
| All others | 1,024 | refused |

The last four take turns, and give a batch each. New votes are worth more than old ones, so the old ones go.

### What waits

| What | Waits for | Most | How long |
|---|---|---|---|
| A block | its parent, its parent's payload, its columns, or its slot | 64, 64 MiB | 2 epochs |
| A payload | its block or its columns | 64, 128 MiB, and 2 for a block that isn't known | 2 epochs, or 2 slots if it came from the network and its block isn't known |
| A column | its block, before it can be checked | 512, 64 MiB, 128 for a block, and 64 blocks that nothing else names | 2 slots |
| A right column | its block's import | 256 MiB | as long as its block waits |
| A vote | its block, or the verdict on its payload | 4,096 | 1 slot |
| A checked vote | the next slot | 4,096 different ones | until then |

A block only waits if its proposer has signed it. What is missing is said once with `Event.Need`, and `Event.Lost` says that nobody waits for it any more.

If there is no room, what matters least goes: first what strangers have sent and nobody can place, then what was asked for and can't be placed, then blocks whose chain starts at a known one. Those that can be added now, and those from a search, stay. So nobody can push out a right block with made-up ones.

A wrong signature says nothing about a block's root, since anyone can put one there. Such a block only goes, and the right one may still come. A block that breaks another rule is remembered as wrong, with all that build on it. A second block of a proposer for the same slot isn't taken from the network, but it is once votes name it.

Votes for a block's payload wait until the execution client has called that payload valid. Without a client they are lost after a slot. Then only the votes in blocks count for payloads.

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

The program will implement the services `Chain`, `Work` and `Records` of `beacon_api` with the board, the inbox and the reader. `web.Settings.hosts` has to be `localhost`, `127.0.0.1`, `[::1]` and what the user adds: an empty list allows every name, and then a web page could reach the API through a browser on the same machine.

`Outbox` holds 8,192 events and 64 MiB. If nobody takes them, the newest ones go and are counted. Whoever finds that some are missing looks at the `Board`, which always has the last state of things.

### Views for readers

After each change of the head, the chain puts a new `View` on the board: the blocks since the last final one, which of them are in the head's chain, what is justified and final, and how the execution client is. States are there by the root of their block, and taking one shares its memory. The lock is only held to copy these few things, never during the work on a block.

### Ahead of time

When nothing else is to do, the chain works for blocks that are still to come. It adds up the keys of the committees that vote in this slot, since the next block has their votes. After a start, their keys aren't points yet, which takes seconds for each slot in a large network. That is done 256 keys at a time, so a block never waits longer than for those. In the last quarter of an epoch's last slot, it makes the state of the next epoch.

### The execution client

A block or payload goes to the execution client as soon as its signature and hash are right, and the state transition runs meanwhile. The chain doesn't wait for the answer: without it, the block counts as optimistic. The answer comes later through the inbox. If the payload is invalid, its branch goes.

Payloads are asked about one after the other. Of the choices of a head only the newest is sent. If a call fails, it is tried again after 0.25 seconds, then twice as long up to 8 seconds. That is never a verdict. Once the client answers again, it gets the last 64 optimistic payloads of the head's chain again, the oldest first.

### What is on disk, and how a node starts again

The chain writes a journal: each block, payload and verdict with the time at which it counted, and the votes and slashings from the network that did. It is one of the store's named values. So it is replaced as a whole, after the blocks that it names are on disk. When something is final, the journal loses what is older, together with the new final checkpoint. Votes that a block brings again are dropped, too. If only votes are new, it is written every 2 seconds at most.

It has at most 512 KiB of votes, 256 KiB of blocks and 128 KiB of slashings. If there are more votes, the oldest go. If there are more blocks, which takes about five hours without finality, the older half goes, and those blocks count from their slot on.

A node that starts again takes the newest final state on disk, applies the final blocks after it, and then lives through the journal with the times that it has. So blocks that were late are late again, and votes count when they did. That gives the head that the node had when it wrote the journal. If the journal can't be read, the node says so and starts with the blocks alone.

The state on disk is the one of the checkpoint: that at the first slot of its epoch, also if the checkpoint's block is older. With the block's own state, fork choice would call the epoch before final, and refuse the blocks after it. If the two are of different forks, the next checkpoint's state is taken.

### Saved blocks through the queues

`beacon replay` gives saved blocks of a network to the same chain, with its tasks and its disk. `live` moves the clock, so that each block comes in its own slot and the chain has had the time before that. `fast` gives them in parts of 16, like a search. Files of blocks don't have the payloads that come apart from them, so it takes those for there (`Settings.believes_payloads`, which nothing else sets), and asks no execution client.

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

- **A light loop first.** Eight validators take about 2 KB of memory, so most of the time goes to waiting for memory. A loop that only copies a few numbers of 256 validators, and the work on these copies after it, was 9 to 36% faster than one loop with all the work.
- **Rewards once for each effective balance.** A million validators have a few thousand different ones at most.
- **A shuffle in vectors.** A list is shuffled eight pairs at a time, and the hashes for it are made eight at a time. A million validators take 32 ms instead of 112 ms.
- **One shuffle for two uses.** From Gloas on, the committees that watch payloads come from those of the attesters two epochs later. The context keeps these for when they attest.
- **Lots only for those who have a chance.** Izar ranks validators by their balance, and draws lots among equals, with a hash for each. Counting the balances first tells who can't get into the core.

The context also learns the next epoch's balances here, so the first block of an epoch needn't go through the validators.

An epoch of a million validators, on one thread of a machine that was a third busy, medians of nine runs:

| `speed epochs` | The end of the epoch | The root after it |
|---|---|---|
| Altair | 55 ms | 29 ms |
| Electra | 53 ms | 29 ms |
| Fulu | 55 ms | 29 ms |
| Gloas | 100 ms | 31 ms |
| Izar | 81 ms | 30 ms |

These states have random participation and empty queues, hardly any effective balance changes, and no new sync committee is due. In another run, with times of its own for each part, the pass over the validators took 36 to 42 ms of each. In Gloas, the committees that watch payloads took another 47 ms, most of it for the shuffle. In Izar, the proposers took 10 ms and the attesting set 19 ms. All rewards and scores together took 1 to 6 ms.

What could be better: a registry whose epochs and balances lie apart from the keys would need less memory for the pass, and several threads could share it. Neither is built.

## Votes and operations that wait for a block

`pkg/pools` keeps what gossip has checked until a block has it. It checks no signature again, and has no clock: the node says when a slot or a finalized state comes (`Pools.on_slot`, `Pools.on_finalized`).

**Votes** are kept by their data, the block that decided the committees (a state on another branch can't use them), and the committee. A signature may be in a sum only once. So sums stay as they came, at most 16 for each committee, and none that is within another. Votes that came alone fill the gaps of the largest sum. After three slots, those that are left are put together, which takes less memory.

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
| Sum of 512 keys | 313 µs |
| Check a signature | 1.19 ms |
| Check 64 signatures of 64 messages at once | 36.0 ms |
| Check 64 signatures of one message at once | 9.9 ms |
| Check 1,024 at once | 566 ms |
| The same on 8 threads | 72 ms |

A batch multiplies each signature with a random factor of 64 bits. Without the factors, two wrong signatures whose sum is right would pass. Signatures of the same message are added up after that, with their keys, so that all of them take one pairing.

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

## Fork choice

`pkg/fork_choice` keeps all blocks since the last final one in a list, each after the one that it builds on. So a few passes over the list take the place of walks from block to block, which the specifications describe.

- **Votes.** Going through a million votes for each head takes longer than all the rest. So each node keeps the balance that votes for it, and a new vote only takes a balance from one node and gives it to another. If more than one in eight votes has moved since the last head, as while a node catches up, all are counted again in one pass instead.
- **Nodes.** From Gloas on, a block has three nodes: itself, the chain with its payload, and the chain without it. Every block has room for all three, so that the older forks take the same way.
- **What an epoch would justify.** This depends on all validators, and going through them took longer than the rest of a block. So each block keeps the balance of who attested to the right checkpoints, and the next one of the same epoch only adds those whose vote it brought. A block that slashes someone counts them anew. The official tests compare both ways after every block.
- **States.** Every block has its state, and they share all pages that didn't change. The states at the start of an epoch are made once and kept for all blocks and votes that need them.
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

A name has the first slot of the file, and then how often its slots were written anew. Blocks have 1,024 slots in a file and columns 64.

Each record has a head with a check of its own, a check of its body, its root, and its place. The checks (XXH64) start from the folder's random number, the file and the place. So a record that lands in the wrong place, or a file from another folder, is never taken for a good one. These checks find damage. They don't stop somebody who writes to the disk on purpose.

### What is final

Only one thing on disk says so: the finalized checkpoint, which is a named value. A node may set other values with it, such as the justified checkpoint, and they change together. Everything else follows from the parents that the blocks name, so no list of the chain can contradict the blocks. Blocks beside the chain are gone for readers at once. Their bytes go when their slots are packed.

A node that starts from a checkpoint fills in the blocks before it from above. As long as there is a gap, nobody knows which blocks below it are final, and they stay in logs.

### The order of writes

Each step is on disk before the next one begins:

1. A new file gets its content under a name that ends with `.part`, then `fsync`, then `rename`, then `fsync` of its folder. Only then is it used.
2. A batch goes to the end of its log, then `fsync`, then it is reported as stored.
3. The finalized checkpoint is on disk before anything goes because of it.
4. A pack is on disk before the log goes that it was made from. If a crash brings the log back, the pack's higher number says that it isn't needed.
5. States that are stored as a difference go first, then `fsync` of the folder, then the whole states that they needed.

After a crash only the last batch of a log can be torn. Each record says how much of the file was on disk before its batch. So if something is wrong before that place, it is damage, and it is counted. Behind it, it is a torn tail, and it is cut off. Two things can't be told apart: a last batch that was damaged later looks torn, and a log that was cut exactly between two batches looks like one that was never longer.

After an `fsync` that failed, nobody knows what the disk has, and trying again may answer that all is well. So the store then takes nothing more until it is opened again, and opening writes the last batch of each log once more. A write that the disk refuses, because it is full for example, is cut off, and the store goes on.

Damaged records are never packed, since that would give them a new check. `Reader.damaged` names them, and storing them again mends the file.

### States

A state is stored whole if there is no whole one of its fork in the 8,192 slots before it. Else its file has only what differs from that one: differences of balances, changed bits of participation, and changed stretches of the rest. So getting any state back takes two files and no chain of differences, and then the blocks up to the slot that is wanted.

Where the lists are in a state follows from the encoding of a state of zeros, in which only offsets aren't zero. A new fork needs nothing here. If this ever finds a wrong place, the difference gets longer and not wrong, and the check of the whole state is compared in any case.

Making a file for a large state takes a second. So a `Reader` does that, in a task of its own, while the store goes on with blocks. `Store.put_state` then only gives the file its name.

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

## The HTTP server

`web` is a server and a small client for HTTP/1.1, on Blood's `std` alone. Blood has a package `http`, which `engine_link` uses. It keeps a whole answer in memory before it sends the first byte, and brings TLS and its cryptography along. A state has 248 MB on Hoodi as SSZ and 749 MB as JSON, so this server sends an answer while it is made.

One task looks after all connections, and none of them can hold it up, since it never waits for a single client. A request goes to one of 8 workers when all of it has come. The worker gives the connection back with whatever the client has not taken yet. Only an answer that is sent while it is made keeps its worker, and at most half of the workers do that at a time. Past that, a long answer is collected in memory first. So small questions are answered while others fetch states.

What a stranger can send has limits, all of them in `Settings`:

- **Room.** 256 connections, 64 of them listeners; 16 KiB for a head; 8 MiB for most bodies and 32 MiB for blocks with blobs; 256 MiB for all bodies that are on their way in, and 1 GiB for answers on their way out. If there are too many clients, those that have been silent for two seconds go first.
- **Time.** 10 seconds for a head. Bodies and answers get 20 seconds and then have to move at 64 KiB per second, or at 512 KiB per second if they keep a worker.
- **Form.** Two lengths, a length beside chunks, spaces in the names of fields, or a bare line feed end the connection, for these are how requests are smuggled past others. An answer that fails halfway is cut off, so nobody takes it for a whole one.
- **Names.** The server listens on 127.0.0.1 unless told otherwise, and can be given the only names that it may be called by. That keeps out web pages whose own name leads to this machine. A page can also send plain forms anywhere without asking, so a body has to say that it is JSON or SSZ.

Listeners get each event once it is there, and a comment every 15 seconds. One for whom 4 MiB wait is cut off, and the others notice nothing. `Remote.stop` lets the answers that are being made go out, for at most 5 seconds.

The client keeps one connection and has limits of the same kind. It asks again on a new connection only if the old one ended before any of the answer came, and only what may be asked twice.

## The Beacon API

`beacon_api` answers 98 kinds of requests of the [Beacon API](https://github.com/ethereum/beacon-APIs). It doesn't know where a node has its blocks and states. What it asks is in three services: `Chain` for blocks, states and the node itself, `Work` for whatever validators ask for and hand in, and `Records` for what explorers and light clients want. A node can start with `Chain` alone: the others have layers without anything, which answer 501.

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

`Discovery` is a value without a socket, a clock or random numbers of its own. The caller brings packets with the time and gets back packets to send and events; all random numbers come from one seed. The package has no capabilities, so the compiler refuses code in it that would touch the network. `pkg/discv5_udp` adds the socket in about 100 lines. The tests run whole networks of nodes in one thread, lose packets, send them twice and change them.

What keeps others from using or stopping a node:

- **No amplification.** A packet that can't be decrypted is answered with 63 bytes, and is itself at least that long. Everything longer goes only to a node that has answered a challenge from its address.
- **Floods.** Each IPv4 address, and each 64 bits of IPv6, may send 50 packets per second and 100 at once. That is checked before anything is decrypted. At most 8192 addresses are watched, and all others then share one limit. Answers to our own questions always get in.
- **A bound for everything.** 1000 sessions, 1024 open challenges, 256 open questions, 8 of them to one node and 16 to one public address, 8 lookups with at most 64 questions each, and 16 nodes in each of the 256 buckets. The oldest goes first.
- **Packets in another node's name.** A session belongs to a node and its address. It stays when a packet can't be decrypted, and a wrong handshake doesn't end the challenge. Somebody who can send with a false address can still start a challenge that the real node then can't answer, which holds up a new session between the two for up to three seconds each time. That is so in go-ethereum too.
- **False nodes.** A node is named to others only after it has answered us. Nodes that others name count only at the distances that were asked for, with an address that the sender can know, and with a port above 1024. At most 2 nodes of one network (24 bits of IPv4, 64 of IPv6) are in a bucket and 10 in the table, except in private networks.

A node sends the same packet again after a second without an answer. If that was a handshake, the message follows it in the new session, since the handshake may have come and only its answer may be lost.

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
