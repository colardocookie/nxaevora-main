#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright 2027 the NXAevora contributors
"""Validate one P2 report and replay bounded dispatch sequences, offline.

python3 tools/wave25.py game-err.txt.gz [--first 8400]
Use separate bridge-only and CV-only controls for drift. A worker returning
to its idle CV is not evidence of when it completed a guest-side barrier.
"""
import argparse
from collections import Counter, defaultdict
import gzip
import re


def require(condition, reason):
    if not condition:
        raise ValueError(reason)


def replay(words):
    """Independent cold starts per interval. No time saving inferred from misses."""
    direct, ways = {}, defaultdict(list)
    totals = Counter()
    for word in words:
        slot, home = word & 1023, (word >> 10) & 1023
        hit, conflict = (word >> 20) & 1, (word >> 21) & 1
        family, mixed = (word >> 22) & 7, word >> 25
        require(mixed < 16 and family < 7 and not (hit and conflict), 'invalid dispatch')
        probes = 1 + ((slot - home) & 1023)
        totals['hit'] += hit
        totals['conflict'] += conflict
        totals['probes'] += 0 if hit else probes
        totals[family] += 1
        # Multiplicative hash has inverse 1 mod 16, preserving entry bits 2..5.
        ix = home & 15
        if ix in direct:
            require(hit == (direct[ix] == slot) and conflict == (not hit), 'broken consecutive TLS sequence')
        if direct.get(ix) != slot:
            totals['direct_cold_probes'] += probes
        direct[ix] = slot
        pair = ways[mixed]
        if slot in pair:
            pair.remove(slot)
        else:
            totals['two_way_cold_probes'] += probes
        ways[mixed] = [slot] + pair[:1]
    return totals


def validate_span(span, mode):
    v, words, costs = span
    require(v['start'] <= v['end'] and v['id'] and not v['bad'], 'lost or invalid worker interval')
    require(v['calls'] <= 4096 and (not v['calls'] or v['epoch']), 'missing registration epoch')
    require(sum(c['n'] for c in costs.values()) == v['calls'], 'family count mismatch')
    require(v['phase'] < 32 and v['hit'] + v['conflict'] <= v['calls'], 'invalid counters')
    samples = sum(c['samples'] for c in costs.values())
    expected = len(range(v['phase'], v['calls'], 32)) if mode == 3 else 0
    require(samples == expected, 'wrong sampling denominator')
    if samples:
        require(v['start'] <= v['first'] <= v['last'] <= v['end'], 'sample out of interval')
    for c in costs.values():
        parts = ('native', 'stripe', 'obj', 'lookup', 'append', 'release', 'rest')
        require(c['samples'] <= c['n'] and sum(c[k] for k in parts) == c['ns'], 'overlapping costs')
    require(len(words) == (v['calls'] if mode == 2 else 0), 'truncated sequence')
    if mode == 2 and not v['nested']:
        stats = replay(words)
        for key in ('hit', 'conflict', 'probes'):
            require(stats[key] == v[key], 'dispatch aggregate mismatch')
        for family, c in costs.items():
            require(stats[family] == c['n'], 'family mismatch')


def parse(lines):
    posts, anchors, events, edges, spans = {}, {}, {}, [], []
    mode = active = summary = cv = None
    drain = None
    for line in lines:
        m = re.search(r'\b(w25-(?:summary|span|seq|cost|end|edge|post|drain)|w24(?:-cv|-post)?): (.*)', line)
        if not m:
            continue
        kind, payload = m.groups()
        if kind == 'w25-seq':
            chunk = re.fullmatch(r'at=(\d+) data=((?:[0-9a-f]{8}){1,64})', payload)
            require(active and chunk and int(chunk[1]) == len(active[1]), 'sequence gap')
            active[1].extend(int(x, 16) for x in re.findall(r'.{8}', chunk[2]))
            require(len(active[1]) <= 4096, 'oversize sequence')
            continue
        r = {k: int(x, 16 if k in ('key', 'mutex', 'result') else 10)
             for k, x in re.findall(r'(\w+)=([0-9a-fA-F]+)', payload)}
        if kind == 'w25-drain':
            require(drain == (len(edges)-r['edges'], len(posts)-r['posts']), 'missing edge or post')
            drain = None
        elif kind == 'w25-summary':
            require(drain is None, 'missing drain')
            drain = (len(edges), len(posts))
            require(r['v'] == 1 and r['mode'] in (1, 2, 3) and not r['lost'], 'version or lost blocks')
            require(mode in (None, r['mode']) and not active, 'mixed capture')
            mode, summary = r['mode'], r
        elif kind == 'w25-span':
            require(not active and mode in (2, 3), 'interrupted span')
            active = (r, [], {})
        elif kind == 'w25-cost':
            require(active and r['family'] < 7 and r['family'] not in active[2], 'duplicate family')
            active[2][r['family']] = r
        elif kind == 'w25-end':
            require(active and all(active[0][k] == r[k] for k in ('id', 'start', 'calls')), 'bad footer')
            validate_span(active, mode)
            spans.append(active)
            active = None
        elif kind == 'w25-edge':
            require(r['id'] and r['edge'] in (1, 2, 3) and r['ns'], 'invalid actor edge')
            edges.append(r)
        elif kind in ('w25-post', 'w24-post'):
            target = posts if kind == 'w25-post' else anchors
            require(r['f'] not in target, 'duplicate post')
            target[r['f']] = r
        elif kind == 'w24-cv':
            require(r['gen'] and r['gen'] not in events, 'reused generation')
            events[r['gen']] = r
        else:
            require(not r['overflow'] and not r['incomplete'], 'CV loss')
            cv = r
    require(drain is None, 'truncated drain')
    require(summary and not active and summary['started'] == summary['closed'] == len(spans), 'unclosed capture')
    require(cv and events and cv['started'] == cv['finished'] == len(events), 'incomplete CV')
    require(posts and posts.keys() == anchors.keys() and edges, 'missing markers')
    prev = 0
    for f in sorted(posts):
        r = posts[f]
        require(prev < r['ns'] <= anchors[f]['ns'] and r['kind'] in range(1, 5), 'clock or kind')
        prev = r['ns']
    for e in events.values():
        for ref, actor, time in [('prior', 'signaler', 'signal'), ('release_prior', 'releaser', 'eligible')]:
            p = events.get(e[ref])
            require(not e[ref] or (p and p['id'] == e[actor] and p['core'] <= e[time]), 'stale lineage')
    require(all(e['f'] in posts for e in edges), 'missing edge boundary')
    return summary, posts, events, edges, spans


def completion_order(actors, activation, done, join):
    """Only for independently established completion sites and join edges.
    A no-wait join still needs a timestamp at the actual guest join site.
    Never substitute the last CV signal for that timestamp.
    """
    if (not join or len(actors) < 2 or set(activation) != actors or set(done) != actors or
            any(not 0 < activation[i] <= done[i] <= join for i in actors)):
        return None
    order = sorted(actors, key=done.get, reverse=True)
    a, b = order[:2]
    if done[a] == done[b]:
        return None
    return a, b, done[a] - done[b]


def fanouts(events, edges):
    """Find both observed worker fanouts from matched selection groups.
    A wait can start in the previous post. Keep actual activation timestamps
    separate from the signal timestamp and leave any missing worker unknown.
    """
    workers = {e['id'] for e in edges}
    waits = defaultdict(list)
    for w in events.values():
        if w['id'] in workers and w['group'] and not w['result'] and not w['flags'] & 16:
            waits[w['group']].append(w)
    groups = defaultdict(lambda: defaultdict(list))
    for e in sorted(edges, key=lambda x: x['ns']):
        if e['edge'] != 3:
            continue
        for w in waits[e['group']]:
            if w['id'] == e['id']:
                continue
            require(w['key'] == e['key'] and w['signaler'] == e['id'] and
                    e['ns'] <= w['signal'] <= w['eligible'] <= w['resume'] <= w['core'],
                    'invalid fanout edge')
            groups[e['f'], e['id']][w['id']].append((w['signal'], w['core']))
    for key, children in groups.items():
        if len(children) == 2 and all(len(v) == 2 for v in children.values()):
            one, two = ({i: pair[j] for i, pair in children.items()} for j in range(2))
            if max(v[0] for v in one.values()) < min(v[0] for v in two.values()):
                yield key, (one, two)


def observed_returns(wave, events, edges):
    """Match return to the same work CV by generation, including requeues.
    Report the ordering at the idle queue only. Code between the completion
    site and this queue can reverse that ordering.
    """
    observed = {}
    for actor, (signal, core) in wave.items():
        source = [w for w in events.values() if w['id'] == actor and
                  w['signal'] == signal and w['core'] == core]
        if len(source) != 1:
            continue
        wake = source[0]
        candidates = [e for e in edges if e['id'] == actor and e['edge'] == 1 and
                      e['key'] == wake['key'] and e['ns'] >= core]
        if not candidates:
            continue
        end = min(candidates, key=lambda e: e['ns'])
        wait = events.get(end['group'])
        if not wait or (wait['id'], wait['key'], wait['enqueue']) != (actor, end['key'], end['ns']):
            continue
        returns = [e for e in edges if e['id'] == actor and e['edge'] == 2 and
                   core <= e['ns'] <= end['ns']]
        if not returns:
            continue
        start = min(returns, key=lambda e: e['ns'])
        if start['life'] != end['life'] or start['value'] or start['core'] != end['core']:
            continue
        observed[actor] = (start['ns'], end['ns'])
    return observed


def describe(trace, first):
    summary, posts, events, edges, spans = trace
    print('mode', summary['mode'], 'unknown tags', summary['unknown'], 'posts', len(posts))
    by_group = defaultdict(list)
    for e in events.values():
        if e['group']:
            by_group[e['group']].append(e)
    for e in sorted(edges, key=lambda x: x['ns']):
        if e['f'] < first:
            continue
        if e['edge'] == 3:
            waiters = by_group[e['group']]
            require(len(waiters) <= e['value'] and all(
                x['signaler'] == e['id'] and x['key'] == e['key'] and x['signal'] >= e['ns']
                for x in waiters), 'signal group mismatch')
            print(e['f'], e['ns'], 'signal', e['id'], hex(e['key']), 'selected', e['value'],
                  'waiter/eligible/core', [(x['id'], x['eligible'], x['core']) for x in waiters])
        else:
            print(e['f'], e['ns'], 'wait' if e['edge'] == 1 else 'return', e['id'], 'core', e['core'])
    for (frame, leader), waves in fanouts(events, edges):
        if frame >= first:
            print(frame, 'fanout producer', leader, 'signal/core by wave', waves)
            for number, wave in enumerate(waves, 1):
                observed = observed_returns(wave, events, edges)
                print('wave', number, 'observed return/next idle', observed)
                if len(observed) == 2:
                    common = min(b for a, b in observed.values()) - max(a for a, b in observed.values())
                    print('overlap_ns', max(0, common), 'gap_ns', max(0, -common))
    for v, words, costs in sorted(spans, key=lambda s: s[0]['start']):
        if v['f'] < first or not v['calls']:
            continue
        print(v['f'], v['id'], v['start'], v['end'], 'calls', v['calls'], 'nested', v['nested'],
              'migration', v['core'] != v['last_core'], 'epoch', v['epoch'], 'calibration', v['calibration'])
        if words and not v['nested']:
            print(dict(replay(words)))
        elif not words:
            print(costs)
    print('Guest completion and runner-up slack unknown without independent join-site evidence.')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('report')
    parser.add_argument('--first', type=int, default=0)
    args = parser.parse_args()
    with (gzip.open if args.report.endswith('.gz') else open)(args.report, 'rt', errors='replace') as src:
        describe(parse(src), args.first)
