# eth-cl-blood

An Ethereum consensus client, written in [Blood](https://blood-lang.org): a beacon node and a validator client.

Ethereum is run by nodes, and each needs two programs. The execution client runs the transactions. The consensus client
agrees with all others on which block comes next. This is one of the second kind. It is an experiment in how far
one can get with a young language, and one more independent reading of Ethereum's rules.

> [!WARNING]
> **This is research. Don't use it with real ETH.** Nobody has audited it. Blood is early pre-alpha, and its makers say
> not to use its cryptography and TLS in production. [SECURITY.md](SECURITY.md) says more.

It learns from the other consensus clients, first of all from
[eth-cl-rattle](https://github.com/alt-research/eth-cl-rattle), its sister in the language Rattle. The code is written
anew. [docs/CLIENTS.md](docs/CLIENTS.md) says what was learned from which client.

## What it does

- **All forks from Phase 0 to Izar.** Izar is the draft with post-quantum signatures. The published tests of these rules pass
  here, 97,952 cases, most of them from the consensus specs v1.7.3.
- **A beacon node.** It starts from a checkpoint, follows the chain with an execution client, fetches older blocks and
  blobs, makes blocks, and answers the Beacon API. It talks with other nodes over TCP and QUIC.
- **A validator client.** It has keystores, slashing protection, doppelganger detection, a key manager, and several
  beacon nodes at once.
- **Payloads from builders**, through MEV-Boost or a relay up to Fulu, and from builders directly in Gloas and Heze.
- **Real networks.** It followed the test network Hoodi for an hour, and `orb-devnet-1`, which has Izar's rules, for
  another. In both, its head was that of the network in every slot that we compared.
- **Speed.** A block of Hoodi, with 1.74 million validators, takes 24 ms with all its signatures on one thread of an AMD
  EPYC 7B12, and 8 ms on six.

[docs/TESTS.md](docs/TESTS.md) has all results and how to get them again, and
[an hour on Hoodi beside three other clients](docs/TESTS.md#beside-other-clients).

## What isn't there

- **An audit**, and any experience with validators on a public network. They only ran in private ones.
- **Runs of days.** The longest one on a public network took less than two hours.
- **Mainnet.** Its settings are built in, but the node never ran there.
- **Builders from Izar on**, and a test with a real relay. Those that were tried were our own.
- **Port mapping in the node.** `pkg/portmap` can ask a router for it, but the node doesn't use it yet. At home, you have
  to open the ports yourself.
- **Programs for anything but x86-64 Linux.**

## Start with a release

You need x86-64 Linux with glibc 2.28 or newer (Debian 10, Ubuntu 20.04, RHEL 8 or later, not Alpine), and a
processor with AVX2: Intel since Haswell (2013), AMD since Zen (2017).

Get the archive and `SHA256SUMS` from the [releases](https://github.com/alt-research/eth-cl-blood/releases). Then:

```sh
sha256sum -c SHA256SUMS
tar -xzf eth-cl-blood-v0.1.0-x86_64-linux.tar.gz
cd eth-cl-blood-v0.1.0-x86_64-linux
./beacon node --network hoodi --data-dir data --checkpoint-sync-url URL-OF-A-NODE-YOU-TRUST \
    --execution-endpoint http://127.0.0.1:8551 --execution-jwt-secret jwt.hex --api-port 5052
```

- **The URL** is that of a beacon node or a checkpoint service for Hoodi. The node takes a final state from there and
  believes it, so take one that you trust.
- **The execution client**, such as geth, has to run beside it, with the same file `jwt.hex`. Without the two
  `--execution` options the node follows the chain too. But then nobody checks the payloads.
- **Room on the disk.** The node also fetches the older blocks that the rules want every node to have, in the hours after its
  start. For Hoodi that is about 30 GB by our estimate. `--backfill false` leaves them out.
- **Say which network you mean.** Without `--network`, it is mainnet.
- **Other nodes** reach yours at the ports 9000 (TCP and UDP) and 9001 (UDP).

`./beacon --help` and `./validator --help` list the commands. `./beacon node --help` has all options.

Is it at the head?

```sh
curl http://127.0.0.1:5052/eth/v1/node/syncing
```

## Build it

It needs x86-64 Linux, Blood 0.0.25, Clang, Git, curl, make and Perl.

```sh
tools/get_blst.sh
tools/get_ckzg.sh
tools/get_secp256k1.sh
tools/get_quic.sh
export LIBRARY_PATH="$PWD/.native/ckzg:$PWD/.native/blst:$PWD/.native/secp256k1"
blood test
blood build beacon.main --release -o beacon
blood build validator.main --release -o validator
```

These programs need the glibc of your system or a newer one. `tools/release.sh` makes those of a release, which run on
older systems too: [docs/RELEASES.md](docs/RELEASES.md).

A private network of two nodes on your own machine: [docs/PRIVATE_NET.md](docs/PRIVATE_NET.md).

## Where things are

| Folder | |
|---|---|
| `pkg/about` | The name and version of both programs |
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

## Documents

| | |
|---|---|
| [docs/DESIGN.md](docs/DESIGN.md) | Why it is built like this, with measurements |
| [docs/TESTS.md](docs/TESTS.md) | What was tested, how, and what came out |
| [docs/CLIENTS.md](docs/CLIENTS.md) | What was learned from which client |
| [docs/PRIVATE_NET.md](docs/PRIVATE_NET.md) | A private network |
| [docs/RELEASES.md](docs/RELEASES.md) | What a release needs, how to check one, and how to make one |
| [CONTRIBUTING.md](CONTRIBUTING.md) | How to help |
| [SECURITY.md](SECURITY.md) | What to expect, and where to report a weakness |

## License

GPL-3.0-only, see [LICENSE](LICENSE). [THIRD_PARTY.md](THIRD_PARTY.md) lists what comes from others.
