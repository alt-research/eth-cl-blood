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
| Slashing protection | eth-cl-rattle `crates/slashing_protection` and `validator_core/src/journal.rs`, Teku (`ValidatorSigningRecord`, `LocalSlashingProtector`, `SyncDataAccessor`) | Only the newest block, source and target of each key count, so the rules need no history. The record is on disk, with its folder synced, before a signature may leave. It is written to a new file which then gets the name. |
| | Lighthouse `validator_client/slashing_protection` | All messages of a slot are checked and noted in one transaction, so one sync is enough for thousands of keys. A file of another client counts whole or not at all. Its order of the rules, with double votes before surrounding ones. |
| | Lodestar and Nimbus (their tests of the interchange format), Blood's `pkg/kv` | Numbers with and without quotes, members that nobody knows, keys that are there twice. How to tell a last write that a crash cut off from a file that is damaged: by sectors that end in zeros. |
| Keystores and keys from seeds | eth-cl-rattle `crates/keystore`, Lighthouse `crypto/eth2_keystore` | The limits for scrypt and PBKDF2, checked before any memory is taken. The lanes of scrypt are beside its memory, so they have a limit of their own. NFKD in one pass per class, so that long runs of marks take no time. |
| | Teku `infrastructure/bls-keystore`, Nimbus `tests/test_keystore.nim`, Prysm | Their files and seeds are among the tests. Members that nobody knows are passed over, and a path may be missing. The public key in the file has to belong to the secret. |
| | The deposit tool, by way of the seeds in Nimbus's tests | Mnemonics of 24 words, and the paths of a validator's two keys. |
| Signatures | eth-cl-rattle `crates/bls`, Blood's `pkg/bls`, the rules in blst's `src/aggregate.c` | Keys and signatures are checked once, when they are read. Batches with a factor for each signature. Which cases the official tests leave out: a wrong signature at the end of a batch, and a real signature without any keys. |
