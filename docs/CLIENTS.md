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
| Blobs and cells | [Prysm](https://github.com/OffchainLabs/prysm), Teku, [Nimbus](https://github.com/status-im/nimbus-eth2) | All three use [c-kzg-4844](https://github.com/ethereum/c-kzg-4844), and Prysm and Teku the same release as we do. Teku can take [rust-eth-kzg](https://github.com/crate-crypto/rust-eth-kzg) for cells instead. |
| | Lighthouse, Lodestar | They use rust-eth-kzg. Lighthouse makes the tables for the proofs of cells only if the network has cells, so whoever loads the setup decides about them. |
| | eth-cl-rattle `crates/kzg`, Blood's `pkg/kzg` | Both write KZG on their own, and Blood's has no cells. Which parts have to be tested: a wrong part at every place of a batch, wrong proofs whose sum is right, and recovery from different halves. |
| Signatures and key agreement for the network | libsecp256k1 v0.8.0 (its headers, `src/modules/ecdh`, and `src/ctime_tests.c`) | Multiplying a point with `secp256k1_ec_pubkey_tweak_mul` isn't for secrets. `secp256k1_ecdh` takes constant time and lets the caller say what is made from the point. A context that is blinded hides the key further. |
| | Blood's `pkg/secp256k1`, which checks and recovers, but has no secret keys | How to bind a context, a key and a signature that can be recovered. |
| Fork choice | eth-cl-rattle `crates/fork_choice` | One list with each block after its parent, so that passes over it take the place of walks. The sums of votes stay, and each vote only moves its balance; after many of them, one pass counts all again. Blocks from the last epoch before Izar count as if nothing had happened until it started. |
| | Lighthouse `consensus/proto_array` | Weights that change by differences. A verdict on a payload holds for every block with the same one. States of checkpoints are kept, a few of them. |
| | Lodestar `src/fork_choice` | Three nodes for a block whose payload comes apart. Everything that can fail comes before the first change to the store. A bound on how many votes are moved one by one before all are counted again. |
| | Teku `ethereum/spec` (`ForkChoiceUtilGloas`) | Which parts of the rules change with the payloads that come apart, and which stay. |
