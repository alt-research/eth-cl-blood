# eth-cl-blood v@VERSION@ for x86-64 Linux

`beacon` is a node of Ethereum's consensus layer, and `validator` a validator client, both written in
the language [Blood](https://blood-lang.org). This is a research project that nobody has audited, and
Blood itself is an early version whose makers say not to rely on its cryptography. Don't run validators
with it on a network where they are worth anything.

## What it needs

- Linux with glibc 2.28 or newer: Debian 10, Ubuntu 20.04, RHEL 8 and whatever came later. It doesn't
  run on Alpine, which has another C library.
- A processor with AVX2: Intel since Haswell, AMD since Zen. On an older one, the programs stop with
  "Illegal instruction".

## A node on the test network Hoodi

```sh
./beacon node --network hoodi --data-dir data --checkpoint-sync-url URL-OF-A-NODE-YOU-TRUST \
    --execution-endpoint http://127.0.0.1:8551 --execution-jwt-secret jwt.hex --api-port 5052
```

It starts from a final state that the node at the URL names, so take one that you trust. An execution
client such as geth has to run beside it with the same `jwt.hex`. Without the two `--execution` options
it follows the chain too, but then nobody checks what is in the payloads. Other nodes reach it at the
ports 9000 (TCP and UDP) and 9001 (UDP).

`./beacon --help` and `./validator --help` have all commands and options.

## Source and licenses

The source is https://github.com/alt-research/eth-cl-blood/tree/@COMMIT@. `docs/RELEASES.md` there says
how to build the same files. The license is GPL-3.0-only, in LICENSE. THIRD_PARTY.md says what else went
into the programs, and `licenses` has the licenses of that.
