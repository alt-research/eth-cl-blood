"""Run with python3 -m unittest discover -s tools/private_net."""

import contextlib
import io
import subprocess
import sys
import unittest
from types import SimpleNamespace

from check import Watch
from network import Node, Trouble, born
from private_net import make


class ProcessTests(unittest.TestCase):
    def test_child_and_saved_identity(self):
        net = SimpleNamespace(port=21000, folder=".", processes=[], running={})
        node = Node(net, 1, {})
        with subprocess.Popen([sys.executable, "-c", "import time; time.sleep(30)"]) as child:
            try:
                birth = born(child.pid)
                self.assertIsNotNone(birth)
                net.running["1 beacon"] = [child.pid, birth]
                self.assertTrue(node.is_up("beacon"))
                net.running["1 beacon"] = [child.pid, "another start"]
                self.assertFalse(node.is_up("beacon"))
                net.running["1 beacon"] = [child.pid, None]
                net.processes.append(child)
                self.assertTrue(node.is_up("beacon"))
            finally:
                child.terminate()
                child.wait()
            self.assertFalse(node.is_up("beacon"))

    def test_unsupported_genesis_is_rejected_before_start(self):
        with self.assertRaisesRegex(Trouble, "--fulu 0"):
            make(SimpleNamespace(nodes="blood/blood/eth-blood", fulu="1"))


class ProgressTests(unittest.TestCase):
    def setUp(self):
        self.watch = Watch.__new__(Watch)
        self.watch.net = SimpleNamespace(nodes=[SimpleNamespace(number=i) for i in (1, 2)])
        self.watch.per_epoch = 8
        self.watch.away = {}
        self.watch.heads = {slot: {i: (slot, str(slot)) for i in range(2)} for slot in range(8, 16)}
        self.watch.heights = {slot: {i: slot for i in range(2)} for slot in range(8, 16)}
        self.watch.final = {slot: {i: (0, "root") for i in range(2)} for slot in range(8, 16)}

    def report(self):
        bad = []
        with contextlib.redirect_stdout(io.StringIO()) as log:
            self.watch.report_heads([1], bad)
        return bad, log.getvalue()

    def test_complete(self):
        self.assertEqual(self.report()[0], [])

    def test_same_stalled_head(self):
        for slot in self.watch.heads:
            self.watch.heads[slot] = {0: (0, "root"), 1: (0, "root")}
        bad, _ = self.report()
        self.assertEqual(sum("stalled" in error for error in bad), 2)

    def test_execution_stall(self):
        for heights in self.watch.heights.values():
            heights[1] = 0
        bad, _ = self.report()
        self.assertTrue(any("node 2" in error and "stalled" in error for error in bad))

    def test_missing_node_and_missing_slot(self):
        del self.watch.heads[10][0]
        del self.watch.heads[11]
        bad, log = self.report()
        self.assertIn("6 of 6 complete looks, 2 missing", log)
        self.assertTrue(any("6 of 8 scheduled slots" in error for error in bad))
