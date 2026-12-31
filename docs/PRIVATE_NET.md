# A private network of two nodes

`tools/private_net/private_net.py` makes a small network on one machine, watches it for some epochs, says what it saw and stops it. Each of the two nodes is a beacon node, a validator client and an execution client, and each of these programs can be another one. So a program of this repository can be tried with finished ones beside it.

It is for tests only. Its keys come from words that everybody knows, its passwords are the same for all, and it isn't for real ETH. All programs listen on 127.0.0.1 only, and call nobody but each other.

## Run it

It needs Python 3 on Linux or macOS, `apps/genesis`, and the programs of the nodes, which are those of this repository or [eth-cl-rattle](https://github.com/alt-research/eth-cl-rattle/releases) v0.5.2 with its `beacon`, `validator` and `trusted_setup_4096.json` in one folder, and the execution client [eth-rattle](https://github.com/alt-research/eth-rattle).

```sh
blood build genesis.main -o genesis
blood build validator.main -o validator
tools/get_quic.sh && blood build beacon.main --release -o beacon
export GENESIS=$PWD/genesis BLOOD_VALIDATOR=$PWD/validator BLOOD_BEACON=$PWD/beacon
export RATTLE_BEACON=PATH/beacon RATTLE_VALIDATOR=PATH/validator ETH_RATTLE=PATH/client
tools/private_net/private_net.py run NEW-FOLDER
```

This takes about two and a half minutes with slots of 2 s and epochs of 8 slots: 20 s until the chain starts, one epoch that isn't counted, six that are, and one more for the last votes. `run` ends with 0 only if all was well, and with 1 if not. The folder keeps the settings, the logs of all programs (`node1/beacon.log` and so on) and their data.

| Command | |
|---|---|
| `run FOLDER` | Makes a network, watches it, checks and stops it |
| `start FOLDER` | Makes one and leaves it running, or starts what doesn't run of one that is there |
| `check FOLDER --epochs N` | Watches a running one for so many epochs, from the next one on |
| `status FOLDER` | What runs, on which ports, and the head and finality of each node |
| `pause FOLDER 2`, `resume FOLDER 2` | Stops the programs of a node, and starts them again |
| `stop FOLDER` | Stops all |

| Option | |
|---|---|
| `--nodes B/V/E,B/V/E` | The beacon node, validator client and execution client of each node. `rattle/rattle/eth-rattle` twice if nothing is said. There are `rattle` and `blood` for the beacon node, the same two for the validators, and `eth-rattle` and `eth-blood` for the execution client |
| `--program NAME=FILE` | Where a program is, instead of the environment: `--program eth-blood=FILE` or `ETH_BLOOD=FILE` |
| `--electra`, `--fulu`, `--gloas`, `--heze`, `--izar EPOCH` | When the forks come, or `never`. Electra and Fulu are there from the start, and the others don't come, if nothing is said. `--izar` needs `--heze 0` |
| `--validators 32,32` | How many each node has |
| `--slot-ms 2000`, `--preset minimal` | The length of a slot, at least 1000, and `minimal` or `mainnet` |
| `--port 21000` | The first of 20 ports. Each node has six: JSON-RPC, Engine API, Beacon API, TCP, discovery, QUIC. It has three more, for `--stall` and for the metrics |
| `--epochs 6` | How many epochs are counted |
| `--away 3-4` | Node 2 is stopped in these epochs and then comes back |
| `--back-options "--NAME VALUE"` | With `--away`: the beacon node of node 2 comes back with these options in place of those that it had from `--beacon-options` |
| `--crash 2-4` | Node 2's validator client is killed in every second slot of these epochs and started again |
| `--stall good,late/honest` | Each beacon node gets a stand-in for a relay and a builder, which does this in one slot after another, over and over. Before the stroke is what it does with a question for a bid, and after it what it does with a signed block |
| `--blobs 3,1,6` | A transaction in each slot from Fulu on, with so many blobs in one after another, over and over, at most 6. `--blobs 3,6/2` sends two in a slot. Then both beacon nodes keep all 128 columns, unless their options say otherwise |
| `--beacon-options "2:--NAME VALUE"` | More options for the beacon node of node 2. Can be there several times |

A few that were run with nodes of eth-cl-rattle v0.5.2, all with 100 % of the blocks and votes:

```sh
private_net.py run NEW-FOLDER --epochs 9 --fulu 2 --gloas 4 --heze 7                 # all forks from Electra on
private_net.py run NEW-FOLDER --epochs 10 --away 3-4                                 # finality stops meanwhile
private_net.py run NEW-FOLDER --epochs 9 --validators 48,16 --gloas 4 --away 3-4     # and here it goes on
private_net.py run NEW-FOLDER --preset mainnet --gloas 2 --epochs 4 --validators 64,64    # seven minutes
private_net.py run NEW-FOLDER --nodes rattle/rattle/eth-rattle,rattle/blood/eth-blood    # the validators and an execution client in Blood
```

And some with beacon nodes and validators in Blood, also with 100 % of the blocks, votes, right heads and sync messages, and with the same head on both nodes in every slot:

```sh
private_net.py run NEW-FOLDER --nodes rattle/rattle/eth-rattle,blood/blood/eth-rattle --epochs 9 --fulu 2 --gloas 4 --heze 7
private_net.py run NEW-FOLDER --nodes blood/blood/eth-rattle,blood/blood/eth-rattle --epochs 9 --fulu 2 --gloas 4 --heze 7
private_net.py run NEW-FOLDER --nodes rattle/rattle/eth-rattle,blood/blood/eth-rattle --epochs 10 --away 3-4    # the node in Blood is away
private_net.py run NEW-FOLDER --nodes rattle/rattle/eth-rattle,blood/blood/eth-rattle --preset mainnet --gloas 2 --epochs 4 --validators 64,64
```

## With Izar

```sh
private_net.py run NEW-FOLDER --gloas 0 --heze 0 --izar 1 --nodes rattle/rattle/eth-rattle,rattle/blood/eth-rattle
private_net.py run NEW-FOLDER --gloas 0 --heze 0 --izar 1 --nodes rattle/rattle/eth-rattle,blood/blood/eth-rattle
private_net.py run NEW-FOLDER --gloas 0 --heze 0 --izar 0 --epochs 7 --slot-ms 3000 --crash 2-4 --nodes rattle/rattle/eth-rattle,rattle/blood/eth-rattle
```

From Izar on, validators sign with post-quantum keys, and only those stay that registered one before. So `genesis network` makes a second key for each of them beside the first one, as `pq-NAME.json` with its two caches, and the first state has the registrations as if they had come in requests. The keys are small, with 4,096 signatures and secrets for 65,536 slots. A validator client signs only with keys whose leaves it counts: before it starts, it imports `signed.json` and `leaves.json`, which say that nothing is signed yet. Then the tool also looks in all blocks for a leaf that signed twice. With `--crash FIRST-LAST` it kills node 2's validator client in every second slot of these epochs, at any moment, and starts it again. Those epochs and the one after don't count, but their leaves do. The votes of the last slot before Izar don't count either, since Izar's blocks only take votes with the new keys.

## With builders

```sh
private_net.py run NEW-FOLDER --nodes blood/blood/eth-rattle,blood/blood/eth-rattle --slot-ms 3000 --fulu 2 --gloas 4 --heze 9 --epochs 12 \
    --stall good,late,empty,good,broken,forged,elsewhere,good,mad,blobs
```

`apps/stall` stands in for a relay until Fulu, and for a builder from Gloas on. Each beacon node has one of its own as `--builder`, and `apps/validator` names it as a builder for Gloas. The validator client of eth-cl-rattle v0.5.2 can't do that, so it sells blocks only until Fulu.

It has no payloads of its own. So it also stands between the beacon node and its execution client and hands all calls on. When the node orders a payload, it first orders the same one for itself, with its fees for the address `0x5a5a…5a`. By that address its payloads can be told apart in the chain. It also sends a transaction in each slot, since nobody buys an empty payload. From Gloas on, it needs a deposit: `genesis state FOLDER BLOCK.json 6000` puts one into the first state, for the key with the secret 6000. The upgrade to Gloas makes it a builder, and once that is final, it can bid.

| A question for a bid | |
|---|---|
| `good` | It sells the payload |
| `empty`, `broken` | It says that it has none, or 500 |
| `late` | It answers after three seconds |
| `forged` | The signature is of something else |
| `elsewhere` | The payload builds on another one |
| `mad` | Three words instead of a bid |
| `blobs` | It names more blobs than the header counts, or than a block may have |
| `phantom` | It names a blob that the payload doesn't have, and the header counts it too |

| A signed block | |
|---|---|
| `honest` | It gives the payload, or publishes it |
| `refuses` | 400 |
| `keeps` | It takes the block and does nothing |

At the end, the tool says how many blocks have a payload of the stall, and for how many it had a good one. All is well only if there is one at all, and if no block took a bid that anybody could have known to be bad.

With `--blobs`, it sells payloads with blobs, too. In Fulu it publishes them with the block. From Gloas on it gives them to its node together with the payload, since that node only knows the blobs of its own payloads:

```sh
private_net.py run NEW-FOLDER --nodes blood/blood/eth-rattle,blood/blood/eth-rattle --slot-ms 3000 --gloas 2 --heze 6 --epochs 8 --stall good --blobs 3,1,6
```

All 64 blocks had blobs there, 211 in all, and 48 of them had a payload of the stall. All blocks, votes and payloads came, and both nodes had all columns. The first try lost a payload in every slot right after one that the stall had sold: the bid is paid with a withdrawal in the next payload, and the stall's own order had its address there, too, not only for the fees. Nobody had seen that before, since the good offers never came one after another.

None of the bad answers costs a block. `phantom`, `refuses` and `keeps` do until Fulu: they come after the signature, and from then on there can be no other block of the slot. From Gloas on, they cost the payload.

With the command above, all 96 blocks of the counted epochs came, with all votes, and 24 of them had a payload of the stall. Half of the blocks came within 19 ms of the slot's start and nine of ten within 28 ms. Those that waited for a slow answer took 412 to 515 ms, since a sixth of the slot is all that a builder gets. With `rattle/rattle/eth-rattle` as the first node, slots of 6 s and `--fulu 2 --gloas 4 --epochs 7`, all 56 came too. With `good/keeps` in Gloas and Heze, all 64 blocks came, but 12 of the 79 in the chain have no payload. With a relay that kept every seventh payload in Electra and Fulu, 5 of 64 blocks were lost. In the slots after each one, the node made its own.

## With blobs

```sh
private_net.py run NEW-FOLDER --nodes rattle/rattle/eth-rattle,blood/blood/eth-rattle --epochs 9 --fulu 2 --gloas 4 --heze 7 --blobs 3,1,6
private_net.py run NEW-FOLDER --nodes rattle/rattle/eth-rattle,blood/blood/eth-rattle --epochs 10 --away 3-4 --gloas 2 --heze 6 --blobs 3,1,6
private_net.py run NEW-FOLDER --nodes blood/blood/eth-rattle,blood/blood/eth-rattle --epochs 7 --gloas 2 --heze 5 --blobs 3,1,6 \
    --beacon-options "1:--withhold-columns 64" --beacon-options "2:--disable-get-blobs true"    # node 2 has to make the rest
private_net.py run NEW-FOLDER --nodes blood/blood/eth-rattle,blood/blood/eth-rattle --validators 48,16 --epochs 14 --away 3-8 --gloas 2 --heze 6 --blobs 3,1,6 \
    --beacon-options "1:--withhold-columns 64" --beacon-options "2:--disable-get-blobs true"    # and here many blocks are final by then
private_net.py run NEW-FOLDER --nodes blood/blood/eth-rattle,blood/blood/eth-rattle --validators 48,16 --epochs 12 --away 5-5 --gloas 2 --heze 6 --blobs 3,1,6 \
    --beacon-options "2:--custody-group-count 8" --back-options "--custody-group-count 128"    # it needs the columns of old blocks
```

`stall blobs FOLDER --rpc URL,URL` sends them. An account of the first block pays for it, `0xa65b…6a0f`, whose key is the Keccak hash of words that are in `apps/stall/blobs.blood`. The numbers in the blobs come from a hash, so nobody has to keep them. It makes the transactions as they are since Osaka, with a proof for each cell, and sends them to both execution clients, since these aren't connected with each other. It begins with Fulu: before that, blobs go around in another form, and the beacon node of this repository can't hand on blocks of its own with blobs then.

At the end, the tool counts the blobs in the blocks. Of each block it asks both beacon nodes for all columns that they have, and for its blobs. The columns have to be the same on both nodes, and the blobs have to be the ones that were sent, byte by byte: the sender's log has a hash of each. All is well only if every fork since Fulu had blobs, and if both nodes have as many columns of every block as they should. Of a node of this repository, it also says how it got its columns.

In the first run above, 63 of 72 blocks had 210 blobs. In the second, the node in Blood was away for two epochs. It then made 416 columns of 7 blocks itself, and had all columns of all 70 blocks at the end. In the third, node 1 kept the first 64 columns of its blocks to itself, and node 2 made them all: 1,856 columns of 30 blocks, in 0.4 to 0.8 s for each block, but 3.1 s for the first one, since the numbers for it had to be loaded. All blocks and votes came in time in all three. With `--beacon-options "2:--custody-group-count 8"`, node 2 had its 8 columns of each block, which are too few for the blobs. A network that went from Heze to Izar with `--slot-ms 3000 --gloas 0 --heze 0 --izar 1 --epochs 5 --blobs 3,1,6` had 131 blobs in 40 blocks of Izar, and nothing was missing there either.

In the fourth, node 2 is away for six epochs while the chain goes on and stays final. When it comes back, node 1 has only half of the columns for it of the 35 to 39 blocks that it missed. Before December 29, 2026 it kept 25 to 30 of them so, in each of three runs. Now it makes the rest of these once the head is reached: 36 to 41 s of work on one thread, beside the new blocks. In three runs at the same time as the others, nothing was missing at the end. All blocks and votes came in time in all six, and the median for a new block was 5 to 6 ms with and without the gaps. If node 2 was stopped once more in the middle of catching up, it had kept 24 of 109 blocks with half of their columns before that day, and none after it.
In the fifth, node 2 keeps 8 columns, is away for an epoch, and is then told to keep all. Before December 29, 2026 it still had 8 columns of the 32 final blocks since epoch 1 at the end, in each of three runs. Now nothing is missing, in three runs as well: it got 56 columns of each of 39 final blocks from node 1, 2,184 in all, within five slots of 2 s, and made the other 64 of each. That took 53 to 55 s of work on one thread and was done 29 to 30 slots after the first columns came. All blocks and votes came in time in all six, and the median for a new block was 6 to 7 ms. With eth-cl-rattle v0.5.2 as node 1, it was the same in two runs before and two after.

## What it checks

Near the end of each slot it asks both beacon nodes for their head, their finality, the committees and the duties. At the end it reads the blocks of the counted epochs from both, and says for each node:

- in how many of its turns there was a block,
- how many of its votes got into blocks, how many of them had the right target and head, and how many slots that took,
- how many messages of its validators in the sync committee are in blocks, and from Gloas on how many of their votes that a payload was there.

The run needs 95 % of blocks, votes and right targets, and 90 % of right heads, sync messages and payload votes. Nodes must agree on blocks and finality, with all but the last two epochs final. Their heads must match in at least 90 % of scheduled slots. Missing observations count against that threshold. The report also tracks each node's head, distance from the current slot, execution height and final epoch. At least 90 % of progress samples must be complete. Both chains must advance over the observation window, and execution clients must have about as many blocks as the beacon chain. After `--away`, the epochs in which the node was away and the one after don't count, and the node should have the same head again within two epochs.

## Add a program

`tools/private_net/programs.py` has one function per program, which gives its command line, and a table for each kind. A beacon node, for example, needs a function like `rattle_beacon` and an entry in `BEACON`. It gets

- `net.folder` with `config.yaml`, `genesis.ssz`, `genesis.json` and `deposit_data.json`,
- the ports `node.api`, `node.tcp`, `node.udp` and `node.quic`, and the execution client on `node.engine` with the secret in `node.jwt`,
- `friends`, the records (`enr:…`) of the nodes that were started before,

and has to answer `/eth/v1/node/identity` with its own record.

## The first state

`apps/genesis` makes everything that the programs start from, and can be used alone:

```sh
genesis network FOLDER --validators 32,32 --gloas 2      # config.yaml, genesis.json, deposit_data.json, keys
genesis state FOLDER BLOCK.json                          # genesis.ssz
```

In between, an execution client has to start with `genesis.json`, and `BLOCK.json` is its answer to `eth_getBlockByNumber("0x0", false)`. The state names this block, so both sides agree on how the chain begins. The program checks that the hash of the block fits its fields. The state comes from signed deposits as the specs say, is upgraded to the fork of epoch 0, and has to pass `is_valid_genesis_state`.

## Limits

- Times of blocks are whole seconds in the execution client, so a slot can't be shorter than one. With eth-cl-rattle, it has to be longer than that: a payload has half a second, from a third of a slot before the block until a sixth of a slot after its start. Slots of 1.5 s worked, and with 1 s there was no block at all.
- If eth-cl-rattle has ordered no payload before the slot, it does so then. That is too late if half a second is more than a sixth of the slot, so with slots of 3 s or less such a block is always missed. It orders all blocks early whose validators it knows.
- eth-cl-rattle v0.5.2 forgets validators of `apps/validator` some epochs after Gloas, and then orders nothing early. With slots of 2 s, blocks are missed and the check says so.
- If two nodes have made blocks on different branches, eth-cl-rattle v0.5.2 also gives blocks of the dead ones when it is asked for a range of slots from before the last final block. A node of this repository takes that for wrong, as the specs say, and leaves it after the second time. That happens if a node is cut off and goes on making blocks.
- Both nodes are on one machine, with no delay between them.
- The chain has no transactions but those that come with `--stall` and `--blobs`, and nobody deposits, exits or is slashed.
- With blobs, eth-rattle takes at most 16 transactions of the account at once. So if no block takes them for a while, they aren't sent anew before one does.
- With 32 validators each, finality needs both nodes. eth-cl-rattle makes no blocks without another node.
- eth-blood needs Osaka at genesis here (`--fulu 0`). Gloas selects Amsterdam. When Heze is scheduled, the generator selects Bogotá with `hegotaDevnet: 1`, including on the default chain ID 1337. Use a matching draft of the execution client.
- What is said about eth-cl-rattle here holds for v0.5.2, which these runs used. v0.5.5 no longer gives blocks of dead branches. The rest wasn't tried again with it.
