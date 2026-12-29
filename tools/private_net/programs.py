"""How each program of a node is started. A new program needs one function here.

Each function gets the network, the node and the programs' files, and gives back a command line.
Everything listens on 127.0.0.1 only, and nothing looks for other machines.
"""

import json
import os

HOST = "127.0.0.1"
FEE_RECIPIENT = "0x70997970c51812dc3a010c7d01b50e0d17dc79c8"
# The secret key of `stall` as a builder.
STALL_SECRET = "6000"


# ── Execution clients: `node.rpc` for questions, `node.engine` for the consensus client ──


def eth_rattle(net, node, files):
    # It speaks to other execution clients only if it is told to listen for them.
    return [files["eth-rattle"], "--genesis", net.file("genesis.json"), "--data", node.folder("execution"),
            "--jwt", node.jwt, "--engine", f"{HOST}:{node.engine}", "--rpc", f"{HOST}:{node.rpc}"]


def eth_blood(net, node, files):
    return [files["eth-blood"], "--genesis", net.file("genesis.json"), "--folder", node.folder("execution"),
            "--jwt-secret", node.jwt, "--port", str(node.rpc), "--engine-port", str(node.engine), "--discovery", "off"]


# ── Beacon nodes: the Beacon API is on `node.api`. `friends` are the other nodes' records ──


def rattle_beacon(net, node, files, friends):
    program = files["rattle-beacon"]
    setup = files.get("trusted-setup") or os.path.join(os.path.dirname(program), "trusted_setup_4096.json")
    line = [program, "node", "--network", net.folder, "--start", "genesis", "--data-dir", node.folder("beacon"),
            "--trusted-setup", setup, "--threads", "4",
            "--gossipsub-port", str(node.tcp), "--discovery.port", str(node.udp), "--quic-port", str(node.quic),
            "--listen-address", HOST, "--discovery.advertise-ip", HOST, "--disable-upnp",
            "--http-address", HOST, "--api-port", str(node.api),
            "--execution-endpoint", f"http://{HOST}:{node.proxy if net.stall else node.engine}", "--execution-jwt-secret", node.jwt]
    if net.stall:
        line += ["--builder", f"http://{HOST}:{node.shop}", "--allow-private-builder-urls"]
    line += net.extras.get(str(node.number), [])
    return line + (["--bootnodes", ",".join(friends)] if friends else [])


def blood_beacon(net, node, files, friends):
    # The first state is in the network's folder, and the numbers for blobs are in the program.
    line = [files["blood-beacon"], "node", "--network", net.folder, "--data-dir", node.folder("beacon"),
            "--gossipsub-port", str(node.tcp), "--discovery.port", str(node.udp), "--quic-port", str(node.quic),
            "--listen-address", HOST, "--discovery.advertise-ip", HOST,
            "--http-address", HOST, "--api-port", str(node.api), "--metrics-port", str(node.metrics),
            "--execution-endpoint", f"http://{HOST}:{node.proxy if net.stall else node.engine}", "--execution-jwt-secret", node.jwt]
    if net.stall:
        line += ["--builder", f"http://{HOST}:{node.shop}", "--allow-private-builder-urls", "true"]
    line += net.extras.get(str(node.number), [])
    return line + (["--bootnodes", ",".join(friends)] if friends else [])


# ── The stand-in for a relay and a builder, which hears from the execution client's calls what to build ──


def stall(net, node, files):
    tricks, _, deeds = net.stall.partition("/")
    with open(node.file("builders.json"), "w") as file:
        json.dump({"builders": [{"url": f"http://{HOST}:{node.shop}", "max_execution_payment": 0}]}, file)
    return [files["stall"], net.folder, "--beacon", f"http://{HOST}:{node.api}", "--engine", f"http://{HOST}:{node.engine}", "--rpc", f"http://{HOST}:{node.rpc}",
            "--jwt", node.jwt, "--port", str(node.shop), "--engine-port", str(node.proxy), "--tricks", tricks, "--deeds", deeds or "honest"]


# ── Who sends transactions with blobs, to all execution clients ──


def blobs(net, files):
    counts, _, at_once = net.blobs.partition("/")
    return [files["stall"], "blobs", net.folder, "--rpc", ",".join(f"http://{HOST}:{node.rpc}" for node in net.nodes),
            "--blobs", counts, "--at-once", at_once or "1"]


# ── Validator clients ──


def rattle_validator(net, node, files):
    return [files["rattle-validator"], "run", "--beacon-nodes", f"http://{HOST}:{node.api}", "--data-dir", node.folder("validator"),
            "--validators-dir", node.file("keys"), "--secrets-dir", node.file("secrets"),
            "--suggested-fee-recipient", FEE_RECIPIENT, "--init-slashing-protection", "--graffiti", f"node {node.number}"] + (["--builder-proposals"] if net.stall else [])


def blood_validator(net, node, files):
    return [files["blood-validator"], "run", "--nodes", f"http://{HOST}:{node.api}", "--data", node.folder("validator"),
            "--keys", node.file("keys"), "--passwords", node.file("secrets"),
            "--fee-recipient", FEE_RECIPIENT, "--init-slashing-protection", "--graffiti", f"node {node.number}"] + (
                ["--builder-proposals", "--builders", node.file("builders.json")] if net.stall else [])


# From Izar on, validators want to know which leaves of their keys are used, before their first start.
# Both files say that nothing is signed. The second one needs the first.


def rattle_import(net, node, files, path):
    return [files["rattle-validator"], "import", "--data-dir", node.folder("validator"), path]


def blood_import(net, node, files, path):
    return [files["blood-validator"], "import", path, "--nodes", f"http://{HOST}:{node.api}", "--data", node.folder("validator")]


EXECUTION = {"eth-rattle": eth_rattle, "eth-blood": eth_blood}
BEACON = {"rattle": rattle_beacon, "blood": blood_beacon}
VALIDATOR = {"rattle": rattle_validator, "blood": blood_validator}
IMPORT = {"rattle": rattle_import, "blood": blood_import}
