# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright 2027 the NXAevora contributors
import unittest

from tools.wave26 import read


HEADER = "w26: version=1 scope=host clock=plat_ns bracket_ns=2 burst=2/512 joins=unknown"
WAIT = "w26-edge: f=128 at=128 ns=20 slot=0 role=0 id=7 life=1 core=0 seq=1 edge=1 key=a0 group=5 value=0 lr=ef"
SIGNAL = "w26-edge: f=128 at=128 ns=40 slot=1 role=3 id=9 life=2 core=1 seq=1 edge=3 key=a0 group=6 value=1 lr=ad"
RETURN = "w26-edge: f=128 at=130 ns=80 slot=0 role=0 id=7 life=1 core=0 seq=2 edge=2 key=a0 group=5 value=0 lr=ef"
POST = "w26-edge: f=130 at=130 ns=99 slot=0 role=0 id=7 life=1 core=0 seq=3 edge=4 key=0 group=0 value=1 lr=ff"
CV = "w24-cv: id=7 gen=5 f=128 key=a0 group=6 signaler=9 result=0 enqueue=20 signal=42 core=70 end_f=129"
DRAIN = ("w26-drain: edges=4 posts=1 bracket_ns=2 id_bad=0 clock=0 order=0 ambiguous=0 gap=0 "
         "overflow=0 incomplete=0 verified=0")
LINES = [HEADER, WAIT, CV, RETURN, POST, SIGNAL, DRAIN]


class HostReport(unittest.TestCase):
    def test_cross_owner_drain_order(self):
        out = read(LINES, [0xad])
        self.assertEqual(out["sites"], {(3, 3, 0xad): 1})
        self.assertEqual(out["linked_cv"], 1)
        self.assertEqual(out["joins"], "unknown")
        self.assertEqual(out["retirement"], "unknown")

    def test_cross_report(self):
        first = DRAIN.replace("edges=4 posts=1", "edges=1 posts=0")
        second = DRAIN.replace("edges=4", "edges=3")
        self.assertEqual(read([HEADER, WAIT, first, CV, RETURN, POST, SIGNAL, second])["linked_cv"], 1)

    def test_unresolved(self):
        self.assertEqual(read([x for x in LINES if x != CV])["unresolved"], 1)
        self.assertEqual(read([x.replace("ns=40", "ns=24") for x in LINES])["ambiguous"], 1)
        lost = read([x.replace("overflow=0", "overflow=2") for x in LINES])
        self.assertEqual(lost["rejected"]["overflow"], 2)
        self.assertEqual(lost["linked_cv"], 0)

    def test_invalid(self):
        for old, new in (("core=70", "core=85"), ("seq=2", "seq=4"), ("life=1", "life=0"), ("posts=1", "posts=0"),
                         ("ns=80", "ns=20"), ("signaler=9", "signaler=8"), ("verified=0", "verified=1"),
                         ("seq=3", "seq=3 seq=3"), ("life=2", "life=0"), ("group=5 value=0 lr=ef", "group=0 value=0 lr=ef")):
            with self.subTest(old=old), self.assertRaises(ValueError):
                read([x.replace(old, new) for x in LINES])
        with self.assertRaises(ValueError):
            read(LINES[:-1])
