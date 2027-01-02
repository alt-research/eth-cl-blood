# Orb devnet 2 from genesis, 2 January 2027 UTC

Blood CL `9d0689e` and seven other consensus clients were paired with the same
Blood execution client (`9ccd71e`). Blood finished all four trials and had the
lowest median elapsed time and combined peak RSS among pairs with a verified finish.
Three clients did not produce a comparable result.

| Consensus client | Verified / attempts | Seconds | Pair MiB | CL MiB | EL MiB |
|---|---:|---:|---:|---:|---:|
| Blood | 4/4 | 66.6 | 939.7 | 474.6 | 474.7 |
| Lodestar | 3/3 | 178.7 | 3272.8 | 2887.4 | 363.0 |
| Prysm | 1/1 | 275.5 | 3374.5 | 2944.5 | 474.6 |
| Lighthouse | 2/3 | 318.1 | 1517.1 | 1123.4 | 408.2 |
| Teku | 1/3 | 487.9 | 5247.3 | 4873.9 | 375.1 |
| Nimbus | 0/2 | — | — | — | — |
| Grandine | 0/2 | — | — | — | — |
| Rattle | 0/1 | — | — | — | — |

[Per-run results, build identifiers and live checks](results.json) include failed
attempts. Run prefixes are b for Blood, ld for Lodestar, p for Prysm, lh for
Lighthouse, t for Teku, n for Nimbus, g for Grandine and r for Rattle. The table
gives medians of verified attempts only. One successful run for Prysm or Teku
is limited evidence. Peer availability, network traffic and load varied on a
shared AMD EPYC 7B12. This is a comparison of these builds on this workload.

## Verification

The target was [finalized beacon slot 2,048](https://beacon.orb-devnet-2.ethpandaops.io/eth/v1/beacon/headers/2048)
and [execution block 2,042](https://beacon.orb-devnet-2.ethpandaops.io/eth/v1/beacon/execution_payload_envelopes/2048).
The public signed bid agreed with the public payload hash. Each finish required
the public genesis validators root, a canonical non-optimistic local header at
the target with the public root, and the canonical local execution block with
the public block hash, state root and receipts root. A more recent head could
still be optimistic. The elapsed time includes EL startup, CL startup and
waiting for the local header API, which sometimes timed out on Prysm.

Each attempt used empty temporary stores and eight logical CPUs. Up to four
pairs ran concurrently on different CPU sets with the same network files,
public boot records and a target of about 32 peers. A monitor polled process
RSS about every 100 ms between API calls, adding the CL and EL at each
sample for the pair peak. Separate peaks can occur at different times.
API delays can hide short peaks. Shared mappings can count twice. These
figures exclude temporary database storage outside the processes. Public
Orb-2 images came from ethpandaops except for the local Blood and Rattle
builds and the two Grandine alternatives below.

## Incomplete attempts and retries

- Rattle `853e956` rejected the Izar genesis state with FIRST_OFFSET.
- Grandine had no published Orb-2 image under ethpandaops. Both the Orb-1
  minimal image and develop-minimal rejected the genesis encoding. The
  second was stopped after repeated decoding errors.
- Nimbus advanced optimistically while its execution client remained at
  block zero. After a 180-second inactivity limit, a retry allowed 690 seconds.
  The last sample saw consensus slot 4,225 and execution height zero.
- Lighthouse's first attempt lacked the network's deposit contract block
  file. Both retries used the public file and allowed testnet sync from genesis.
- Teku exhausted its default Java heap. A 5 GiB heap under the same 7 GiB
  container limit ended with exit 137. The verified run allowed a 10 GiB heap,
  eight active JVM processors and a 16 GiB container limit. Other containers
  used a 7 GiB limit.

## Live validation

Separate fresh Blood CL and EL runs on eight logical CPUs checked six
consecutive live heads on each network. The Orb-2 slots were 4319–4324
and the Hegota-1 slots were 25901–25906.
At each sample the CL reported zero distance, a non-optimistic head and
an online EL. The EL reported no sync in progress. The local head and
finalized checkpoint matched public beacon roots at their slots, and the
canonical EL hash, state root and receipts root matched the public payload.
The CL supplied payloads through the Engine API. The tests excluded
validator duties and independent EL peer sync.

Orb support here is specific to the public measurement schedule. The two
churn settings described in [the prior report](../2027-01-01/README.md)
remain outside dynamic configuration.
