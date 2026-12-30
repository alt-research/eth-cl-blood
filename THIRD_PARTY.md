# Third-party sources

The code and documents here are under the GNU General Public License, version 3 only (see
[LICENSE](LICENSE)). No code comes from another client: [docs/CLIENTS.md](docs/CLIENTS.md) says what was
learned from which. This page lists what else went into this repository and into its programs. Each license
was read in the source that is named, on December 29, 2026.

## In the programs `beacon` and `validator`

These are compiled or linked in. A release has their licenses in its folder `licenses`, by the names in the
last column.

| What | Used for | License | In `licenses` |
|---|---|---|---|
| [blst](https://github.com/supranational/blst) v0.3.17 | BLS signatures, and the curve under the blobs' proofs. In both programs | Apache-2.0 | `blst` |
| [c-kzg-4844](https://github.com/ethereum/c-kzg-4844) v2.1.8 | Commitments and proofs of blobs and cells. In `beacon` | Apache-2.0 | `c-kzg-4844` |
| [libsecp256k1](https://github.com/bitcoin-core/secp256k1) v0.8.0 | The keys of nodes. In `beacon` | MIT | `libsecp256k1` |
| [ngtcp2](https://github.com/ngtcp2/ngtcp2) 1.27.1 | QUIC. In `beacon` | MIT | `ngtcp2` |
| [OpenSSL](https://github.com/openssl/openssl) 3.5.10 | TLS 1.3 for QUIC. In `beacon` | Apache-2.0 | `openssl` |
| [Blood](https://github.com/anomalyco/blood) 0.0.25: its standard library, what its compiler adds to each program, and the packages `html`, `http`, `schedule`, `snappy`, `tls`, `tls.io` and `yaml`, which `package.lock` names with their hashes | Everywhere | MIT | `blood` |
| What Blood itself took from others: Unicode's tables, and parts that follow Zstandard, libdeflate, FDLIBM, Żmij, Dragonbox and others | Text, numbers and compression | Unicode-3.0, BSD-3-Clause, MIT, FDLIBM's own, Apache-2.0 with LLVM's exceptions | `blood-third-party`, `blood-unicode` |
| The trusted setup, `pkg/kzg/trusted_setup.blood`: the text of `src/trusted_setup.txt` of c-kzg-4844 v2.1.8. Its points come from the [KZG ceremony](https://github.com/ethereum/kzg-ceremony) | Blobs. In `beacon` | Apache-2.0 | `c-kzg-4844` |
| How characters decompose, `pkg/keystore/nfkd_tables.blood`, from the [Unicode Character Database](https://www.unicode.org/Public/17.0.0/ucd/) 17.0.0 | Passwords of keystores. In `validator` | [Unicode-3.0](pkg/keystore/LICENSE-UNICODE) | `unicode` |
| The division between C and Blood in `pkg/libp2p_ngtcp2/shim.c`, which learns from `pkg/quic` of Blood | QUIC. In `beacon` | MIT, with its notice in the file | `blood` |
| The settings, the start and the boot nodes of [mainnet](https://github.com/eth-clients/mainnet), [Sepolia](https://github.com/eth-clients/sepolia) and [Hoodi](https://github.com/eth-clients/hoodi), in `pkg/network_config/built_in.blood` and `pkg/spec` | To join these networks | CC0-1.0, Unlicense and MIT | in the notice below |

Both programs link the C library of the system (glibc, LGPL-2.1 or later) dynamically, so it isn't in them. Only
the few pieces of glibc and GCC that start a program are. Both have an exception for that, which puts no
conditions on the program.

The notice for the settings of Hoodi:

> MIT License
>
> Copyright (c) 2025 eth-clients
>
> Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated
> documentation files (the "Software"), to deal in the Software without restriction, including without
> limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the
> Software, and to permit persons to whom the Software is furnished to do so, subject to the following
> conditions:
>
> The above copyright notice and this permission notice shall be included in all copies or substantial portions
> of the Software.
>
> THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED
> TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL
> THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF
> CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
> DEALINGS IN THE SOFTWARE.

The Free Software Foundation lists MIT (as Expat), the 3-clause BSD license, Apache-2.0 and a license of Unicode as
[compatible with version 3 of the GPL](https://www.gnu.org/licenses/license-list.html). For Apache-2.0 that holds
for version 3 and not for version 2. The list names neither the notice of FDLIBM, which allows all use as long as it is
kept, nor the newer text Unicode-3.0, which is as permissive as MIT.

## The rules

| What | From | License |
|---|---|---|
| The rules of the consensus layer, in all packages | [Consensus specs](https://github.com/ethereum/consensus-specs) v1.7.3 and [EIPs](https://github.com/ethereum/EIPs) | CC0-1.0 |
| Those of the Beacon API, the key manager, builders and the Engine API | [beacon-APIs](https://github.com/ethereum/beacon-APIs), [keymanager-APIs](https://github.com/ethereum/keymanager-APIs), [builder-specs](https://github.com/ethereum/builder-specs), [execution-apis](https://github.com/ethereum/execution-apis) | CC0-1.0 |
| Those of the signatures from Izar on, in `pkg/xmss` | [lean-xmss](https://github.com/ethereum/lean-xmss) | Apache-2.0 |

## In this repository, but not in the programs of a release

| What | From | License |
|---|---|---|
| The contracts of a private network's first block, `apps/genesis/accounts.blood` | The EIPs, the consensus specs' deposit contract, and [sys-asm](https://github.com/ethereum/sys-asm) | CC0-1.0, and MIT for sys-asm |
| Examples of the Engine API, `pkg/engine/examples.jsonl` | [execution-apis](https://github.com/ethereum/execution-apis) | CC0-1.0 |
| Calls of the Engine API, `pkg/engine/calls.jsonl` | The tests of the [execution specs](https://github.com/ethereum/execution-specs) | CC0-1.0 |
| Examples of the builder API, `pkg/builder_link/examples.jsonl` | [builder-specs](https://github.com/ethereum/builder-specs) | CC0-1.0 |
| The G1 deserialization case `deserialization_fails_not_in_G1` in `pkg/bls/bls_tests.blood` | [bls12-381-tests v0.1.2](https://github.com/ethereum/bls12-381-tests/releases/tag/v0.1.2) | [CC0-1.0](https://github.com/ethereum/bls12-381-tests/blob/v0.1.2/LICENSE) |
| The words for keys, `pkg/keystore/words.blood` | [BIP-39](https://github.com/bitcoin/bips/blob/master/bip-0039.mediawiki), by Marek Palatinus, Pavol Rusnak, Aaron Voisine and Sean Bowe | MIT, by the notice above |
| Keystores, seeds and paths, in the tests of `pkg/keystore` | EIP-2333, 2334 and 2335, and the tests of [Teku](https://github.com/Consensys/teku), [Lighthouse](https://github.com/sigp/lighthouse) and [Nimbus](https://github.com/status-im/nimbus-eth2) | CC0-1.0, Apache-2.0 |
| Files with what validators have signed, in the tests of `pkg/slashing_protection` | The tests of Teku | Apache-2.0 |
| Messages between nodes, in the tests of `pkg/libp2p_reqresp` | The tests of [Lodestar](https://github.com/ChainSafe/lodestar) and Lighthouse | Apache-2.0 |
| A payload with its hash, in the tests of `pkg/payload_hash`, and digests of forks, in those of `pkg/transition` | The tests of Lodestar and Teku | Apache-2.0 |
| Handshakes of Noise, in the tests of `pkg/libp2p` | The vectors of [cacophony](https://github.com/haskell-cryptography/cacophony) and [snow](https://github.com/mcginty/snow) | Unlicense, and Apache-2.0 or MIT |
| Certificates, in the tests of `pkg/libp2p_quic` | The tests of [go-libp2p](https://github.com/libp2p/go-libp2p), which has those of libp2p's specs, and of [rust-libp2p](https://github.com/libp2p/rust-libp2p) | MIT |
| Names of peers, in the tests of `pkg/libp2p` | [libp2p's specs](https://github.com/libp2p/specs/blob/master/peer-ids/peer-ids.md), and one in the tests of rust-libp2p | The specs name none. MIT for rust-libp2p |
| A few known values, in the tests of `pkg/secp256k1`, `pkg/discv5` and `pkg/keystore` | EIP-8, EIP-155 and EIP-778, NIST's FIPS 197 and SP 800-38A, and RFC 7748, 7914 and 8439 | CC0-1.0, public domain, and the [IETF Trust's terms](https://trustee.ietf.org/license-info/) |
| Keys, signatures and secrets of Izar, in the tests of `pkg/xmss`, `pkg/vrf` and `pkg/validator_core` | Made with the consensus specs' code and [py-lean-pq](https://github.com/leanEthereum/leanVM/tree/main/bindings/python), as in [eth-cl-rattle](https://github.com/alt-research/eth-cl-rattle) | MIT or Apache-2.0 |
| `pkg/keystore/tools/nfkd_tables.py`, which writes the table above from that of eth-cl-rattle | Our own | GPL-3.0-only |
| `.claude/skills/blood`, which explains the language to coding agents | [Blood](https://github.com/anomalyco/blood) 0.0.25 | [MIT](.claude/skills/blood/LICENSE) |

## Not in this repository

- **The libraries in C.** The scripts `tools/get_*.sh` fetch them, and check their hashes.
- **Test vectors.** [docs/TESTS.md](docs/TESTS.md) says where each set is from. You download them yourself, and
  they keep their own licenses. The page with the vectors of node discovery has none, so
  `tools/get_discv5_vectors.sh` fetches it.
- **Files of Debian 10**, which `tools/get_sysroot.sh` fetches to link a release against.
