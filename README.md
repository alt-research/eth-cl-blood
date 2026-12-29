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
| Slots, blocks and all operations of all forks | 6,249 of 6,249 cases of `operations`, 1,620 of 1,620 of `sanity`, 100 of 100 of `finality`, 320 of 320 of `random`, 600 of 600 of `shuffling`. Real blocks: 403 of 403 of Hoodi and 423 of 423 of Sepolia. One of Hoodi, with 1.74 million validators, takes 24 ms with all signatures on one thread of an EPYC 7B12, 8 ms on six and 7 ms on 16. The first of an epoch takes 167, 80 and 70 ms, or 7 ms on six if a client prepares it. From Izar on, 600 of 600 of `orb-devnet-1`, about 6 ms each on six threads ([more](docs/DESIGN.md#slots-and-blocks)) |
| The end of an epoch of all forks, and its rewards | 2,368 of 2,368 cases of `epoch_processing`, and 926 of 926 of `rewards` |
| BLS signatures, on top of [blst](https://github.com/supranational/blst) | 139 of 139 cases |
| KZG commitments and proofs for blobs and cells, on top of [c-kzg-4844](https://github.com/ethereum/c-kzg-4844) | 344 of 344 cases |
| Block hashes of execution payloads, Bellatrix to Izar | 55,403 of 55,403 payloads that have their real hash |
| Signatures and key agreement on secp256k1, on top of [libsecp256k1](https://github.com/bitcoin-core/secp256k1) | 959 of 1,215 cases of [Project Wycheproof](https://github.com/C2SP/wycheproof), 256 not run |
| Node records and discovery v5.1 | 8 of 8 vectors on [its page](https://github.com/ethereum/devp2p/blob/master/discovery/discv5/discv5-wire-test-vectors.md) |
| Connections (Noise, yamux, mplex), gossipsub and the requests between nodes | the vectors of cacophony and snow for Noise, those of RFC 7748 and RFC 8439 for its ciphers, and messages from the tests of Lodestar and Lighthouse. [With other clients](#with-other-clients): eth-cl-rattle, Lighthouse, Prysm, Teku, Nimbus, Lodestar, Grandine, Silver and ethlambda |
| The same connections over QUIC, on top of [ngtcp2](https://github.com/ngtcp2/ngtcp2) and [OpenSSL](https://github.com/openssl/openssl) | 4 of 4 certificates in [libp2p's specs](https://github.com/libp2p/specs/blob/master/tls/tls.md) and 15 of 15 in the tests of rust-libp2p, handshakes in both directions with eth-cl-rattle v0.5.1, and requests and gossip with [eight other clients](#with-other-clients) |
| Port mapping with UPnP and NAT-PMP, for nodes in a home network | There are none for this. The tests use a made-up router, and no real one was asked yet |
| Fork choice of all forks, with late payloads and optimistic sync | 980 of 980 cases of `fork_choice`, 10 of 10 of `sync`, and 10,304 of 10,304 of the specs' compliance tests (minimal, Altair to Gloas). Each in three ways: with everything kept, with final blocks forgotten, and with the states of older blocks dropped and made again when needed. After 374 blocks of Hoodi without finality, a store that keeps 64 states takes 1.3 GiB in place of 2.3 ([more](docs/DESIGN.md#fork-choice)) |
| Fast confirmation of all forks: which block can no longer be replaced if the network is well | 1,686 of 1,686 cases of `fast_confirmation` (minimal, Altair to Izar) |
| Which messages from the gossip network a node passes on, of all forks | 3,629 of 3,629 `gossip_*` cases of `networking` |
| What a validator must not sign (EIP-3076), with a record on disk | 38 of 38 cases |
| Who breaks the rules: two blocks for a slot, two votes for a target, votes that surround others | There are none for this. In 268,800 random histories, it found the same as a slow search |
| Payloads from builders: MEV-Boost and relays up to Fulu, and builders asked directly from Gloas on | 19 of 19 examples of the [builder API](https://github.com/ethereum/builder-specs), in SSZ and JSON |
| Blocks, payloads, blobs, columns and states on disk, which survive a stop at any write | The blocks, states and sidecars of 1,888 of these tests come back as they were |
| Keystores and keys from seeds (EIP-2333, 2334, 2335 and BIP-39) | the examples in these EIPs |
| The deposit contract's tree, with its snapshots (EIP-4881) | 512 of 512 cases |
| Votes, operations and bids that wait for a block, and blocks of all forks made from them | None are published. In the tests, each block of a chain through all forks passes the whole transition with its signatures |
| What to ask other nodes for: from a checkpoint to the head, back to the oldest blocks, and single blocks | None are published. Of the last 2.5 million made-up networks with slow, silent, lying and withholding nodes, all but one gave the whole chain without a standstill. What held that one up is corrected |
| Blocks from before the state that a node starts from, with their payloads and columns | None are published. In a private network, all 344 slots of a node that had started in the middle were the same as those of its peer, over the forks to Heze. On Hoodi, 19,456 older slots came in 13 minutes, and 32 of them that were compared with a public node were the same ([more](docs/DESIGN.md#blocks-from-before-the-start)) |
| Networks' files: `config.yaml`, the first state, nodes to start from | The files of mainnet, Sepolia and Hoodi say the same as what is built in |
| A private network: its settings, keys and first state, and a script that runs two nodes of finished programs in it | eth-cl-rattle v0.5.2 starts from it and gets final over the forks from Electra to Heze, with 100 % of blocks and votes. For 64 validators from the same words, ethereum-genesis-generator has the same proposers and payload committees ([more](docs/PRIVATE_NET.md)) |
| A validator client: duties, checks, slashing protection, several nodes, exits, a key manager, from Electra to Izar | 1,601 of 1,601 tests of blocks and gossip have messages that it would have signed the same way (minimal, all forks). It also ran with a made-up network, and all its questions went to our own Beacon API with made-up answers behind it. With a node of eth-cl-rattle in a private network from Electra to Heze, all its blocks and votes got into the chain. In one that begins with Izar, those of the counted epochs did too. In three other epochs it was killed twelve times, and none of the 628 signatures in all blocks used a leaf a second time. That was a corrected node: v0.5.2 misses some of its blocks from some epochs after Gloas on ([why](docs/PRIVATE_NET.md#limits)) |
| Izar's keys that sign, and their secrets for RANDAO | 630 of 636 values that the specs' code gave: keys and signatures, secrets and their tree, signing roots. The other six are bids, which only builders sign |
| The Beacon API for validators, explorers and light clients, on an HTTP server of its own. A node answers with it, and a server for tests can too | 751 of 751 chains of `sanity`, `finality` and `random` (minimal) are answered as the files say, and the JSON of all containers agrees with the values of 63,482 of 63,482 cases of `ssz_static` (minimal) |
| A node, `beacon node`: it starts from a checkpoint or from its own folder, follows the chain with an execution client, makes blocks and serves validators | In private networks with a second node of eth-cl-rattle or of its own kind, all blocks and votes got into the chain, from Electra to Heze and from Heze to Izar, also when one node was away for some epochs. In runs with blobs from Fulu to Izar, both nodes had all columns that they should, also a node that got only half of them. Without validators it followed two public networks for an hour each: Hoodi without an execution client (305 of 305 heads), and `orb-devnet-1` with one (307 of 307) ([more](docs/DESIGN.md#the-network-and-a-node-that-follows-a-chain)) |
| Fair shares for all peers, so that a few can't take what is there for everybody | There are none for this. Each of the limits has a test, and many were measured with a peer that does its worst ([all limits](docs/DESIGN.md#what-others-can-take-and-where-it-ends)) |
| Not there yet | From Izar on there are no builders. Validators never ran on a public network, no real relay was asked for a bid, and nothing ran for days |

## With other clients

`apps/peer_probe` dials a node, or waits for one, and says who it is, what it answers and what went wrong. It asks for the status, the metadata and a ping, for the last five blocks and payloads, and then for one of them by its root, for the blocks up to one, and for a column. It follows the gossip of its fork and puts what comes onto a tape. `peer_probe judge` goes through such tapes afterwards with a state and its block: it applies the blocks, and asks the rules of gossip about each message.

On December 28, 2026 it visited 13 nodes of the public test network orb-devnet-1, which has all forks up to Izar from the start. There were 26 visits of up to a minute, one at a time and none to a node more than twice, without validators.

| Client | QUIC | TCP | Votes for a slot |
|---|---|---|---|
| Lighthouse v8.4.0-rc.2, two nodes | Everything | Everything, with yamux | 254 of 255 |
| Prysm v7.5.0-rc.2, two nodes | All but blocks by head | The same, with yamux | 220 of 255 |
| Teku v26.12.1, two nodes | All but blocks by head from one. The other one didn't say who it is and cut the blocks off | All but blocks by head, with mplex | 81 of 253 |
| Nimbus, one node | Everything, but it left after 30 seconds | Everything, with mplex | 255 of 255 |
| Lodestar v2.0.0, two nodes | Everything | Everything, with mplex | 254 of 254 |
| Grandine 3.0.0, one node | All but blocks by head | The same, with yamux | 255 of 255 |
| Silver v0.1.0-alpha.27, two nodes | All but blocks by head. One left after 33 seconds | Both refused the connection | 248 of 256 |
| ethlambda v2.0.1, one node | All but blocks by head | The same, with yamux | 254 of 254 |

"Everything" is the handshake, identify, all requests above, and gossip with blocks, payloads, columns and both kinds of votes. Only peers that said early enough that they keep all columns were asked for one, and those gave it. The last column has the votes that one peer handed on for a slot, and how many a block had later: averages over all slots that we heard from start to end, for Teku from one of the nodes. By its source, Teku doesn't hand on votes that come before the block that they are for, and that may be why it has fewer. One node of Prysm left out nearly all votes of two slots, and we don't know why. In the other 13 slots it was 238 to 256. Of 17,568 votes, 16 came after the next slot had begun.

The judge applied the 104 blocks of slots 737 to 844, with all signatures and the ends of three epochs: 28 were made by Teku, 20 by Prysm, 19 by Lodestar, 18 by Lighthouse, 17 by Silver and 2 by Nimbus. Their states are those that the blocks name. We asked the network's public Beacon API for two of them and for one payload, which no visit had brought. Of 26,125 messages from gossip the judge could check 23,870, and found none of them wrong. The rest came too late, or their block or payload did, or never. When one byte of a signature or proof is changed on a tape, it says so. A payload counts as valid here if its hash is right, since there was no execution client.

The node itself, `beacon follow`, then followed that network for 67 minutes, without an execution client. It refused none of the 323 blocks and no vote, and at the end of 328 of 329 slots it had the same head as a node of eth-cl-rattle beside it. Later it went from the first slot to the head with eth-rattle as its execution client, 2,590 slots in 135 seconds, and stayed there for 61 minutes: none of the blocks, payloads and votes was refused, and at the end of 307 of 307 slots its head was that of the network's public node. [How that went](docs/DESIGN.md#the-network-and-a-node-that-follows-a-chain).

Before, eth-cl-rattle v0.5.1 ran on the same machine with real blocks of Hoodi, and all requests worked both ways, over QUIC, yamux and mplex, except for blocks by head, which it offers and then refuses. There was no gossip, since the blocks were old. Of twelve nodes of Hoodi that we dialed over TCP that day, two nodes of Lighthouse and one of Prysm answered everything, three of Teku were full and left at once, and one of Nimbus had no blocks yet.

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
./conformance numbers PATH/TO/TESTS minimal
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

A node on the test network Hoodi, with an execution client beside it:

```sh
./beacon node --network hoodi --data-dir NEW-FOLDER --checkpoint-sync-url URL-OF-A-NODE-YOU-TRUST \
    --execution-endpoint http://127.0.0.1:8551 --execution-jwt-secret FILE --api-port 5052
./beacon node --help
```

A node that starts from a checkpoint gets the older blocks from others, too, as far back as the specs want every node to have them. They wait for everything newer, and take tens of gigabytes. `--backfill false` leaves them out ([more](docs/DESIGN.md#blocks-from-before-the-start)).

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
| `apps/stall` | Stands in for a relay and a builder that are good, slow, silent or lying, for tests of a node |
| `tools/private_net` | Runs two nodes in a private network, and checks what they do |
| `pkg/web` | A server and a small client for HTTP/1.1 |
| `pkg/beacon_api` | What the Beacon API answers, whatever keeps the blocks and states |
| `apps/beacon` | The program: a node that follows a chain, answers the Beacon API and makes blocks for validators. It also applies saved blocks of a network, by themselves or through the queues, tasks and files of a node, and gives the root of a state |
| `apps/conformance` | Runs the official tests |
| `apps/speed` | Times the parts that take most of the time |
| `apps/discover` | Finds nodes and prints their records |
| `apps/quic_probe` | Connects to a peer over QUIC, waits for one, or times it |
| `apps/peer_probe` | Talks with a node of any client, says what worked, and judges afterwards what came |

[docs/DESIGN.md](docs/DESIGN.md) says why it is built like this, with measurements. [docs/CLIENTS.md](docs/CLIENTS.md) says what was learned from which client.

## Licenses

GPL-3.0-only, see [LICENSE](LICENSE). The folder `.claude/skills/blood` holds the instructions for coding agents from the [Blood repository](https://github.com/anomalyco/blood) at v0.0.25, under its MIT license. The text in `pkg/kzg/trusted_setup.blood` is the file `src/trusted_setup.txt` of c-kzg-4844 v2.1.8, under the Apache License 2.0. `pkg/libp2p_ngtcp2/shim.c` learns from the C layer of the package `quic` of the Blood repository, and has its notice (MIT). Programs that speak QUIC contain ngtcp2 (MIT) and OpenSSL (Apache License 2.0), whose licenses `tools/get_quic.sh` leaves beside the libraries. `pkg/engine/examples.jsonl` has the examples of the [Engine API](https://github.com/ethereum/execution-apis), and `pkg/engine/calls.jsonl` has calls from the tests of the [execution specs](https://github.com/ethereum/execution-specs), both CC0. `pkg/builder_link/examples.jsonl` has the examples of the [builder API](https://github.com/ethereum/builder-specs), also CC0.
