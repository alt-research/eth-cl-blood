# Parallel registry reads and public devnet checks, 1 January 2027 UTC

Blood CL `ec1c721` uses the existing registered-key reader on several workers.
The baseline was its parent `c3571b3`. Both are local Orb-2 development builds.
The Rattle CL executable matched the [December 30 benchmark](../2026-12-30/inputs.json)
at `2ae60a1`. The [measurements](results.json) use `base` for the parent and
`trial` for the new build.

## Hoodi signed replay

Each process started from slot 4,627,200 without a saved key file. The state, config
and concatenated blocks matched the SHA-256 digests of the December 30 Hoodi inputs.
All runs accepted the same 403 signed blocks in order through slot 4,627,629.
Separate controls checked that the new build accepted the original first block and
rejected a modified signature, an incorrect state root and a truncated block.

| Six workers, median of three | Elapsed seconds | CPU seconds | Peak RSS, MiB |
|---|---:|---:|---:|
| Blood before | 20.04 | 98.63 | 673.0 |
| Blood after | 15.36 | 64.62 | 667.2 |
| Rattle | 27.05 | 70.49 | 777.9 |

On an AMD EPYC 7B12 each client took a turn on logical CPUs 18–23. Each went
first once. Blood used `apply` with `BLOOD_THREADS=6` and Rattle used `blocks --threads 6`.
GNU time measured the whole process including startup. CPU seconds combine user
and system time. The single-worker checks used CPU 18 once each. Other tasks ran
on the same VM. These results measure replay with a cold key table. They do not
establish a steady-state block processing gain.

## Orb devnet 2

For each run Blood CL and Blood EL (`9ccd71e`) started with empty temporary
stores, a target of 32 peers and no validators. The nodes used the public network
configuration with additional peer records from the public beacon API.
Each attempt used logical CPUs 3–6 and 19–22. Runs alternated which build went
first across three pairs. Timing ended when the local non-optimistic canonical
header matched the public finalized header for slot 1,024 and the EL reached
block 1,022. Each run also checked the canonical execution hash, state root and
receipts root against the public payload. The sum of the two processes' RSS
was sampled about every 100 ms. Separate peaks need not coincide.

| Median of three | Elapsed seconds | Combined peak MiB | CL peak MiB | EL peak MiB |
|---|---:|---:|---:|---:|
| Blood before | 35.198 | 839.97 | 490.77 | 393.17 |
| Blood after | 36.487 | 871.50 | 459.32 | 410.11 |

Time and memory ranges overlapped. The combined median increased, so these
measurements do not establish a sync speed or pair memory improvement.
All six runs agreed on the [beacon root](https://beacon.orb-devnet-2.ethpandaops.io/eth/v1/beacon/headers/1024)
`0x43155a737fea7546a8640f6bca5a1fee68f6081f50d398a6c81076e5e368f71f`
and execution hash `0x278e844334690b400173609633475f9bd2ef10e3b4cec6e4fc32987bade59da1`.
The network file includes two churn settings that the client does not parse.
The activation quotient is fixed at 2,048 in the measurement code. The measurement
schedule selects a new core without applying entry churn. These results cover
this network and slot range only.

## Live checks

Independent fresh runs on logical CPUs 0–1 and 16–17 checked six consecutive
heads per network. Every accepted sample required zero lag, a non-optimistic
head, an online EL and `eth_syncing` false. The head and the local finalized
checkpoint matched public beacon roots at their slots. Each canonical local
execution block matched the public envelope's hash, state root and receipts root.
These checks exercised payloads delivered by the CL through the Engine API.
There were no validator duties or independent EL peer sync tests.

The new build verified Orb-2 slots 1,231–1,236 and Hegota-1 slots 22,891–22,896.
The respective finalized checkpoint slots were 1,152 and 22,816 at the first checks.
Both temporary node pairs stopped after the checks.

### Executable SHA-256 digests

| Executable | SHA-256 |
|---|---|
| Blood CL before | `7d142a1b786e517c1dd6db0af9c4218bede20e300ee2ba1f4cb41d369bb36e60` |
| Blood CL after | `7ee3985264f70a63414a1d8927edf8501727149b24df0e20c110869f0683f88c` |
| Rattle CL | `dbd40bf0f421cfbc715de2d8f1b8c21a79a5a778ab11c8c17997df9a57731dc3` |
| Blood EL | `82625d5d0ba31318616bfb8ce360642b4cf52f091d9bf99ecc76aa4a232d29d2` |
