# Tests

What this client was run on, how to do that again, and what came out. Tests show that something works in the
cases that were tried. They prove nothing about the others.

## The vectors

None of them are in this repository. Each archive goes into a folder of its own:

| Folder | Archive | SHA-256 |
|---|---|---|
| `consensus` | `general.tar.gz` of the [consensus specs, v1.7.3](https://github.com/ethereum/consensus-specs/releases/tag/v1.7.3) | `3bb36a4b261a117ef69367dce45b5f143125e5491b98317d8ce45ca364026f02` |
| `consensus` | `minimal.tar.gz` | `4da82b30acaa225f373b708976fdbb46da23ddc09680fee8217c3ac3aabd764b` |
| `consensus` | `mainnet.tar.gz` | `b9e54e55b136396bdc756a0f032384a362378903ad970b15cc89893fc2bd4b54` |
| `compliance` | `comptests.tar.gz` of v1.7.3 | `b1f238b8d72b19aa8482be478845e1017061ab3e0f36ab94b67427ad1cf57e66` |
| `crypto` | `tests.zip` of the [cryptography specs, v0.1.0](https://github.com/ethereum/cryptography-specs/releases/tag/v0.1.0) | `eeb4893eb544f770810d9499007ebb0b9319431ea412bd54736e1c274da3d037` |
| `ssz` | The fixtures of the [SSZ specs, v0.2.0](https://github.com/ethereum/ssz-specs/releases/tag/v0.2.0) | `a4431f19f99b6f153517cc53c96a0aba6e0713255e7283f795452b13ca91a776` |
| `bls` | The YAML files of [bls12-381-tests, v0.1.2](https://github.com/ethereum/bls12-381-tests/releases/tag/v0.1.2) | `a4ef909b6248395094949a3bcdeb4e1b5b999733d4436f2c5006edba99d29279` |
| `slashing` | The [slashing protection tests, v5.3.0](https://github.com/eth-clients/slashing-protection-interchange-tests/releases/tag/v5.3.0) | `516d551cfb3e50e4ac2f42db0992f4ceb573a7cb1616d727a725c8161485329f` |
| `deposits` | `test_cases.yaml` of [EIP-4881](https://eips.ethereum.org/EIPS/eip-4881) | `0317dfca9bcc2ba709a6f082c40b9e126e4d7670b5b8743f2078d706953dd302` |

The three archives of the first folder all unpack to `tests`. Unpacked, everything takes about 11 GB.

Two more sets come with the scripts in `tools`: `get_secp256k1.sh` leaves those of
[Project Wycheproof](https://github.com/C2SP/wycheproof) beside the library, and `get_discv5_vectors.sh` fetches
the page with the [vectors of node discovery](https://github.com/ethereum/devp2p/blob/master/discovery/discv5/discv5-wire-test-vectors.md).

## Running them

After [building](../README.md#build-it):

```sh
tools/get_discv5_vectors.sh
blood build conformance.main --release -o conformance
tools/official_tests.sh ./conformance VECTORS LOGS
```

The script runs the parts side by side and checks each suite against the counts in the tables below.
A missing case fails the run even if all the remaining cases passed. Only two suites
allow exclusions in these pinned vectors. The payloads suite must account for 55,521 cases with at most 118
synthetic hashes excluded. The payload checker reports these on the individual runner lines as `made up`.
The script includes them in the excluded count and rejects any ordinary payload skips. The secp256k1 suite must account for 1,215 cases with at most 256 unusual X.509
encodings excluded. Review the counts and limits in `tools/official_tests.sh` when updating the vectors.

One part by itself:

```sh
./conformance consensus VECTORS/consensus/tests minimal fulu ssz_static
./conformance consensus VECTORS/compliance/tests minimal gloas
./conformance payloads VECTORS/consensus/tests minimal fulu
./conformance validators VECTORS/consensus/tests minimal
./conformance api VECTORS/consensus/tests minimal
./conformance storage VECTORS/consensus/tests NEW-FOLDER
./conformance ssz VECTORS/ssz/fixtures
./conformance kzg VECTORS/crypto/tests/kzg
./conformance bls VECTORS/bls
./conformance slashing VECTORS/slashing
./conformance deposits VECTORS/deposits
./conformance secp256k1 .native/secp256k1/src/wycheproof
./conformance discv5 .native/discv5/discv5-wire-test-vectors.md
./conformance keys PATH/TO/ETH-CL-RATTLE/crates
./conformance networks PATH/TO/NETWORKS
./conformance replay PATH/TO/NETWORK STATE.ssz PATH/TO/BLOCKS
```

It names each case that fails, and counts those that it can't run. `BLOOD_THREADS` says how many threads it uses.
Without that, it takes one for each processor that it may run on.

`blood test` runs the tests of our own, 1,861 of them, and needs no vectors.

## Results

All of these ran on December 29, 2026, with the code of v0.1.0 and with the C libraries built as for a release. None
failed. They took six minutes on 32 threads, beside other work.

| Suite | Minimal | Mainnet | What is compared |
|---|---|---|---|
| `ssz_static` | 63,482 | 2,830 | Encoding and root of each container |
| `operations` | 3,225 | 3,024 | The state after one operation |
| `epoch_processing` | 1,248 | 1,120 | The state after one step of an epoch |
| `sanity`, `finality`, `random` | 1,065 | 975 | The state after slots and blocks |
| `rewards` | 463 | 463 | Each validator's rewards |
| `fork`, `transition` | 503 | 437 | The step from one fork to the next |
| `genesis`, `shuffling` | 310 | 300 | The first state, and the order of validators |
| `fork_choice`, `sync` | 635 | 355 | The head, checkpoints and more after each step |
| `fast_confirmation` | 1,686 | 0 | Which block is confirmed |
| `networking` | 1,880 | 1,877 | Accept, ignore or reject for each message, and who keeps which columns |
| `light_client`, `merkle_proof` | 123 | 39 | Light clients, and proofs |
| Compliance of fork choice | 10,304 | 0 | As `fork_choice`, for chains that were made at random |
| **Together** | **84,924** | **11,420** | |

The archives have no cases where the table has a 0. With the libraries, that makes 97,952:

| Library | Passed |
|---|---|
| SSZ specs | 575 |
| KZG | 344 |
| BLS: 98 of bls12-381-tests, 20 of the cryptography specs, 21 of the consensus specs | 139 |
| Slashing protection | 38 |
| Deposit tree | 512 |

Other checks with these files, which aren't in that number:

| Check | Passed | Not run |
|---|---|---|
| Block hashes of all payloads in the cases, Bellatrix to Izar | 55,403 | 118, whose hashes are made up |
| Blocks and messages in the cases of `minimal` that our validator client would have signed the same way | 1,601 | 0 |
| The Beacon API's answers for the chains of `sanity`, `finality` and `random` of `minimal` | 751 | 0 |
| Wycheproof's cases for secp256k1 | 959 | 256, whose keys are in unusual forms of X.509 |
| Vectors of node discovery v5.1 | 8 | 0 |

These need other files or a disk, and ran with earlier versions of this code in December 2026:

| Check | Passed | Not run |
|---|---|---|
| Real blocks of Hoodi and Sepolia, applied with all signatures | 403 and 423 | 0 |
| Real blocks of orb-devnet-1, which has Izar's rules | 600 | 0 |
| Blocks, states and sidecars of the cases, written to the disk and read again | 1,888 | 0 |
| Values for Izar's keys that the specs' code made | 630 | 6 bids, which only builders sign |
| The files of five networks against what is built in | 5 | 0 |

## How some suites are run

- **Fork choice** runs each case in three ways: with everything kept, with final blocks forgotten, and with the
  states of older blocks dropped and made again when needed.
- **Payloads.** The cases can't ask an execution client. Their files say if a payload counts as valid.
- **Generic SSZ** names its types at run time. A small reader in `apps/conformance` handles them. For 360 of its
  cases the client has the same type, and then its own code has to give the same answer.

## What has no published tests

For these there are only our own:

- **Connections and gossip between nodes.** Noise is checked with the vectors of cacophony and snow, and its ciphers
  with those of the RFCs. QUIC's certificates are checked with those in the tests of go-libp2p and rust-libp2p. The
  rest was tried with [other clients](#with-other-clients).
- **Getting the chain from peers.** A test makes up networks with slow, silent, lying and withholding nodes.
- **What waits for a block, and making blocks.** Each block that we make passes the whole transition.
- **Finding validators that break the rules.** In 268,800 random histories it found the same as a slow search.
- **Builders.** Their 19 published examples are read right, and `apps/stall` stands in for a relay and a builder. No
  real relay was asked.
- **Port mapping.** The tests use a made-up router. No real one was asked, and the node doesn't use it yet.
- **Limits for what others can take.** Each has a test.

## Nodes and validators in networks

- **Private networks**, with a second node of eth-cl-rattle or of the same kind: all blocks and votes got into the
  chain, from Electra to Heze and from Heze to Izar, also when one node was away for some epochs. In runs with
  blobs, both nodes had all columns that they should. [PRIVATE_NET.md](PRIVATE_NET.md) says how to run one, and what
  its limits are.
- **A validator client that dies.** In three epochs of Izar in such a network, the validator client was killed twelve times and started
  again. None of the 628 signatures in all blocks used a leaf of a post-quantum key a second time.
- **Public networks**, without validators: Hoodi for an hour without an execution client, where 305 of 305 heads were
  those of the network, and `orb-devnet-1` for an hour with one, 307 of 307.
  [DESIGN.md](DESIGN.md#the-network-and-a-node-that-follows-a-chain) has the details.
- **Not yet:** validators on a public network, mainnet, and runs of days.

## Beside other clients

The [December 30 comparison](benchmarks/2026-12-30/README.md) covers sync from genesis on Orb and Hegota devnet 1
with execution clients, and separate replays of signed blocks from Hoodi and Sepolia.

On December 29, 2026 four clients followed Hoodi on one machine for an hour, each with an execution client that doesn't
know the chain's blocks, so none had its payloads checked. Before that they had 45 minutes to get to the head and
settle. All had the same 279 blocks in the end. Times are from the start of the slot to when the client's API says that
the block is there, or the payload.

| | Block, median | 9 of 10 | Payload, median | 9 of 10 | Processor | Memory, mean | Most |
|---|---|---|---|---|---|---|---|
| eth-cl-blood | 0.93 s | 1.66 s | 1.61 s | 3.19 s | 46 % of one | 1,615 MB | 1,774 MB |
| eth-cl-rattle v0.5.5 | 0.96 s | 1.68 s | 1.62 s | 3.18 s | 41 % | 1,359 MB | 1,457 MB |
| Lodestar v2.0.0 | 1.03 s | 1.76 s | 1.66 s | 3.22 s | 90 % | 3,705 MB | 3,853 MB |
| Lighthouse v8.4.0-rc.2 | 1.35 s | 2.08 s | 1.81 s | 3.20 s | 170 % | 4,756 MB | 5,487 MB |

What to keep in mind:

- It was one run. Most of each time is the way of the block through the network, which is another one for each node.
- eth-cl-rattle and Lighthouse were still fetching older blocks in that hour. This client couldn't do that yet: the
  program was that of the commit 296b5b4, from before older blocks. With them it needs
  [about twice the processor time](DESIGN.md#blocks-from-before-the-start) until they are there.
- From the start to the head it took 115 s, eth-cl-rattle 43, Lodestar 95 and Lighthouse 388.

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

The node itself, `beacon follow`, then followed that network for 67 minutes, without an execution client. It refused none of the 323 blocks and no vote, and at the end of 328 of 329 slots it had the same head as a node of eth-cl-rattle beside it. Later it went from the first slot to the head with eth-rattle as its execution client, 2,590 slots in 135 seconds, and stayed there for 61 minutes: none of the blocks, payloads and votes was refused, and at the end of 307 of 307 slots its head was that of the network's public node. [How that went](DESIGN.md#the-network-and-a-node-that-follows-a-chain).

Before, eth-cl-rattle v0.5.1 ran on the same machine with real blocks of Hoodi, and all requests worked both ways, over QUIC, yamux and mplex, except for blocks by head, which it offers and then refuses. There was no gossip, since the blocks were old. Of twelve nodes of Hoodi that we dialed over TCP that day, two nodes of Lighthouse and one of Prysm answered everything, three of Teku were full and left at once, and one of Nimbus had no blocks yet.

