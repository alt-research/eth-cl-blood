# What other clients taught this one

The code here is written anew from the [consensus specs](https://github.com/ethereum/consensus-specs). For each part, this page says whose solutions were studied before it was written, and what was learned.

| Part | Studied | Learned |
|---|---|---|
| Containers of all forks | [eth-cl-rattle](https://github.com/alt-research/eth-cl-rattle) `crates/types` | One type for all forks, with the forks written at each field, instead of one type per fork. The specs' own list of names for the official tests. |
| | [Lighthouse](https://github.com/sigp/lighthouse), [Teku](https://github.com/Consensys/teku), [Lodestar](https://github.com/ChainSafe/lodestar) | They have a type or schema for each fork, which makes a new fork a lot of text. |
| Hashing | eth-cl-rattle `crates/hashes`, [ethlambda](https://github.com/lambdaclass/ethlambda) `ssz-tree` | Hash a whole level of the tree at once, several pairs side by side in vectors. |
| Merkle proofs | eth-cl-rattle `crates/ssz/src/proof.rs` | A branch has exactly the length that its index asks for, and only light clients' branches of older forks may have zeros in front. |
| | Teku `infrastructure/ssz` (`GIndexUtil`, `MerkleUtil`) | A generalized index fits into 64 bits, since no real value has a node deeper than 63 levels. The index of a part is put together from those of the steps. |
| | Lodestar `src/persistent_merkle_tree/proof.zig` | The number of hashes is checked before the first one is used. Its trees keep all nodes, so a proof only collects them; without such trees, all nodes of one proof should come from one pass over the value. |
| | Lodestar `packages/params`, `packages/beacon-node/src/chain/lightClient/proofs.ts` | Indices are constants there, with new ones for some forks. Here they come from the types, and the constants are in the tests. |
| | ethlambda `crates/blockchain/state_transition/tests` | For each official proof, also make it ourselves, and see that it fails at the place next to its own. |
| Tests of generic SSZ | eth-cl-rattle `tests/conformance` | A type can be given as data. The order in which the rules of an encoding are checked, which the tests' reasons depend on. |
| Lists in the state | Lighthouse (its library milhouse), ethlambda `ssz-tree` | Pages of items with the hash of each page, shared between states. Many writes are folded into the tree in one pass. |
| | Teku `infrastructure/ssz`, Lodestar (`persistent-merkle-tree`) | Trees that are never changed, where a write makes a new path. That is simple with a garbage collector, and costs a small allocation per node. |
| | eth-cl-rattle `crates/ssz/src/pages.rs` | Flat pages instead of a tree of nodes: a count for a copy, and one page for a change. |
| Signatures | eth-cl-rattle `crates/bls`, Blood's `pkg/bls`, the rules in blst's `src/aggregate.c` | Keys and signatures are checked once, when they are read. Batches with a factor for each signature. Which cases the official tests leave out: a wrong signature at the end of a batch, and a real signature without any keys. |
| End of an epoch | [Lighthouse](https://github.com/sigp/lighthouse) `per_epoch_processing/single_pass.rs` | One pass over the validators does the work of all steps. Who becomes active two epochs later is known in the same pass. |
| | Lodestar `state-transition/src/cache/epochTransitionCache.ts` | A byte of flags for each validator, so that later steps read a few columns and not the registry. Rewards are worked out once for each effective balance. |
| | eth-cl-rattle `crates/transition` | The single steps stay, and tests compare them with the whole. A list is shuffled eight pairs at a time, and one shuffle serves the attesters and the committees that watch payloads. |
