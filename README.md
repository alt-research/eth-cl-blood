# eth-cl-blood

An Ethereum consensus client written in [Blood](https://blood-lang.org).

It learns from the existing consensus clients and from [eth-cl-rattle](https://github.com/alt-research/eth-cl-rattle). The code is written anew, and is checked with Ethereum's official consensus tests.

> **Work in progress.** Nothing here is ready for use. Blood itself is early pre-alpha, and its makers say not to use its cryptography and TLS in production. Do not run validators with real ETH on this.

## What works

| Part | Official tests (v1.7.3, minimal and mainnet) |
|---|---|
| Encoding, decoding and hash tree roots of all containers, Phase 0 to Izar | 66,312 of 66,312 cases of `ssz_static` |
| BLS signatures, on top of [blst](https://github.com/supranational/blst) | 139 of 139 cases |
| KZG commitments and proofs for blobs and cells, on top of [c-kzg-4844](https://github.com/ethereum/c-kzg-4844) | 344 of 344 cases |
| Block hashes of execution payloads, Bellatrix to Izar | 55,403 of 55,403 payloads that have their real hash |
| Everything else | Not there yet |

## Try it

It needs Blood 0.0.25, Clang and Git on Linux.

```sh
tools/get_blst.sh
tools/get_ckzg.sh
export LIBRARY_PATH="$PWD/.native/ckzg:$PWD/.native/blst"
blood check
blood test
blood build conformance.main -o conformance
./conformance consensus PATH/TO/TESTS minimal fulu ssz_static
./conformance bls PATH/TO/BLS-TESTS
./conformance kzg PATH/TO/KZG-TESTS
./conformance payloads PATH/TO/TESTS
```

The program names each case that fails, and counts those that it can't run yet.

## Where things are

| Folder | |
|---|---|
| `pkg/spec` | Forks, presets and a network's settings |
| `pkg/ssz` | Simple Serialize: encoding, hash trees, and the derive for containers |
| `pkg/types` | All containers |
| `pkg/bls` | Keys, signatures and their checks |
| `pkg/kzg` | Commitments and proofs for blobs and cells, and the trusted setup |
| `pkg/payload_hash` | The block hash of an execution payload, and the blobs that it names |
| `pkg/engine` | Calls to an execution client as bytes, and the reading of its answers |
| `pkg/engine_link` | Sends these calls over HTTP |
| `apps/conformance` | Runs the official tests |
| `apps/speed` | Times the parts that take most of the time |

[docs/DESIGN.md](docs/DESIGN.md) says why it is built like this, with measurements. [docs/CLIENTS.md](docs/CLIENTS.md) says what was learned from which client.

## Licenses

GPL-3.0-only, see [LICENSE](LICENSE). The folder `.claude/skills/blood` holds the instructions for coding agents from the [Blood repository](https://github.com/anomalyco/blood) at v0.0.25, under its MIT license. The text in `pkg/kzg/trusted_setup.blood` is the file `src/trusted_setup.txt` of c-kzg-4844 v2.1.8, under the Apache License 2.0. `pkg/engine/examples.jsonl` has the examples of the [Engine API](https://github.com/ethereum/execution-apis), and `pkg/engine/calls.jsonl` has calls from the tests of the [execution specs](https://github.com/ethereum/execution-specs), both CC0.
