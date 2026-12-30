# Sync and replay measurements, 30 December 2026 UTC

Blood reached execution block 2,048 sooner than the other pairs that finished on Orb and Hegota devnet 1.
Rattle used less memory up to that block. By the first verified live head, Blood had the lower peak on
both networks. The two measurements cover different amounts of history.

## From genesis to execution block 2,048

Here and below, CL means consensus client and EL means execution client. The first two rows pair each CL with
its own EL. All other rows use the same Blood EL build so the CLs can be compared with a common execution client.

The table gives medians over successful runs. The fractions count finishes over all starts, including setup
failures. A dash means no verified finish. Most third-party clients have only one successful timing per network.
Peer discovery and load on the shared machine varied. For example, Rattle with its own EL took from 80.5 to
256.6 seconds on Hegota.

| CL + EL | Orb finishes | Orb seconds | Orb peak MiB | Hegota finishes | Hegota seconds | Hegota peak MiB |
|---|---:|---:|---:|---:|---:|---:|
| Blood + Blood | 3/3 | 92.6 | 924.7 | 3/3 | 72.4 | 633.2 |
| Rattle + Rattle | 3/3 | 150.6 | 745.2 | 3/3 | 119.7 | 509.7 |
| Rattle + Blood | 1/1 | 126.3 | 890.8 | 1/3 | 143.6 | 608.8 |
| Grandine + Blood | 1/2 | 593.5 | 3,110.9 | 1/1 | 190.5 | 648.4 |
| Lighthouse + Blood | 0/4 | — | — | 1/1 | 301.7 | 730.8 |
| Lodestar + Blood | 1/1 | 407.2 | 2,717.4 | 1/1 | 158.1 | 2,103.7 |
| Nimbus + Blood | 0/1 | — | — | 0/1 | — | — |
| Prysm + Blood | 1/1 | 406.4 | 2,439.9 | 1/1 | 243.9 | 943.2 |
| Teku + Blood | 1/2 | 639.4 | 3,732.3 | 1/1 | 214.5 | 1,748.3 |

Each pair started with empty stores on temporary storage and eight logical CPUs on one Intel Xeon machine.
Up to four pairs ran at once on separate CPU sets. The CLs used the network genesis files, three bootstrap
records and a target of about 32 peers. The other CLs in containers had a 7 GiB limit each. CLs fetched
blocks over the network and passed payloads to local ELs over the Engine API. These trials did not exercise
independent EL peer sync or validator duties.

The clock started before launching the EL. It stopped when the EL had the canonical block and the CL reported
its beacon block as non-optimistic. The target slot follows from the payload timestamp and genesis time.
We checked the finalized public beacon root, the block hash in the signed bid, and the execution hash, state
root and receipts root in the public envelope. A newer head could still be optimistic.

- Orb used [slot 2,195](https://beacon.orb-devnet-1.ethpandaops.io/eth/v1/beacon/blocks/2195/root).
- Hegota used [slot 2,048](https://beacon.hegota-devnet-1.ethpandaops.io/eth/v1/beacon/blocks/2048/root).

We sampled resident memory about every 100 ms. Peak means the largest simultaneous sum of CL and EL RSS,
including the client processes inside each container. The separate peaks can occur at different times.
Shared mappings can count twice, and short peaks between samples can be missed. RSS excludes temporary
database space outside the processes.

[All 33 attempts](attempts.csv) include the 23 finishes. For Blood and Rattle with their own ELs, the
initial runs continued to the live head. The two repeat rounds started both pairs together on each
network and swapped CPU sets for the second round.

### Incomplete attempts

- Rattle with Blood EL stopped advancing at heights 214 and 876 on Hegota before a successful retry.
- Nimbus advanced its consensus head on both networks with the optimistic flag set. Its EL stayed at genesis
  through the 165-second inactivity limit in each run.
- On Orb, the Hegota Lighthouse image rejected the genesis encoding. The Orb image refused ordinary
  genesis sync outside the data availability window. Two attempts with the
  [test-only genesis option](https://github.com/sigp/lighthouse/blob/eaabe7c7343032ae0abb4bf660302b7ae5eded9f/beacon_node/src/cli.rs#L1318-L1327)
  found peers but remained at genesis through the 165 and 300 second inactivity limits.
- Teku reached at least height 1,847 on Orb before the 525-second time limit. It finished on retry with
  a 900-second allowance. Grandine stalled at 1,334 on Orb and finished with a 300-second inactivity
  allowance and its current execution endpoint option.

## From genesis to a live head

These are single runs. The network advanced between starts. Times and peak RSS stop at the first verified
sample. Each pair then passed three more checks on consecutive slots.

| Network | CL + EL | Seconds | Peak MiB | First EL height | Verified CL slots | Last finalized slot |
|---|---|---:|---:|---:|---:|---:|
| Orb | Blood + Blood | 691.1 | 1,106.8 | 14,423 | 15,049–15,052 | 14,976 |
| Orb | Rattle + Rattle | 881.3 | 1,602.6 | 14,499 | 15,126–15,129 | 15,040 |
| Hegota | Blood + Blood | 270.3 | 785.8 | 7,509 | 7,514–7,517 | 7,424 |
| Hegota | Rattle + Rattle | 306.1 | 861.9 | 7,552 | 7,557–7,560 | 7,488 |

All [16 live checks](heads.csv) had zero lag, a non-optimistic CL head, an online EL with no outstanding
sync, and matching public head and finalized roots. The local envelope, signed bid and canonical EL block
agreed. Resubmitting each payload with `engine_newPayloadV5` returned `VALID` and its own hash.
On Orb the last two Rattle samples had different payload hashes at height 14,501. Each matched the head
at the time. The finalized blocks were earlier.

## Signed block replay

This separate test ran the CL alone. Each new process read a state at Hoodi slot 4,627,200 with 1,737,025
validators and no saved key file. It checked all 403 signed blocks through slot 4,627,629 in order.
One-worker trials used one logical CPU per client and exchanged CPUs after each pair. With six workers
the clients took turns on the same six logical CPUs. The table gives medians on an AMD EPYC 7B12.

| Workers | Client | Runs | Seconds | CPU seconds | Peak MiB |
|---:|---|---:|---:|---:|---:|
| 1 | Blood | 4 | 63.760 | 63.735 | 626.3 |
| 1 | Rattle | 4 | 76.685 | 76.670 | 699.4 |
| 6 | Blood | 3 | 20.890 | 101.720 | 670.2 |
| 6 | Rattle | 3 | 28.090 | 73.720 | 777.0 |

Blood took less elapsed time at both widths but used more CPU time with six workers.
[Replay measurements](replay.csv) label these series `main` and `multi`. The separate `set` series
rotated four builds across four CPUs on Hoodi and 423 Sepolia blocks. Compare within each series.
The Blood builds were the parallel reader (`start`), compact registry (`compact`) and registered-key
batches (`batch`). All 46 runs accepted every input slot in order.

## Builds

[Inputs and build identifiers](inputs.json) give the commits, binary and input digests, container
images by attempt, and public checkpoint hashes. The live tests used Blood CL `90f6245` and
[Blood EL](https://github.com/alt-research/eth-blood/commit/2d02fec36fafd221ec2514f19a6b83e9e5926d29)
built with Blood 0.0.25 and full LTO for the EL. The CL binary matched the replay build `batch`.
[Rattle CL](https://github.com/alt-research/eth-cl-rattle/commit/2ae60a14410b58e7a705a2f61d11dd9639f3311a)
was the same binary as `rattle_latest` in replay.
[Rattle EL](https://github.com/alt-research/eth-rattle/commit/c37d5108628e4fd922900cfb967187e24a2ccd5f)
used a Cargo release build with rustc 1.100.1.
