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
