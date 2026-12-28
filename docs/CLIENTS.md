# What other clients taught this one

The code here is written anew from the [consensus specs](https://github.com/ethereum/consensus-specs). For each part, this page says whose solutions were studied before it was written, and what was learned.

| Part | Studied | Learned |
|---|---|---|
| Containers of all forks | [eth-cl-rattle](https://github.com/alt-research/eth-cl-rattle) `crates/types` | One type for all forks, with the forks written at each field, instead of one type per fork. The specs' own list of names for the official tests. |
| | [Lighthouse](https://github.com/sigp/lighthouse), [Teku](https://github.com/Consensys/teku), [Lodestar](https://github.com/ChainSafe/lodestar) | They have a type or schema for each fork, which makes a new fork a lot of text. |
| Hashing | eth-cl-rattle `crates/hashes`, [ethlambda](https://github.com/lambdaclass/ethlambda) `ssz-tree` | Hash a whole level of the tree at once, several pairs side by side in vectors. |
| Lists in the state | Lighthouse (its library milhouse), ethlambda `ssz-tree` | Pages of items, shared between states. Many writes are folded into the tree in one pass. A pass over all items copies a page only where something changes (`List.update`). A progressive list is a row of trees. Random changes compared with a plain list make a good test. |
| | Teku `infrastructure/ssz`, Lodestar (`persistent-merkle-tree`) | Trees that are never changed, where a write makes a new path. That is simple with a garbage collector, and costs a small allocation per node. |
| | eth-cl-rattle `crates/ssz/src/pages.rs`, `tree.rs` and `crates/types/src/lists.rs` | Flat pages instead of a tree of nodes: a count for a copy, and one page for a change. The hash tree apart from the items, by height, without its lowest levels. A list of changed chunks, halved from one level to the next. After a cut, the last chunk counts as changed. Here, pages also have groups, so that the first change to a copy doesn't count all of them. |
| Signatures | eth-cl-rattle `crates/bls`, Blood's `pkg/bls`, the rules in blst's `src/aggregate.c` | Keys and signatures are checked once, when they are read. Batches with a factor for each signature. Which cases the official tests leave out: a wrong signature at the end of a batch, and a real signature without any keys. |
