"""The network's folder, its nodes, and their processes."""

import json
import os
import secrets
import signal
import socket
import subprocess
import sys
import time
import urllib.error
import urllib.request

import programs

HOST = programs.HOST


class Trouble(Exception):
    """Why the network can't go on, as a sentence."""


def ask(url, body=None, timeout=5):
    """The JSON of an answer, or None for a 404."""
    data = None if body is None else json.dumps(body).encode()
    request = urllib.request.Request(url, data, {"Content-Type": "application/json", "Accept": "application/json"})
    try:
        with urllib.request.urlopen(request, timeout=timeout) as answer:
            return json.load(answer)
    except urllib.error.HTTPError as error:
        if error.code == 404:
            return None
        raise Trouble(f"{url}: {error.code} {error.read(300).decode(errors='replace')}") from None
    except (OSError, ValueError) as error:
        raise Trouble(f"{url}: {error}") from None


def fetch(url, kind, timeout=30):
    """The bytes of an answer, or None for a 404."""
    try:
        with urllib.request.urlopen(urllib.request.Request(url, headers={"Accept": kind}), timeout=timeout) as answer:
            return answer.read()
    except urllib.error.HTTPError as error:
        if error.code == 404:
            return None
        raise Trouble(f"{url}: {error.code} {error.read(300).decode(errors='replace')}") from None
    except OSError as error:
        raise Trouble(f"{url}: {error}") from None


def wait_for(what, seconds, test, each=0.2):
    """Tries `test` until it gives something, and says what was missing if it never does."""
    end = time.time() + seconds
    while True:
        try:
            found = test()
            why = ""
        except Trouble as error:
            found, why = None, f" ({error})"
        if found:
            return found
        if time.time() > end:
            raise Trouble(f"{what} took longer than {seconds} seconds{why}")
        time.sleep(each)


def born(pid):
    """When a process began, so that another one with its number isn't mistaken for it."""
    try:
        if sys.platform == "darwin":
            result = subprocess.run(["/bin/ps", "-p", str(pid), "-o", "stat=,lstart="],
                                    env=dict(os.environ, LC_ALL="C"), capture_output=True, text=True)
            fields = result.stdout.strip().split(None, 1)
            if result.returncode or len(fields) != 2 or fields[0].startswith("Z"):
                return None
            return fields[1]
        with open(f"/proc/{pid}/stat") as file:
            fields = file.read().rsplit(")", 1)[1].split()
        return None if fields[0] == "Z" else int(fields[19])
    except OSError:
        return None


class Node:
    PARTS = ("execution", "stall", "beacon", "validator", "blobs")

    def __init__(self, net, number, kinds):
        self.net, self.number, self.kinds = net, number, kinds
        first = net.port + 10 * (number - 1)
        self.rpc, self.engine, self.api, self.tcp, self.udp, self.quic = range(first, first + 6)
        # The stand-in for builders, and where it stands between the beacon node and its execution client.
        self.shop, self.proxy = first + 6, first + 7
        self.metrics = first + 8
        self.home = os.path.join(net.folder, f"node{number}")
        self.jwt = self.file("jwt.hex")

    def file(self, name):
        return os.path.join(self.home, name)

    def folder(self, name):
        path = os.path.join(self.home, "data", name)
        os.makedirs(path, exist_ok=True)
        return path

    # ── What it says ──

    def beacon(self, path, body=None, timeout=5):
        answer = ask(f"http://{HOST}:{self.api}{path}", body, timeout)
        return answer

    def bytes(self, path, kind="application/octet-stream", port=None):
        return fetch(f"http://{HOST}:{port or self.api}{path}", kind)

    def execution(self, method, *params):
        answer = ask(f"http://{HOST}:{self.rpc}", {"jsonrpc": "2.0", "id": 1, "method": method, "params": params})
        if not answer or "error" in answer:
            raise Trouble(f"node {self.number}: {method}: {(answer or {}).get('error')}")
        return answer

    def record(self):
        """The record by which other nodes find this one."""
        answer = self.beacon("/eth/v1/node/identity")
        return answer and answer["data"]["enr"]

    # ── Its processes ──

    def start(self, part, line):
        log = open(self.file(f"{part}.log"), "ab")
        log.write(f"\n=== {time.strftime('%H:%M:%S', time.gmtime())} {' '.join(line)}\n".encode())
        log.flush()
        process = subprocess.Popen(line, stdin=subprocess.DEVNULL, stdout=log, stderr=log, start_new_session=True, cwd=self.home)
        self.net.running[f"{self.number} {part}"] = [process.pid, born(process.pid)]
        self.net.processes.append(process)
        self.net.save()

    def is_up(self, part):
        pid, birth = self.net.running.get(f"{self.number} {part}", (0, 0))
        for process in reversed(self.net.processes):
            if process.pid == pid:
                return process.poll() is None
        return bool(pid) and birth is not None and born(pid) == birth

    def dead(self):
        """The parts that should run and don't."""
        return [part for part in self.PARTS if f"{self.number} {part}" in self.net.running and not self.is_up(part)]

    def stop(self, part):
        if self.is_up(part):
            pid = self.net.running[f"{self.number} {part}"][0]
            os.kill(pid, signal.SIGTERM)
            end = time.time() + 15
            while self.is_up(part) and time.time() < end:
                time.sleep(0.05)
            if self.is_up(part):
                print(f"node {self.number}: the {part} program didn't stop in 15 seconds, so it was killed")
                os.kill(pid, signal.SIGKILL)
        self.net.running.pop(f"{self.number} {part}", None)
        self.net.save()

    def kill(self, part):
        """As if the machine had lost its power, except that its disk goes on."""
        if self.is_up(part):
            pid = self.net.running[f"{self.number} {part}"][0]
            os.kill(pid, signal.SIGKILL)
            # Its files stay open and locked until the last of its threads is gone.
            for process in self.net.processes:
                if process.pid == pid:
                    process.wait()
            while self.is_up(part):
                time.sleep(0.01)

    def start_execution(self):
        self.start("execution", programs.EXECUTION[self.kinds["execution"]](self.net, self, self.net.files))

    def start_stall(self):
        if self.net.stall:
            self.start("stall", programs.stall(self.net, self, self.net.files))

    def start_blobs(self):
        # One for the whole network, which sends to all execution clients.
        if self.net.blobs and self.number == 1:
            self.start("blobs", programs.blobs(self.net, self.net.files))

    def start_beacon(self):
        friends = []
        for other in self.net.nodes:
            if other is not self and other.is_up("beacon"):
                friends.append(wait_for(f"node {other.number}'s record", 30, other.record))
        self.start("beacon", programs.BEACON[self.kinds["beacon"]](self.net, self, self.net.files, friends))

    def start_validator(self):
        # A number that is lower than the one in the folder changes nothing, so this can be done each time.
        for path in (self.file("signed.json"), self.file("leaves.json")):
            if os.path.exists(path):
                line = programs.IMPORT[self.kinds["validator"]](self.net, self, self.net.files, path)
                done = subprocess.run(line, capture_output=True, text=True, stdin=subprocess.DEVNULL, timeout=60)
                if done.returncode != 0:
                    raise Trouble(f"node {self.number}: {(done.stderr or done.stdout).strip()}")
        self.start("validator", programs.VALIDATOR[self.kinds["validator"]](self.net, self, self.net.files))

    def wait(self, what, seconds, test):
        """Waits as long as all programs of the node run."""

        def look():
            dead = self.dead()
            if dead:
                raise SystemExit(f"node {self.number}: the {dead[0]} program has ended:\n{self.last_lines(dead[0])}")
            return test()

        return wait_for(f"node {self.number}: {what}", seconds, look)

    def start_all(self):
        self.start_execution()
        self.wait("the execution client", 30, lambda: self.execution("eth_blockNumber"))
        self.start_stall()
        self.start_beacon()
        self.wait("the beacon node", 30, self.record)
        self.start_validator()
        self.start_blobs()

    def stop_all(self):
        for part in reversed(self.PARTS):
            self.stop(part)

    def last_lines(self, part, count=15):
        try:
            with open(self.file(f"{part}.log"), errors="replace") as file:
                return "".join(line[:400].rstrip("\n") + "\n" for line in file.readlines()[-count:])
        except OSError:
            return ""


class Network:
    """What `net.json` in the folder keeps between two commands."""

    def __init__(self, folder, port, files, kinds, running=None, stall=None, blobs=None, extras=None):
        self.folder, self.port, self.files = os.path.abspath(folder), port, files
        self.kinds, self.running, self.processes = kinds, running or {}, []
        # What the stand-in for builders does in one slot after another, as "TRICKS" or "TRICKS/DEEDS", if there is one.
        self.stall = stall
        # How many blobs one transaction after another has, as "COUNTS" or "COUNTS/AT-ONCE", if any are sent.
        self.blobs = blobs
        # More options for the beacon nodes, by the nodes' numbers.
        self.extras = extras or {}
        self.nodes = [Node(self, i + 1, kind) for i, kind in enumerate(kinds)]

    def file(self, name):
        return os.path.join(self.folder, name)

    def save(self):
        with open(self.file("net.json.new"), "w") as file:
            kept = {"port": self.port, "files": self.files, "kinds": self.kinds, "stall": self.stall, "blobs": self.blobs, "extras": self.extras, "running": self.running}
            json.dump(kept, file, indent=1)
        os.replace(self.file("net.json.new"), self.file("net.json"))

    @staticmethod
    def load(folder):
        try:
            with open(os.path.join(folder, "net.json")) as file:
                kept = json.load(file)
        except OSError:
            raise Trouble(f"there is no network in {folder}") from None
        return Network(folder, kept["port"], kept["files"], kept["kinds"], kept["running"], kept.get("stall"), kept.get("blobs"), kept.get("extras"))

    def check_ports(self):
        for node in self.nodes:
            for port, kind in [(node.rpc, socket.SOCK_STREAM), (node.engine, socket.SOCK_STREAM), (node.api, socket.SOCK_STREAM),
                               (node.shop, socket.SOCK_STREAM), (node.proxy, socket.SOCK_STREAM), (node.metrics, socket.SOCK_STREAM),
                               (node.tcp, socket.SOCK_STREAM), (node.udp, socket.SOCK_DGRAM), (node.quic, socket.SOCK_DGRAM)]:
                with socket.socket(socket.AF_INET, kind) as probe:
                    if kind == socket.SOCK_STREAM:
                        probe.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
                    try:
                        probe.bind((HOST, port))
                    except OSError:
                        raise Trouble(f"port {port} is in use: choose others with --port") from None

    def genesis(self, *line):
        done = subprocess.run([self.files["genesis"], *line], capture_output=True, text=True, stdin=subprocess.DEVNULL)
        if done.returncode != 0:
            raise Trouble((done.stderr or done.stdout).strip())
        print(done.stdout, end="")

    def make(self, options, seconds):
        """Makes the folder, with a chain that starts in some seconds, and starts the execution clients:
        the first state names their first block."""
        self.check_ports()
        self.genesis("network", self.folder, "--start", str(int(time.time()) + seconds), *options)
        self.save()
        for node in self.nodes:
            os.makedirs(node.home, exist_ok=True)
            with open(node.jwt, "w") as file:
                file.write(secrets.token_hex(32))
            node.start_execution()
        firsts = [node.wait("the execution client", 30, lambda node=node: node.execution("eth_getBlockByNumber", "0x0", False)) for node in self.nodes]
        hashes = {answer["result"]["hash"] for answer in firsts}
        if len(hashes) != 1:
            raise Trouble(f"the execution clients make different first blocks from genesis.json: {', '.join(sorted(hashes))}")
        with open(self.file("first_block.json"), "w") as file:
            json.dump(firsts[0], file)
        self.genesis("state", self.folder, self.file("first_block.json"), *([programs.STALL_SECRET] if self.stall else []))

    def start(self):
        """Starts what isn't running: first all beacon nodes, then their validators."""
        for node in self.nodes:
            if not node.is_up("execution"):
                node.start_execution()
                node.wait("the execution client", 30, lambda node=node: node.execution("eth_blockNumber"))
            if self.stall and not node.is_up("stall"):
                node.start_stall()
            if not node.is_up("beacon"):
                node.start_beacon()
                node.wait("the beacon node", 30, node.record)
        for node in self.nodes:
            if not node.is_up("validator"):
                node.start_validator()
        if self.blobs and not self.nodes[0].is_up("blobs"):
            self.nodes[0].start_blobs()

    def stop(self):
        for node in self.nodes:
            node.stop_all()
