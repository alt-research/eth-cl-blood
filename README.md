# eth-cl-blood

An Ethereum consensus client written in [Blood](https://blood-lang.org).

It learns from the existing consensus clients and from [eth-cl-rattle](https://github.com/alt-research/eth-cl-rattle). The code is written anew, and is checked with Ethereum's official consensus tests.

> **Work in progress.** Nothing here is ready for use. Blood itself is early pre-alpha, and its makers say not to use its cryptography and TLS in production. Do not run validators with real ETH on this.

## What works

All 97,952 published cases that eth-cl-rattle is tested with pass here too.

| Part | Published tests (Ethereum's own are v1.7.3, minimal and mainnet) |
|---|---|
| Encoding, decoding and hash tree roots of all containers, Phase 0 to Izar | 66,312 of 66,312 cases of `ssz_static` |
| Merkle proofs into states and block bodies | 24 of 24 cases of `merkle_proof`, and 54 of 54 of `light_client/single_merkle_proof` |
| Generic SSZ, generalized indices, proofs and multiproofs | 575 of 575 cases of [ssz-specs](https://github.com/ethereum/ssz-specs) |
| The state, with long lists that its copies share and with remembered hash trees | Its cases are among those of `ssz_static` |
| Light clients, and what a node keeps for them | 84 of 84 cases of `light_client/sync`, `update_ranking` and `data_collection` |
| Upgrades of the state between all forks | 434 of 434 cases of `fork`, and 506 of 506 of `transition` |
| The first state from deposits | 10 of 10 cases of `genesis` |
| Which columns of the blobs a node keeps | 128 of 128 cases of `networking/get_custody_groups` and `compute_columns_for_custody_group` |
| Slots, blocks and all operations of all forks | 6,249 of 6,249 cases of `operations`, 1,620 of 1,620 of `sanity`, 100 of 100 of `finality`, 320 of 320 of `random`, 600 of 600 of `shuffling`. Real blocks: 403 of 403 of Hoodi and 423 of 423 of Sepolia. One of Hoodi, with 1.74 million validators, takes 31 ms on one thread of an EPYC 7B12 and 14 ms on six. The first of an epoch takes 183 and 80 ms, or 13 ms if a client prepares it ([more](docs/DESIGN.md#slots-and-blocks)) |
| The end of an epoch of all forks, and its rewards | 2,368 of 2,368 cases of `epoch_processing`, and 926 of 926 of `rewards` |
| BLS signatures, on top of [blst](https://github.com/supranational/blst) | 139 of 139 cases |
| KZG commitments and proofs for blobs and cells, on top of [c-kzg-4844](https://github.com/ethereum/c-kzg-4844) | 344 of 344 cases |
| Block hashes of execution payloads, Bellatrix to Izar | 55,403 of 55,403 payloads that have their real hash |
| Signatures and key agreement on secp256k1, on top of [libsecp256k1](https://github.com/bitcoin-core/secp256k1) | 959 of 1,215 cases of [Project Wycheproof](https://github.com/C2SP/wycheproof), 256 not run |
| Node records and discovery v5.1 | 8 of 8 vectors on [its page](https://github.com/ethereum/devp2p/blob/master/discovery/discv5/discv5-wire-test-vectors.md) |
| Connections (Noise, yamux, mplex), gossipsub and the requests between nodes | the vectors of cacophony and snow for Noise, those of RFC 7748 and RFC 8439 for its ciphers, and messages from the tests of Lodestar and Lighthouse. [With other clients](#with-other-clients): eth-cl-rattle, Lighthouse, Prysm, Teku and Nimbus |
| The same connections over QUIC, on top of [ngtcp2](https://github.com/ngtcp2/ngtcp2) and [OpenSSL](https://github.com/openssl/openssl) | 4 of 4 certificates in [libp2p's specs](https://github.com/libp2p/specs/blob/master/tls/tls.md) and 15 of 15 in the tests of rust-libp2p, and handshakes in both directions with eth-cl-rattle v0.5.1 |
| Port mapping with UPnP and NAT-PMP, for nodes in a home network | There are none for this. The tests use a made-up router, and no real one was asked yet |
| Fork choice of all forks, with late payloads and optimistic sync | 980 of 980 cases of `fork_choice`, 10 of 10 of `sync`, and 10,304 of 10,304 of the specs' compliance tests (minimal, Altair to Gloas) |
| Fast confirmation of all forks: which block can no longer be replaced if the network is well | 1,686 of 1,686 cases of `fast_confirmation` (minimal, Altair to Izar) |
| Which messages from the gossip network a node passes on, of all forks | 3,629 of 3,629 `gossip_*` cases of `networking` |
| What a validator must not sign (EIP-3076), with a record on disk | 38 of 38 cases |
| Who breaks the rules: two blocks for a slot, two votes for a target, votes that surround others | There are none for this. In 268,800 random histories, it found the same as a slow search |
| Payloads from builders: MEV-Boost and relays up to Fulu, and builders asked directly from Gloas on | 19 of 19 examples of the [builder API](https://github.com/ethereum/builder-specs), in SSZ and JSON |
| Blocks, payloads, blobs, columns and states on disk, which survive a stop at any write | The blocks, states and sidecars of 1,888 of these tests come back as they were |
| Keystores and keys from seeds (EIP-2333, 2334, 2335 and BIP-39) | the examples in these EIPs |
| The deposit contract's tree, with its snapshots (EIP-4881) | 512 of 512 cases |
| Votes, operations and bids that wait for a block, and blocks of all forks made from them | None are published. In the tests, each block of a chain through all forks passes the whole transition with its signatures |
| Networks' files: `config.yaml`, the first state, nodes to start from | The files of mainnet, Sepolia and Hoodi say the same as what is built in |
| A private network: its settings, keys and first state, and a script that runs two nodes of finished programs in it | eth-cl-rattle v0.5.2 starts from it and gets final over the forks from Electra to Heze, with 100 % of blocks and votes. For 64 validators from the same words, ethereum-genesis-generator has the same proposers and payload committees ([more](docs/PRIVATE_NET.md)) |
| A validator client: duties, checks, slashing protection, several nodes, from Electra to Heze | 1,601 of 1,601 tests of blocks and gossip have messages that it would have signed the same way (minimal, all forks). It also ran with a made-up network, and all its questions went to our own Beacon API with made-up answers behind it. With a node of eth-cl-rattle in a private network of Fulu, all its blocks and votes got into the chain; from some epochs after Gloas on, that node misses some of its blocks ([why](docs/PRIVATE_NET.md#limits)) |
| Izar's keys that sign, and their secrets for RANDAO | 630 of 636 values that the specs' code gave: keys and signatures, secrets and their tree, signing roots. The other six are bids, which only builders sign. The validator client doesn't use them yet |
| The Beacon API for validators, explorers and light clients, on an HTTP server of its own. No node stands behind it yet | 751 of 751 chains of `sanity`, `finality` and `random` (minimal) are answered as the files say, and the JSON of all containers agrees with the values of 63,482 of 63,482 cases of `ssz_static` (minimal) |
| Everything else | Not there yet |

## With other clients

`apps/peer_probe` dials a node, or waits for one, and says who it is, what it answers and what went wrong. It asks for the status, the metadata, a ping and the last five blocks, follows `beacon_block` and `beacon_aggregate_and_proof`, and checks the root, the slot and the parent of each block. eth-cl-rattle ran on the same machine with real blocks of Hoodi, in both directions. The others are nodes of the public test network Hoodi that `apps/discover` had found on December 28, 2026, and we dialed them.

| Client | Transport | Streams | What worked |
|---|---|---|---|
| eth-cl-rattle v0.5.1 | QUIC | QUIC | Everything but gossip, both ways: nobody made new blocks there |
| eth-cl-rattle v0.5.1 | TCP | yamux | The same |
| eth-cl-rattle v0.5.1 | TCP | mplex | The same, when we dial and name nothing but mplex |
| Lighthouse v8.4.0-rc.2, two nodes | TCP | yamux | Everything. One was full and left after 7 seconds, the other one after a minute with 5 new blocks and 460 votes |
| Prysm v7.4.0 | TCP | yamux | Everything, with 6 new blocks and 610 votes in 70 seconds |
| Teku v26.11.1 and v26.12.0, three nodes | TCP | mplex, noted only with the third | The handshake, identify and the status. All three were full and left within half a second |
| Nimbus | TCP | mplex | The handshake, identify, the status, the metadata and the ping, for 70 seconds. This node knew no blocks and followed no topics |
| Lodestar, Grandine | | | None of the nodes that answered was one of them |

We dialed twelve nodes on Hoodi. Of the five that aren't in the table, two never answered, one closed the connection at once, one address belonged to somebody else than its record said, and one knew only mplex, which this client didn't have yet. QUIC was only tried with eth-cl-rattle.

## Try it

It needs Blood 0.0.25, Clang and Git on Linux, and curl, make and Perl to build the libraries for QUIC.

```sh
tools/get_blst.sh
tools/get_ckzg.sh
tools/get_secp256k1.sh
tools/get_quic.sh
export LIBRARY_PATH="$PWD/.native/ckzg:$PWD/.native/blst:$PWD/.native/secp256k1"
blood check
blood test
blood build conformance.main -o conformance
./conformance consensus PATH/TO/TESTS minimal fulu ssz_static
./conformance consensus PATH/TO/TESTS minimal fulu networking
./conformance bls PATH/TO/BLS-TESTS
./conformance kzg PATH/TO/KZG-TESTS
./conformance payloads PATH/TO/TESTS
./conformance secp256k1 .native/secp256k1/src/wycheproof
./conformance ssz PATH/TO/SSZ-SPECS/FIXTURES
./conformance replay PATH/TO/NETWORK STATE.ssz PATH/TO/BLOCKS
tools/get_discv5_vectors.sh
./conformance discv5 .native/discv5/discv5-wire-test-vectors.md
./conformance slashing PATH/TO/SLASHING-PROTECTION-TESTS
./conformance deposits PATH/TO/EIP-4881-TESTS
./conformance networks PATH/TO/NETWORKS
./conformance validators PATH/TO/TESTS minimal
./conformance keys PATH/TO/ETH-CL-RATTLE/crates
./conformance storage PATH/TO/TESTS NEW-FOLDER
./conformance api PATH/TO/TESTS minimal
./conformance api-speed PATH/TO/NETWORK STATE.ssz
blood build beacon.main -o beacon
./beacon apply CONFIG.yaml STATE.ssz PATH/TO/BLOCKS
./beacon root CONFIG.yaml STATE.ssz
blood build genesis.main -o genesis
./genesis network NEW-FOLDER
tools/private_net/private_net.py --help
./beacon replay live CONFIG.yaml STATE.ssz PATH/TO/BLOCKS NEW_FOLDER
```

The program names each case that fails, and counts those that it can't run yet. `replay` and the tests of blocks use as many threads as `BLOOD_THREADS` says, or one for each CPU that they may run on.

## Where things are

| Folder | |
|---|---|
| `pkg/spec` | Forks, presets and a network's settings |
| `pkg/ssz` | Simple Serialize: encoding, hash trees, proofs, the derives for containers, and the long lists of the state |
| `pkg/types` | All containers |
| `pkg/transition` | Slots, blocks, operations, the end of an epoch, and upgrades between forks |
| `pkg/bls` | Keys, signatures and their checks |
| `pkg/light` | Light clients, and what a node keeps to serve them |
| `pkg/kzg` | Commitments and proofs for blobs and cells, and the trusted setup |
| `pkg/payload_hash` | The block hash of an execution payload, and the blobs that it names |
| `pkg/engine` | Calls to an execution client as bytes, and the reading of its answers |
| `pkg/engine_link` | Sends these calls over HTTP |
| `pkg/builder_link` | Bids from builders: asking, checking, choosing, and when to stop asking |
| `pkg/secp256k1` | Signatures, recovery and key agreement for the network layer |
| `pkg/discv5` | Node records and node discovery v5.1, without a socket |
| `pkg/discv5_udp` | The socket and the clock for it |
| `pkg/libp2p` | One connection of libp2p, without a socket: Noise, yamux, mplex, identify, ping |
| `pkg/libp2p_gossip` | Gossipsub 1.2, without a socket |
| `pkg/libp2p_reqresp` | Requests and responses between nodes as bytes, and their limits |
| `pkg/libp2p_node` | All connections of a node with their sockets, over TCP and QUIC |
| `pkg/libp2p_quic` | The same connections over QUIC: certificates, packets without a socket, and the one socket for all of them |
| `pkg/libp2p_ngtcp2` | The C code for it. Programs without QUIC don't contain it |
| `pkg/portmap` | Asks the router of a home network to pass connections on, with UPnP or NAT-PMP |
| `pkg/fork_choice` | Blocks, votes and payloads as a node learns of them, and the head that follows |
| `pkg/fast_confirmation` | The last block that is sure to stay if votes arrive in time, long before it is final |
| `pkg/pools` | What waits for a block: votes, sync committees, slashings, exits, payload votes and bids |
| `pkg/produce` | Blocks and blinded blocks, their sidecars, and the deposits that they need |
| `pkg/network_config` | Reads the files that describe a network, and knows mainnet, Sepolia and Hoodi without |
| `pkg/gossip_rules` | Which messages from other nodes are right and new, so that a node passes them on |
| `pkg/sidecars` | Which columns a node keeps, and whether blobs and columns are those of their block |
| `pkg/sync` | What to ask which peer for, from a checkpoint to the head and back to the oldest blocks |
| `pkg/slashing_protection` | What a validator has signed, on disk before it signs again |
| `pkg/slasher` | Finds validators that break the rules, and makes the slashings that prove it |
| `pkg/storage` | What a node keeps on disk |
| `pkg/keystore` | Files with secret keys, and keys from seeds and mnemonics |
| `pkg/xmss` | The signatures from Izar on: checks, and keys that sign |
| `pkg/vrf` | The secrets that a validator reveals in its blocks from Izar on |
| `pkg/validator_core` | What validators do in a slot and what they may sign, without a network |
| `apps/validator` | The validator client |
| `apps/genesis` | Makes the files and keys that a private network starts from |
| `tools/private_net` | Runs two nodes in a private network, and checks what they do |
| `pkg/web` | A server and a small client for HTTP/1.1 |
| `pkg/beacon_api` | What the Beacon API answers, whatever keeps the blocks and states |
| `apps/beacon` | The program. So far it applies saved blocks of a network, by themselves or through the queues, tasks and files of a node, and gives the root of a state |
| `apps/conformance` | Runs the official tests |
| `apps/speed` | Times the parts that take most of the time |
| `apps/discover` | Finds nodes and prints their records |
| `apps/quic_probe` | Connects to a peer over QUIC, waits for one, or times it |
| `apps/peer_probe` | Talks with a node of any client, and says what worked |

[docs/DESIGN.md](docs/DESIGN.md) says why it is built like this, with measurements. [docs/CLIENTS.md](docs/CLIENTS.md) says what was learned from which client.

## Licenses

GPL-3.0-only, see [LICENSE](LICENSE). The folder `.claude/skills/blood` holds the instructions for coding agents from the [Blood repository](https://github.com/anomalyco/blood) at v0.0.25, under its MIT license. The text in `pkg/kzg/trusted_setup.blood` is the file `src/trusted_setup.txt` of c-kzg-4844 v2.1.8, under the Apache License 2.0. `pkg/libp2p_ngtcp2/shim.c` learns from the C layer of the package `quic` of the Blood repository, and has its notice (MIT). Programs that speak QUIC contain ngtcp2 (MIT) and OpenSSL (Apache License 2.0), whose licenses `tools/get_quic.sh` leaves beside the libraries. `pkg/engine/examples.jsonl` has the examples of the [Engine API](https://github.com/ethereum/execution-apis), and `pkg/engine/calls.jsonl` has calls from the tests of the [execution specs](https://github.com/ethereum/execution-specs), both CC0. `pkg/builder_link/examples.jsonl` has the examples of the [builder API](https://github.com/ethereum/builder-specs), also CC0.
