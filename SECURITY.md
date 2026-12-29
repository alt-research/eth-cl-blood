# Security

This is research. Nobody has audited it, also not its [releases](docs/RELEASES.md). It is written in
[Blood](https://blood-lang.org), an early pre-alpha language whose makers say not to use its cryptography
and TLS in production. Nobody has audited those either. The node uses them for its connections to other
nodes over TCP, for messages of node discovery and for HTTPS.

Please don't run a validator with it that is worth anything. Fixes go into `main`, and from there into the
next release, but not into older ones.

## Report a problem

Please use GitHub's
[private vulnerability reporting](https://github.com/alt-research/eth-cl-blood/security/advisories/new)
and not a public issue. Say which version or commit it is about, and add the block, message or test that
shows it.

Reports are handled as time allows. You get credit in the advisory, unless you would rather not be named. If
the same block or message could also split or stop another client, please tell the Ethereum Foundation's
[bug bounty program](https://ethereum.org/en/bug-bounty/) first.

## What counts

- A block or state that is called valid although the consensus specs refuse it, or the other way around.
- A head, or a final block, that differs from the one that the specs choose.
- A message that is accepted, ignored or rejected wrongly.
- A wrong signature or KZG proof that is accepted.
- Any input from the network, from the execution client, from a builder or from a file that stops a program,
  or that costs it far more time or memory than it should. In Blood, a sum that doesn't fit into its type
  stops the program, so one odd number can be enough.
- A message that slashing protection lets a validator sign although it can be slashed for it, or a leaf of a
  post-quantum key that signs twice.
- A way to use the key manager without its token, or the API from a web page.
- Wrong use of memory in the C code here (`pkg/libp2p_ngtcp2/shim.c`, `pkg/secp256k1/shim.c`), or where Blood
  calls a library.

If the cause is in Blood itself or in one of the libraries, please tell its own project too.
[THIRD_PARTY.md](THIRD_PARTY.md) names them all.

## What doesn't count

- Side channels in the validator client. Nobody has checked it for them, so never give it a key that matters.
- What somebody can do who can write into the program's own folders.
- Input that only the person who runs the program can choose, such as a file with a network's settings.
- What the programs for tests do: `apps/stall`, `apps/genesis`, `apps/conformance`, `apps/speed`, the probes
  and `tools/private_net`. Their keys and passwords are public.
