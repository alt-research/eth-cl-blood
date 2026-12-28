# eth-cl-blood

An Ethereum consensus client written in [Blood](https://blood-lang.org).

It learns from the existing consensus clients and from [eth-cl-rattle](https://github.com/alt-research/eth-cl-rattle). The code is written anew, and is checked with Ethereum's official consensus tests.

> **Work in progress.** Nothing here is ready for use. Blood itself is early pre-alpha, and its makers say not to use its cryptography and TLS in production. Do not run validators with real ETH on this.

## What works

| Part | Official tests (v1.7.3, minimal and mainnet) |
|---|---|
| Encoding, decoding and hash tree roots of all containers, Phase 0 to Izar | 66,312 of 66,312 cases of `ssz_static` |
| Merkle proofs into states and block bodies | 24 of 24 cases of `merkle_proof`, and 54 of 54 of `light_client/single_merkle_proof` |
| Generic SSZ, generalized indices, proofs and multiproofs | 575 of 575 cases of [ssz-specs](https://github.com/ethereum/ssz-specs) |
| The state, with long lists that its copies share and with remembered hash trees | Its cases are among those of `ssz_static` |
| Light clients, and what a node keeps for them | 84 of 84 cases of `light_client/sync`, `update_ranking` and `data_collection` |
| Upgrades of the state between all forks | 434 of 434 cases of `fork`, and 506 of 506 of `transition` |
| The first state from deposits | 10 of 10 cases of `genesis` |
| Which columns of the blobs a node keeps | 128 of 128 cases of `networking/get_custody_groups` and `compute_columns_for_custody_group` |
| BLS signatures, on top of [blst](https://github.com/supranational/blst) | 139 of 139 cases |
| Everything else | Not there yet |

## Try it

It needs Blood 0.0.25, Clang and Git on Linux.

```sh
tools/get_blst.sh
export LIBRARY_PATH="$PWD/.native/blst"
blood check
blood test
blood build conformance.main -o conformance
./conformance consensus PATH/TO/TESTS minimal fulu ssz_static
./conformance bls PATH/TO/BLS-TESTS
./conformance ssz PATH/TO/SSZ-SPECS/FIXTURES
```

The program names each case that fails, and counts those that it can't run yet.

## Where things are

| Folder | |
|---|---|
| `pkg/spec` | Forks, presets and a network's settings |
| `pkg/ssz` | Simple Serialize: encoding, hash trees, proofs, the derives for containers, and the long lists of the state |
| `pkg/types` | All containers |
| `pkg/bls` | Keys, signatures and their checks |
| `pkg/light` | Light clients, and what a node keeps to serve them |
| `pkg/sidecars` | Which columns of the blobs a node keeps |
| `apps/conformance` | Runs the official tests |
| `apps/speed` | Times the parts that take most of the time |

[docs/DESIGN.md](docs/DESIGN.md) says why it is built like this, with measurements. [docs/CLIENTS.md](docs/CLIENTS.md) says what was learned from which client.

## Licenses

GPL-3.0-only, see [LICENSE](LICENSE). The folder `.claude/skills/blood` holds the instructions for coding agents from the [Blood repository](https://github.com/anomalyco/blood) at v0.0.25, under its MIT license.
