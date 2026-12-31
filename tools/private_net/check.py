"""Watches a network over some epochs, and says whether all is well.

It takes no node's word for its own work: votes and sync messages are counted from the bits in the
blocks and the lists of who had to vote.
"""

import hashlib
import random
import time

from network import Trouble

# What has to be reached for the validators of nodes that were there all the time.
LEAST = {"blocks": 0.95, "votes": 0.95, "target": 0.95, "head": 0.90, "sync": 0.90, "ptc": 0.90, "same head": 0.90, "payloads": 0.95}


def bits(text, is_list=False):
    """The places of the bits that are set. The last one of a list only marks its end."""
    data = bytes.fromhex(text[2:])
    places = [i for i in range(8 * len(data)) if data[i // 8] >> (i % 8) & 1]
    return places[:-1] if is_list else places


class Watch:
    def __init__(self, net):
        self.net = net
        first = net.nodes[0]
        spec = first.beacon("/eth/v1/config/spec")["data"]
        self.per_epoch = int(spec["SLOTS_PER_EPOCH"])
        self.slot_time = int(spec["SLOT_DURATION_MS"]) / 1000
        self.gloas = int(spec.get("GLOAS_FORK_EPOCH", 2**64 - 1))
        self.izar = int(spec.get("IZAR_FORK_EPOCH", 2**64 - 1))
        self.start = int(first.beacon("/eth/v1/beacon/genesis")["data"]["genesis_time"])
        self.count = [len(net_keys(node)) for node in net.nodes]
        self.heads = {}
        self.final = {}
        self.heights = {}
        self.committees, self.duties, self.sync, self.ptc = {}, {}, {}, {}
        self.away = {}
        self.crashes = set()

    # ── Time ──

    def slot(self):
        return int((time.time() - self.start) // self.slot_time)

    def wait_until(self, slot, part=0.0):
        rest = self.start + (slot + part) * self.slot_time - time.time()
        if rest > 0:
            time.sleep(rest)

    def owner(self, validator):
        for i, count in enumerate(self.count):
            if validator < count:
                return i
            validator -= count
        raise Trouble(f"there is a validator more than those of the nodes: {validator}")

    def has_place(self, slot):
        """Whether a later block can hold the votes made in a slot. Izar's blocks only take votes with the new keys, so
        those of the last slot before it get into none."""
        return slot + 1 != self.izar * self.per_epoch

    # ── Looking ──

    def look(self, slot):
        """What all nodes say near the end of a slot, and once in each epoch who has which duty."""
        self.wait_until(slot, 0.85)
        epoch = slot // self.per_epoch
        self.heads[slot], self.final[slot], self.heights[slot] = {}, {}, {}
        for i, node in enumerate(self.net.nodes):
            if i in self.away:
                continue
            dead = node.dead()
            if dead:
                raise Trouble(f"node {node.number}: the {dead[0]} program has ended:\n{node.last_lines(dead[0])}")

            def data(path):
                reply = node.beacon(path, timeout=2)
                if reply is None:
                    raise Trouble(f"{path} returned 404")
                return reply["data"]

            try:
                head = data("/eth/v1/beacon/headers/head")
                self.heads[slot][i] = (int(head["header"]["message"]["slot"]), head["root"])
                points = data("/eth/v1/beacon/states/head/finality_checkpoints")
                self.final[slot][i] = (int(points["finalized"]["epoch"]), points["finalized"]["root"])
                self.heights[slot][i] = int(node.execution("eth_blockNumber")["result"], 16)
                # Later, nodes don't keep the states that say this.
                if epoch not in self.sync:
                    lists = data(f"/eth/v1/beacon/states/head/committees?epoch={epoch}")
                    self.committees[epoch] = {(int(c["slot"]), int(c["index"])): [int(v) for v in c["validators"]] for c in lists}
                    lists = data(f"/eth/v1/validator/duties/proposer/{epoch}")
                    self.duties[epoch] = {int(duty["slot"]): int(duty["validator_index"]) for duty in lists}
                    # There are no sync committees any more, and payload votes don't get into blocks.
                    if epoch >= self.izar:
                        self.sync[epoch] = []
                        continue
                    seats = data(f"/eth/v1/beacon/states/head/sync_committees?epoch={epoch}")["validators"]
                    self.sync[epoch] = [int(v) for v in seats]
                # The state of a block from before Gloas has no such committees.
                if self.heads[slot][i][0] >= self.gloas * self.per_epoch and epoch < self.izar and slot not in self.ptc:
                    seats = data(f"/eth/v1/beacon/states/head/ptc?slot={slot}")["validators"]
                    self.ptc[slot] = [int(v) for v in seats]
            except (Trouble, KeyError, TypeError, ValueError) as error:
                print(f"slot {slot}: node {node.number} doesn't answer: {error}")

    def looks(self, first, last):
        for slot in range(max(first, self.slot()), last + 1):
            if slot in self.crashes:
                # At any moment, so also between a signature and what is written about it.
                self.wait_until(slot, random.uniform(0, 0.4))
                node = self.net.nodes[1]
                node.kill("validator")
                node.start_validator()
            self.look(slot)

    # ── Counting ──

    def chain(self, node, first, last):
        """The node's blocks by their slots."""
        blocks = {}
        for slot in range(first, last + 1):
            answer = node.beacon(f"/eth/v2/beacon/blocks/{slot}")
            if answer:
                root = node.beacon(f"/eth/v1/beacon/blocks/{slot}/root")["data"]["root"]
                blocks[slot] = (root, answer["version"], answer["data"]["message"], answer["data"]["signature"])
        return blocks

    def report(self, first, last, now, apart=()):
        """Counts the epochs `first` to `last`, and gives back what isn't well. `now` is the last slot
        that was looked at. Epochs in `apart` are those in which a node was away or came back."""
        nodes = self.net.nodes
        per = self.per_epoch
        begin, end = max(first * per, 1), (last + 1) * per - 1
        here = [i for i in range(len(nodes)) if i not in self.away]
        chains = {i: self.chain(nodes[i], 0, now) for i in here}
        blocks = chains[here[0]]
        bad = []
        for i in here[1:]:
            different = [slot for slot in range(0, now) if (blocks.get(slot) or [None])[0] != (chains[i].get(slot) or [None])[0]]
            if different:
                bad.append(f"nodes {here[0] + 1} and {i + 1} have other blocks in the slots {different}")

        def root_at(slot):
            while slot not in blocks:
                slot -= 1
            return blocks[slot][0]

        tally = {name: [[0, 0] for _ in nodes] for name in ("blocks", "votes", "target", "head", "sync", "ptc")}
        delays, forks = {}, []
        calm = [epoch for epoch in range(first, last + 1) if epoch not in apart]
        voted = {}
        # Which message each key has signed with each of its leaves (from Izar on).
        leaves = {}
        for slot in sorted(blocks):
            root, version, message, signature = blocks[slot]
            if version == "izar" and slot > 0:
                leaves.setdefault((int(message["proposer_index"]), signature[2:10]), set()).add(root)
            if not forks or forks[-1][0] != version:
                forks.append((version, slot))
            for vote in message["body"].get("attestations", []):
                data = vote["data"]
                made = int(data["slot"])
                if made // per not in self.committees:
                    continue
                members = []
                for index in bits(vote["committee_bits"]):
                    members += self.committees[made // per].get((made, index), [])
                places = bits(vote["aggregation_bits"], is_list=True)
                if isinstance(vote["signature"], list):
                    if len(places) != len(vote["signature"]):
                        raise Trouble(f"slot {slot}: different numbers of signers and signatures")
                    for validator, one in zip(sorted(members[place] for place in places), vote["signature"]):
                        leaves.setdefault((validator, one[2:10]), set()).add(str(data))
                for place in places:
                    who = (made // per, members[place])
                    if who not in voted:
                        voted[who] = (data["target"]["root"] == root_at(made // per * per), data["beacon_block_root"] == root_at(made), slot - made)
        missing = []
        for epoch in calm:
            if epoch not in self.sync:
                bad.append(f"no node said who has which duty in epoch {epoch}")
                continue
            for slot in range(max(epoch * per, 1), (epoch + 1) * per):
                owner = self.owner(self.duties[epoch][slot])
                tally["blocks"][owner][1] += 1
                tally["blocks"][owner][0] += slot in blocks
                if slot not in blocks:
                    missing.append(f"{slot} (node {owner + 1})")
                    continue
                message = blocks[slot][2]
                if int(message["proposer_index"]) != self.duties[epoch][slot]:
                    bad.append(f"slot {slot} has a block of validator {message['proposer_index']} instead of {self.duties[epoch][slot]}")
                given = set(bits(message["body"]["sync_aggregate"]["sync_committee_bits"])) if self.sync[epoch] else set()
                for place, validator in enumerate(self.sync[epoch]):
                    tally["sync"][self.owner(validator)][0] += place in given
                    tally["sync"][self.owner(validator)][1] += 1
                # The next block says who has seen this one's payload in time.
                if slot in self.ptc and slot + 1 in blocks and self.has_place(slot):
                    seen = set()
                    for vote in blocks[slot + 1][2]["body"].get("payload_attestations", []):
                        if vote["data"]["payload_present"]:
                            seen |= set(bits(vote["aggregation_bits"]))
                    for place, validator in enumerate(self.ptc[slot]):
                        tally["ptc"][self.owner(validator)][0] += place in seen
                        tally["ptc"][self.owner(validator)][1] += 1
            for (made, _), members in self.committees[epoch].items():
                if not self.has_place(made):
                    continue
                for validator in members:
                    owner = self.owner(validator)
                    vote = voted.get((epoch, validator))
                    for name, is_good in (("votes", vote is not None), ("target", vote and vote[0]), ("head", vote and vote[1])):
                        tally[name][owner][0] += bool(is_good)
                        tally[name][owner][1] += 1
                    if vote:
                        delays[vote[2]] = delays.get(vote[2], 0) + 1

        print(f"\nepochs {calm[0]} to {calm[-1]}{' without ' + ', '.join(map(str, sorted(apart))) if apart else ''}, slots of {self.slot_time:g} s,"
              f" forks: {', '.join(f'{name} from slot {slot}' for name, slot in forks)}")
        print("%-24s" % "" + "".join("%-28s" % f"node {node.number}: {node.kinds['beacon']}, {node.kinds['validator']}" for node in nodes))
        names = {"blocks": "blocks of its turns", "votes": "votes in blocks", "target": "  for the right target", "head": "  for the right head", "sync": "sync messages in blocks", "ptc": "votes on payloads"}
        for name, title in names.items():
            print("%-24s" % title + "".join("%-28s" % ("%d of %d (%.1f %%)" % (got, due, 100 * got / due) if due else "-") for got, due in tally[name]))
            for i, (got, due) in enumerate(tally[name]):
                if due and got / due < LEAST[name]:
                    bad.append(f"node {i + 1}: only {got} of {due}: {title.strip()}")
        if missing:
            print(f"slots without a block: {', '.join(missing)}")
        print("votes by slots until they were in a block: " + ", ".join(f"{delay}: {delays[delay]}" for delay in sorted(delays)))
        if leaves:
            twice = [f"validator {validator} at leaf {int(leaf, 16)}" for (validator, leaf), messages in leaves.items() if len(messages) > 1]
            print(f"signatures with new keys in blocks: {len(leaves)}, and {len(twice)} leaves were used twice")
            if twice:
                bad.append(f"these signed twice with the same leaf: {', '.join(twice)}")
        self.report_heads(calm, bad)
        self.report_payloads(blocks, begin, end, bad)
        if self.net.stall:
            self.report_stall(blocks, begin, end, bad)
        if self.net.blobs:
            # Also those from the time when a node was away: it has to fetch their columns.
            self.report_blobs(blocks, begin, end, bad)
        return bad

    def report_heads(self, calm, bad):
        slots = [slot for epoch in calm for slot in range(max(1, epoch * self.per_epoch), (epoch + 1) * self.per_epoch)]
        looks = [slot for slot in slots if len(self.heads.get(slot, {})) == len(self.net.nodes)]
        same = sum(len(set(self.heads[slot].values())) == 1 for slot in looks)
        print(f"same head on all nodes: {same} of {len(looks)} complete looks, {len(slots) - len(looks)} missing")
        if not slots or same / len(slots) < LEAST["same head"]:
            bad.append(f"confirmed the same head in only {same} of {len(slots)} scheduled slots")
        for i, node in enumerate(self.net.nodes):
            samples = [slot for slot in slots if i in self.heads.get(slot, {}) and i in self.heights.get(slot, {}) and i in self.final.get(slot, {})]
            if not samples:
                bad.append(f"node {node.number}: no complete progress samples")
                continue
            first, last = samples[0], samples[-1]
            head = self.heads[last][i][0]
            height = self.heights[last][i]
            print(f"node {node.number}: head {self.heads[first][i][0]} to {head}, distance {max(0, last - head)}, "
                  f"execution {self.heights[first][i]} to {height}, final epoch {self.final[first][i][0]} to {self.final[last][i][0]}, "
                  f"{len(slots) - len(samples)} missing samples")
            if len(samples) < LEAST["same head"] * len(slots):
                bad.append(f"node {node.number}: incomplete progress data in {len(slots) - len(samples)} slots")
            if last - first >= self.per_epoch - 1 and (head <= self.heads[first][i][0] or height <= self.heights[first][i]):
                bad.append(f"node {node.number}: beacon or execution chain stalled between slots {first} and {last}")
        now = max(self.final)
        points = self.final[now]
        epoch = now // self.per_epoch
        print(f"final in epoch {epoch}: " + ", ".join(f"epoch {points[i][0]} by node {i + 1}" for i in sorted(points)))
        if len(points) < len(self.net.nodes) - len(self.away):
            bad.append("not all nodes say what is final")
        if len(set(points.values())) != 1:
            bad.append("the nodes don't agree on what is final")
        # A chain where most vote has everything final but the last two epochs.
        if not points or min(point[0] for point in points.values()) < epoch - 2:
            bad.append(f"the chain should have epoch {epoch - 2} final")

    def report_payloads(self, blocks, begin, end, bad):
        """How far the execution chain got. From Gloas on, a block's payload comes later or not at all."""
        numbers = [int(node.execution("eth_blockNumber")["result"], 16) for i, node in enumerate(self.net.nodes) if i not in self.away]
        due = sum(slot > 0 for slot in blocks)
        print(f"blocks of the execution chain: {', '.join(map(str, numbers))}, and {due} of the beacon chain")
        if min(numbers) < LEAST["payloads"] * due - 2:
            bad.append(f"only {min(numbers)} of {due} blocks brought a payload")

    def report_stall(self, blocks, begin, end, bad):
        """How many blocks took a payload of the stand-in for builders, and how many could have."""
        tricks = [trick.strip() for trick in self.net.stall.partition("/")[0].split(",")]
        counts, wrong = {}, []
        for slot in range(begin, end + 1):
            if slot not in blocks:
                continue
            _, version, message, _ = blocks[slot]
            body = message["body"]
            if "signed_execution_payload_bid" in body:
                is_sold = body["signed_execution_payload_bid"]["message"]["builder_index"] != str(2**64 - 1)
            else:
                is_sold = body["execution_payload"]["fee_recipient"] == "0x" + "5a" * 20
            is_good = tricks[slot % len(tricks)] == "good"
            count = counts.setdefault(version, [0, 0])
            count[0] += is_sold
            count[1] += is_good
            # Nobody can know before it is sold what is wrong with a phantom.
            if is_sold and not is_good and tricks[slot % len(tricks)] != "phantom":
                wrong.append(slot)
        print("blocks with a payload of the stall, of those for which it had a good one: "
              + ", ".join(f"{version} {sold} of {due}" for version, (sold, due) in counts.items()))
        if wrong:
            bad.append(f"blocks took bad bids of the stall in the slots {wrong}")
        if "good" in tricks and not any(sold for sold, _ in counts.values()):
            bad.append("no block has a payload of the stall")

    def report_blobs(self, blocks, begin, end, bad):
        """What became of the blobs: whether blocks have them, and whether the nodes have the columns that they should and
        give back what was sent. The blobs that were sent are known by their hashes."""
        sent = {}
        with open(self.net.nodes[0].file("blobs.log")) as file:
            for line in file:
                words = line.split()
                if len(words) == 3 and words[0] == "blob":
                    sent[words[1]] = words[2]
        counts, wanted = {}, {}
        for slot in sorted(blocks):
            if not begin <= slot <= end:
                continue
            root, version, message, _ = blocks[slot]
            hashes = blob_hashes(message)
            count = counts.setdefault(version, [0, 0, 0])
            count[0] += len(hashes)
            count[1] += bool(hashes)
            count[2] += 1
            unknown = [one for one in hashes if one not in sent]
            if unknown:
                bad.append(f"slot {slot} has blobs that nobody has sent: {unknown}")
            elif hashes and is_paid(blocks, slot):
                wanted[slot] = (root, version, [sent[one] for one in hashes])
        print("blobs in blocks: " + ", ".join(f"{version} {blobs} in {some} of {total}" for version, (blobs, some, total) in counts.items()))
        for version, (blobs, _, _) in counts.items():
            # Neither beacon node hands on blobs before Fulu, so none are sent.
            if not blobs and version != "electra":
                bad.append(f"no block of {version} has a blob")
        seen = {}
        for i, node in enumerate(self.net.nodes):
            if i in self.away:
                continue
            groups = int(node.beacon("/eth/v1/node/identity")["data"]["metadata"].get("custody_group_count", 0))
            lacking, wrong, other, least, asked = [], [], [], 128, 0
            for slot, (root, version, hashes) in wanted.items():
                if version != "electra":
                    data = node.bytes(f"/eth/v1/debug/beacon/data_column_sidecars/{root}")
                    columns = split_columns(data or b"")
                    least = min(least, len(columns))
                    if len(columns) < groups:
                        lacking.append(slot)
                    for index, column in columns.items():
                        if seen.setdefault((slot, index), column) != column:
                            other.append(f"{slot}/{index}")
                    # Fewer aren't enough for the blobs.
                    if len(columns) < 64:
                        continue
                asked += 1
                answer = node.beacon(f"/eth/v1/beacon/blobs/{root}", timeout=30)
                found = ["0x" + hashlib.sha256(bytes.fromhex(blob[2:])).hexdigest() for blob in (answer or {"data": []})["data"]]
                if found != hashes:
                    wrong.append(slot)
            print(f"node {node.number} keeps {groups} columns, and has {least} or more of each block"
                  + (f"; it gives back the blobs of {asked - len(wrong)} of {asked} blocks as they were sent" if asked else ", too few for the blobs"))
            for what, slots in (("lacks columns of the blocks", lacking), ("doesn't give back the blobs of the blocks", wrong), ("has other columns than another node", other)):
                if slots:
                    bad.append(f"node {node.number} {what} {slots}")
            if node.kinds["beacon"] == "blood":
                made = dict(line.rsplit(" ", 1) for line in node.bytes("/metrics", "text/plain", node.metrics).decode().splitlines() if line and not line.startswith("#"))
                print(f"  it asked its execution client {made['beacon_engine_getBlobsV2_requests_total']} times for blobs and got them {made['beacon_engine_getBlobsV2_responses_total']} times,"
                      f" which gave {made['beacon_columns_from_blobs_total']} columns; it made {made['beacon_data_availability_reconstructed_columns_total']} from others in"
                      f" {made['beacon_reconstructions_total']} times and {made['beacon_reconstruction_milliseconds_total']} ms, and sent {made['beacon_made_columns_sent_total']} of all these")
                # Older programs don't say this.
                if made.get("beacon_final_columns_fetched_total", "0") != "0":
                    print(f"  others gave it {made['beacon_final_columns_fetched_total']} columns of final blocks")


def net_keys(node):
    import os
    # Those from Izar on are beside the others.
    return [name for name in os.listdir(node.file("keys")) if name.startswith("0x")]


def blob_hashes(message):
    """The hashes of a block's blobs, by which its transactions name them."""
    body = message["body"]
    commitments = body["signed_execution_payload_bid"]["message"]["blob_kzg_commitments"] if "signed_execution_payload_bid" in body else body["blob_kzg_commitments"]
    return ["0x01" + hashlib.sha256(bytes.fromhex(one[2:])).hexdigest()[2:] for one in commitments]


def is_paid(blocks, slot):
    """Whether a block's payload is in the chain. From Gloas on, only the next block says so."""
    body = blocks[slot][2]["body"]
    if "signed_execution_payload_bid" not in body:
        return True
    later = [other for other in blocks if other > slot]
    if not later:
        return False
    return blocks[min(later)][2]["body"]["signed_execution_payload_bid"]["message"]["parent_block_hash"] == body["signed_execution_payload_bid"]["message"]["block_hash"]


def split_columns(data):
    """The columns in a list in SSZ, by their indices, which come first in each of them."""
    if not data:
        return {}
    count = int.from_bytes(data[:4], "little") // 4
    starts = [int.from_bytes(data[4 * i:4 * i + 4], "little") for i in range(count)] + [len(data)]
    parts = [data[starts[i]:starts[i + 1]] for i in range(count)]
    return {int.from_bytes(part[:8], "little"): part for part in parts}
