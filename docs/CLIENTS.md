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
| Signatures and key agreement for the network | libsecp256k1 v0.8.0 (its headers, `src/modules/ecdh`, and `src/ctime_tests.c`) | Multiplying a point with `secp256k1_ec_pubkey_tweak_mul` isn't for secrets. `secp256k1_ecdh` takes constant time and lets the caller say what is made from the point. A context that is blinded hides the key further. |
| | Blood's `pkg/secp256k1`, which checks and recovers, but has no secret keys | How to bind a context, a key and a signature that can be recovered. |
| Names, keys and addresses of peers | [libp2p-rattle](https://github.com/jiayaoqijia/libp2p-rattle) `crates/p2p_address` and `crates/p2p_wire`, the [libp2p specs](https://github.com/libp2p/specs) | A name is made from the very bytes of a key, so keys and signatures have one form and all others are refused. Numbers of variable size are strict in libp2p and loose in protocol buffers. |
| Encrypted connections and their streams | libp2p-rattle `crates/noise`, `multistream`, `yamux` and `p2p_connection` | Each part turns bytes into bytes and events, so all of it is tested without a network. The window of a stream only grows when its bytes were used, which slows the sender down. Which hostile input to test: windows that overflow, streams without end, frames after the end. |
| | [go-libp2p](https://github.com/libp2p/go-libp2p) `p2p/net/swarm` and `p2p/host/resource-manager`, [rust-libp2p](https://github.com/libp2p/rust-libp2p) `transports/noise` | How many streams and bytes one peer may have. The key for Noise is signed once when the node starts, not for each connection. |
| Identify and ping | libp2p-rattle `crates/identify`, go-libp2p `p2p/protocol/identify`, rust-libp2p `protocols/identify` | Rust's node refuses messages of more than 4096 bytes, and Go's reads up to 8 KiB and may send a second one with a signed record. So this node stays below the smaller limit and takes the larger one. |
| Gossip | libp2p-rattle `crates/gossipsub` | The router and its limits in bytes for all that waits. Slow peers give up their place in a mesh to quicker ones. |
| | [go-libp2p-pubsub](https://github.com/libp2p/go-libp2p-pubsub), rust-libp2p `protocols/gossipsub` | How many IHAVE, IWANT and IDONTWANT a peer may send between two heartbeats. Messages that waited for a peer for too long aren't sent any more. |
| | Lighthouse `beacon_node/lighthouse_network` | The weights and limits of the scores for each topic. |
| Requests and responses | eth-cl-rattle `crates/reqresp` | Limits for each kind of message from its SSZ type, and readers that take bytes in pieces of any size. |
| | Lighthouse `beacon_node/lighthouse_network/src/rpc` | The compressed bytes have a limit too, made from the length that was announced. |
| | Lodestar `packages/reqresp` | Its messages for tests, with their bytes. |
