# What other clients taught this one

The code here is written anew from the [consensus specs](https://github.com/ethereum/consensus-specs). For each part, this page says whose solutions were studied before it was written, and what was learned.

| Part | Studied | Learned |
|---|---|---|
| Containers of all forks | [eth-cl-rattle](https://github.com/alt-research/eth-cl-rattle) `crates/types` | One type for all forks, with the forks written at each field, instead of one type per fork. The specs' own list of names for the official tests. |
| | [Lighthouse](https://github.com/sigp/lighthouse), [Teku](https://github.com/Consensys/teku), [Lodestar](https://github.com/ChainSafe/lodestar) | They have a type or schema for each fork, which makes a new fork a lot of text. |
| Hashing | eth-cl-rattle `crates/hashes`, [ethlambda](https://github.com/lambdaclass/ethlambda) `ssz-tree` | Hash a whole level of the tree at once, several pairs side by side in vectors. |
| Lists in the state | Lighthouse (its library milhouse), ethlambda `ssz-tree` | Pages of items with the hash of each page, shared between states. Many writes are folded into the tree in one pass. |
| | Teku `infrastructure/ssz`, Lodestar (`persistent-merkle-tree`) | Trees that are never changed, where a write makes a new path. That is simple with a garbage collector, and costs a small allocation per node. |
| | eth-cl-rattle `crates/ssz/src/pages.rs` | Flat pages instead of a tree of nodes: a count for a copy, and one page for a change. |
| Signatures | eth-cl-rattle `crates/bls`, Blood's `pkg/bls`, the rules in blst's `src/aggregate.c` | Keys and signatures are checked once, when they are read. Batches with a factor for each signature. Which cases the official tests leave out: a wrong signature at the end of a batch, and a real signature without any keys. |
| Blobs and cells | [Prysm](https://github.com/OffchainLabs/prysm), Teku, [Nimbus](https://github.com/status-im/nimbus-eth2) | All three use [c-kzg-4844](https://github.com/ethereum/c-kzg-4844), and Prysm and Teku the same release as we do. Teku can take [rust-eth-kzg](https://github.com/crate-crypto/rust-eth-kzg) for cells instead. |
| | Lighthouse, Lodestar | They use rust-eth-kzg. Lighthouse makes the tables for the proofs of cells only if the network has cells, so whoever loads the setup decides about them. |
| | eth-cl-rattle `crates/kzg`, Blood's `pkg/kzg` | Both write KZG on their own, and Blood's has no cells. Which parts have to be tested: a wrong part at every place of a batch, wrong proofs whose sum is right, and recovery from different halves. |
| Hashes of payloads | eth-cl-rattle `crates/payload_hash` | The root of a list's trie comes straight from the sorted keys. The hashes of blobs are read out of the transactions, and an unknown kind of transaction is left to the execution client. |
| | Lodestar's Zig code | Tests with a known hash for each fork, and with leaves of 28 to 30 bytes, where a node just fits into its parent or just doesn't. |
| | [ethrex](https://github.com/lambdaclass/ethrex), eth-rattle | Their drafts of transactions made of frames (EIP-8141) differ, but both have the blobs' hashes last. |
| Engine API | eth-cl-rattle `crates/engine` | Which version of a call each fork has, and that Heze and Izar stay at those of Gloas. Limits for lists before anything is kept. Errors kept apart from verdicts. |
| | Lighthouse `execution_layer`, Teku `executionclient` | Two seconds for a built payload, for which the Engine API names no time. One token for each request. Lighthouse gives every call the same number, so it can't notice the answer to another call. We compare the numbers. |
