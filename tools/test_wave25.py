# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright 2027 the NXAevora contributors
"""Run with python3 -m unittest tools.test_wave25."""
import unittest

from tools.wave25 import completion_order, fanouts, observed_returns, parse, replay, validate_span


TRACE = """w25-summary: v=1 mode=2 started=1 closed=1 lost=0 unknown=0
w25-span: f=128 id=90 life=7 start=11 end=15 from=2 to=1 core=0 last_core=0 epoch=1 calls=1 hit=0 conflict=0 probes=1 nested=0 bad=0 phase=1
w25-cost: family=0 n=1 samples=0 ns=0 native=0 stripe=0 obj=0 lookup=0 append=0 release=0 rest=0
w25-seq: at=0 data=00000401
w25-end: id=90 start=11 calls=1
w24: started=1 finished=1 overflow=0 incomplete=0
w25-edge: f=128 id=90 life=7 core=0 ns=11 edge=2 key=0 group=0 value=0
w25-edge: f=128 id=90 life=7 core=0 ns=15 edge=1 key=4 group=8 value=0
w24-cv: id=90 gen=8 group=7 key=4 signaler=92 signal=20 prior=0 release_prior=0 result=0 flags=2 core=24
w25-post: f=128 ns=4 kind=1 id=80 life=1
w24-post: f=128 ns=5
w25-drain: edges=2 posts=1
"""


class Wave25(unittest.TestCase):
    def test_roundtrip_and_loss(self):
        self.assertEqual(parse(TRACE.splitlines())[4][0][1], [1025])
        for old, new in [('v=1', 'v=2'), ('lost=0', 'lost=1'), ('at=0', 'at=1'),
                         ('epoch=1', 'epoch=0'), ('prior=0', 'prior=9'), ('bad=0', 'bad=1'),
                         ('w25-post:', 'missing:'), ('w24-post:', 'missing:'),
                         ('edges=2', 'edges=1'), ('w25-drain:', 'missing:'), ('w25-edge:', 'missing:'),
                         ('w25-end:', 'missing:'), ('ns=4', 'ns=7'), ('00000401', '000004'),
                         ('gen=8', 'gen=0'), ('finished=1', 'finished=2'),
                         ('w24: ', 'w24-cv: gen=8\nw24: ')]:
            with self.subTest(old=old), self.assertRaises(ValueError):
                parse(TRACE.replace(old, new).splitlines())

    def test_consecutive_dispatch(self):
        slot = 15 | 15 << 10
        other = 31 | 31 << 10 | 1 << 21
        result = replay([slot, slot | 1 << 20, other, slot | 1 << 21])
        self.assertEqual((result['direct_cold_probes'], result['two_way_cold_probes']), (3, 2))
        with self.assertRaises(ValueError):
            replay([slot, slot])
        with self.assertRaises(ValueError):
            replay([slot, slot | 1 << 21])
        with self.assertRaises(ValueError):
            replay([slot, other | 1 << 20])

    def test_sparse(self):
        v, _, costs = parse(TRACE.splitlines())[4][0]
        v.update(phase=0, first=11, last=15)
        costs[0].update(ns=4, samples=1, native=1, lookup=2, rest=1)
        validate_span((v, [], costs), 3)
        costs[0]['rest'] += 2
        with self.assertRaises(ValueError):
            validate_span((v, [], costs), 3)

    def test_two_waves(self):
        waits, edges = {}, []
        for group, stamp in enumerate((10, 100), 1):
            edges.append(dict(f=129, id=10, ns=stamp, edge=3, key=4, group=group, value=2))
            for worker in (20, 30):
                waits[group, worker] = dict(id=worker, group=group, flags=3, result=0, key=4,
                                             signaler=10, signal=stamp+1, eligible=stamp+3,
                                             resume=stamp+5, core=stamp+7)
                edges.append(dict(f=129, id=worker, ns=stamp+8, edge=2))
        self.assertEqual(list(fanouts(waits, edges))[0][1][1][30], (101, 107))
        del waits[2, 30]
        self.assertFalse(list(fanouts(waits, edges)))

    def test_returns(self):
        events = {1: dict(id=20, key=4, enqueue=5, signal=10, core=20),
                  2: dict(id=20, key=4, enqueue=50, signal=100, core=120)}
        edges = [dict(id=20, edge=2, life=1, core=0, value=0, ns=21),
                 dict(id=20, edge=1, life=1, core=0, ns=50, group=2, key=4)]
        wave = {20: (10, 20)}
        self.assertEqual(observed_returns(wave, events, edges), {20: (21, 50)})
        for key, wrong in [('life', 2), ('core', 2), ('group', 1), ('key', 8)]:
            self.assertFalse(observed_returns(wave, events, [edges[0], dict(edges[1], **{key: wrong})]))

    def test_join_requires_actual_completion(self):
        actors = {10, 20, 30}
        wake = {10: 1, 20: 3, 30: 2}
        done = {10: 20, 20: 40, 30: 35}
        self.assertEqual(completion_order(actors, wake, done, 45), (20, 30, 5))
        done[10] = 55
        self.assertEqual(completion_order(actors, wake, done, 55), (10, 20, 15))
        self.assertIsNone(completion_order(actors, wake, done, None))
        self.assertIsNone(completion_order(actors, wake, done, 50))
        done[20] = 55
        self.assertIsNone(completion_order(actors, wake, done, 60))
        del done[20]
        self.assertIsNone(completion_order(actors, wake, done, 60))
