#!/usr/bin/env python3
"""A small private network of two nodes on this machine, to test programs in.

    private_net.py run FOLDER [OPTIONS]      makes one, watches it for some epochs, checks and stops it
    private_net.py start FOLDER [OPTIONS]    makes one, or starts what doesn't run of one that is there
    private_net.py check FOLDER [--epochs N] watches a running one for some epochs
    private_net.py status FOLDER             says what runs, and what each node has
    private_net.py pause|resume FOLDER NODE  stops one node, or starts it again
    private_net.py stop FOLDER               stops all its programs

`run` and `check` end with 0 only if all was well. FOLDER must not be there before the first start.

Each node is a beacon node, a validator client and an execution client. All listen on 127.0.0.1
only, and the network speaks to nobody else. Its keys are known to everybody.
"""

import argparse
import os
import sys

import programs
from check import Watch
from network import Network, Trouble

FORKS = ("electra", "fulu", "gloas", "heze", "izar")


def read_line():
    parser = argparse.ArgumentParser(formatter_class=argparse.RawDescriptionHelpFormatter, description=__doc__)
    parser.add_argument("command", choices=["run", "start", "check", "status", "pause", "resume", "stop"])
    parser.add_argument("folder")
    parser.add_argument("node", nargs="?", type=int, help="for pause and resume: 1 or 2")
    parser.add_argument("--nodes", default="rattle/rattle/eth-rattle,rattle/rattle/eth-rattle", metavar="B/V/E,B/V/E",
                        help="each node's beacon node, validator client and execution client (default: %(default)s). "
                        f"There are {', '.join(programs.BEACON)}; {', '.join(programs.VALIDATOR)}; {', '.join(programs.EXECUTION)}")
    parser.add_argument("--program", action="append", default=[], metavar="NAME=FILE",
                        help="where a program is: genesis, rattle-beacon, rattle-validator, blood-validator, eth-rattle, eth-blood ... "
                        "It can also be in the environment, as RATTLE_BEACON=FILE")
    parser.add_argument("--port", type=int, default=21000, help="the first of the 20 ports that it uses (default: %(default)s)")
    parser.add_argument("--validators", default="32,32", metavar="N,N", help="how many each node has (default: %(default)s)")
    parser.add_argument("--slot-ms", type=int, default=2000, help="how long a slot is, at least 1000 (default: %(default)s)")
    parser.add_argument("--preset", choices=["minimal", "mainnet"], default="minimal")
    for fork, default in zip(FORKS, ("0", "0", "never", "never", "never")):
        parser.add_argument(f"--{fork}", default=default, metavar="EPOCH", help="(default: %(default)s)")
    parser.add_argument("--stall", metavar="TRICKS[/DEEDS]", help="each beacon node gets a stand-in for a relay and a builder, which does this in "
                        "one slot after another: good,late,forged/honest,keeps. See stall --help for all of them")
    parser.add_argument("--blobs", metavar="COUNTS[/AT-ONCE]", help="in each slot, so many transactions with blobs are sent (1), and one after another has so "
                        "many blobs, from 1 to 6: 3,1,6/2. Both nodes keep all columns then, unless --beacon-options says something else")
    parser.add_argument("--beacon-options", action="append", default=[], metavar="NODE:OPTIONS", help="more options for the beacon node of one node: "
                        "'2:--custody-group-count 8 --disable-get-blobs true'")
    parser.add_argument("--lead", type=int, default=20, help="seconds until the chain starts (default: %(default)s)")
    parser.add_argument("--epochs", type=int, default=6, help="how many epochs are counted, from the next one on (default: %(default)s)")
    parser.add_argument("--away", metavar="FIRST-LAST", help="run: node 2 is stopped in these epochs")
    parser.add_argument("--back-options", metavar="OPTIONS", help="run: with --away, the beacon node of node 2 comes back with these options in place of those that it had from "
                        "--beacon-options, such as \"--custody-group-count 128\"")
    parser.add_argument("--crash", metavar="FIRST-LAST", help="run: in these epochs, node 2's validator client is killed in every second slot and started again")
    return parser.parse_args()


def find_programs(options, kinds):
    files = {}
    for pair in options.program:
        name, _, path = pair.partition("=")
        files[name] = path
    needed = {"genesis", "stall"} if options.stall or options.blobs else {"genesis"}
    for kind in kinds:
        needed |= {f"{kind['beacon']}-beacon", f"{kind['validator']}-validator", kind["execution"]}
    for name in needed | {"trusted-setup"}:
        path = files.get(name) or os.environ.get(name.upper().replace("-", "_"))
        if path:
            files[name] = os.path.abspath(os.path.expanduser(path))
    for name in sorted(needed):
        if name not in files:
            raise Trouble(f"where is the program {name}? Say it with --program {name}=FILE")
        if not os.access(files[name], os.X_OK):
            raise Trouble(f"{files[name]} isn't a program")
    return files


def read_kinds(text):
    kinds = []
    for node in text.split(","):
        parts = node.split("/")
        if len(parts) != 3 or parts[0] not in programs.BEACON or parts[1] not in programs.VALIDATOR or parts[2] not in programs.EXECUTION:
            raise Trouble(f"{node} isn't BEACON/VALIDATOR/EXECUTION with programs that programs.py knows")
        kinds.append(dict(zip(("beacon", "validator", "execution"), parts)))
    return kinds


def read_extras(options, count):
    """The options of each beacon node beside the usual ones."""
    extras = {str(i + 1): [] for i in range(count)}
    for pair in options.beacon_options:
        number, _, words = pair.partition(":")
        if number not in extras:
            raise Trouble(f"{pair} doesn't begin with the number of a node")
        extras[number] += words.split()
    if options.blobs:
        for words in extras.values():
            if "--custody-group-count" not in words:
                words += ["--custody-group-count", "128"]
    return extras


def make(options):
    kinds = read_kinds(options.nodes)
    if options.fulu != "0" and any(kind["execution"] == "eth-blood" for kind in kinds):
        raise Trouble("eth-blood needs Osaka at genesis on a private network. Use --fulu 0")
    net = Network(options.folder, options.port, find_programs(options, kinds), kinds, stall=options.stall, blobs=options.blobs, extras=read_extras(options, len(kinds)))
    if os.path.exists(net.folder):
        raise Trouble(f"{net.folder} is there already")
    settings = ["--validators", options.validators, "--slot-ms", str(options.slot_ms), "--preset", options.preset]
    for fork in FORKS:
        settings += [f"--{fork}", getattr(options, fork)]
    try:
        net.make(settings, options.lead)
        net.start()
    except BaseException:
        # If its folder was never made, nothing runs, and the reason is what counts.
        if os.path.isdir(net.folder):
            net.stop()
        raise
    return net


def verdict(bad):
    print("\nall is well" if not bad else "\nnot well:\n  " + "\n  ".join(bad))
    return 1 if bad else 0


def watch(net, first, count, away=None, crash=None, back_options=None):
    watch = Watch(net)
    if watch.slot() >= first * watch.per_epoch:
        raise Trouble("the programs took longer to start than the time until the chain's start: use a larger --lead")
    apart = set()
    begin = max(watch.slot(), 1)
    if crash:
        watch.crashes = set(range(crash[0] * watch.per_epoch, (crash[1] + 1) * watch.per_epoch, 2))
        # What it can't do meanwhile isn't counted, but that it does nothing twice is.
        apart = set(range(crash[0], crash[1] + 2))
    if away:
        node, (gone, back) = net.nodes[1], away
        watch.looks(begin, gone * watch.per_epoch - 1)
        print(f"slot {watch.slot() + 1}: node 2 is stopped")
        node.stop_all()
        watch.away[1] = True
        watch.looks(gone * watch.per_epoch, (back + 1) * watch.per_epoch - 1)
        count_away(watch, gone, back)
        watch.wait_until((back + 1) * watch.per_epoch)
        came = watch.slot()
        if back_options is not None:
            net.extras["2"] = back_options.split()
        node.start_all()
        del watch.away[1]
        begin = watch.slot()
        # It may need the rest of that epoch, and its validators the next one to be asked for again.
        apart = set(range(gone, back + 2))
        for slot in range(begin, begin + 2 * watch.per_epoch):
            watch.look(slot)
            if len(watch.heads[slot]) == 2 and len(set(watch.heads[slot].values())) == 1:
                print(f"slot {slot}: node 2 has the same head again, {slot - came} slots after its start")
                break
        else:
            print("node 2 didn't come to the same head within two epochs")
        begin = watch.slot()
    last = first + count - 1
    # The last votes can still be in a block of the next epoch.
    end = (last + 2) * watch.per_epoch - 1
    watch.looks(begin, end)
    return verdict(watch.report(first, last, end, apart))


def count_away(watch, gone, back):
    """What the other node did alone."""
    here = watch.net.nodes[0]
    blocks = watch.chain(here, gone * watch.per_epoch, (back + 1) * watch.per_epoch - 1)
    due = sum(watch.owner(validator) == 0 for epoch in range(gone, back + 1) for validator in watch.duties.get(epoch, {}).values())
    end = (back + 1) * watch.per_epoch - 1
    final = watch.final[end].get(0, (0, ""))[0]
    print(f"epochs {gone} to {back}: node 1 alone made {len(blocks)} blocks for its {due} turns, and epoch {final} was final at the end")


def status(net):
    for node in net.nodes:
        parts = ", ".join(f"{part} {'runs' if node.is_up(part) else 'is stopped'}" for part in node.PARTS)
        print(f"node {node.number}: {parts}; Beacon API on port {node.api}, JSON-RPC on port {node.rpc}, Engine API on port {node.engine}")
        if node.is_up("beacon"):
            state = node.beacon("/eth/v1/node/syncing")["data"]
            points = node.beacon("/eth/v1/beacon/states/head/finality_checkpoints")["data"]
            peers = node.beacon("/eth/v1/node/peer_count")["data"]["connected"]
            print(f"  head at slot {state['head_slot']}, {state['sync_distance']} behind; epoch {points['finalized']['epoch']} is final; {peers} peers")


def main():
    options = read_line()
    sys.stdout.reconfigure(line_buffering=True)
    if options.command == "run":
        away, crash = ((tuple(int(epoch) for epoch in part.split("-")) if part else None) for part in (options.away, options.crash))
        if away and not 2 <= away[0] <= away[1] < options.epochs - 2:
            raise Trouble("--away has to begin with epoch 2 or later, and end three epochs before the last one of --epochs")
        if crash and (away or not 1 <= crash[0] <= crash[1] < options.epochs - 1):
            raise Trouble("--crash has to end two epochs before the last one of --epochs, and doesn't go with --away")
        if options.back_options is not None and not away:
            raise Trouble("--back-options needs --away")
        net = make(options)
        try:
            return watch(net, 1, options.epochs, away, crash, options.back_options)
        finally:
            net.stop()
    if options.command == "start" and not os.path.exists(options.folder):
        net = make(options)
        print(f"it runs. Its settings and logs are in {net.folder}")
        return 0
    net = Network.load(options.folder)
    if options.command == "start":
        net.start()
    elif options.command == "check":
        return watch(net, Watch(net).slot() // Watch(net).per_epoch + 1, options.epochs)
    elif options.command == "status":
        status(net)
    elif options.command == "stop":
        net.stop()
    else:
        if options.node not in range(1, len(net.nodes) + 1):
            raise Trouble("which node: 1 or 2?")
        node = net.nodes[options.node - 1]
        node.stop_all() if options.command == "pause" else node.start_all()
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except Trouble as error:
        sys.exit(f"private_net: {error}")
