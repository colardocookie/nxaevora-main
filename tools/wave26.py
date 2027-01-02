#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright 2027 the NXAevora contributors
"""Validate W26 host-only drains. --lr filters sightings after full validation."""
import argparse
import gzip
from collections import Counter


def require(ok, message):
    if not ok:
        raise ValueError(message)


def fields(text, names, hex_keys=()):
    values = {}
    for word in text.split():
        key, value = word.split("=")
        require(key not in values, "duplicate field")
        values[key] = int(value, 16 if key in hex_keys else 10)
        require(0 <= values[key] < 2**64, "out of range")
    require(set(names.split()) == values.keys(), "unexpected schema")
    return values


def read(lines, addresses=()):
    owners, waits, returns, signals, cvs = {}, {}, {}, {}, {}
    counts, sites = Counter(), Counter()
    bracket = edges = posts = drains = 0
    reasons = "id_bad clock order ambiguous gap overflow incomplete"
    rejected = Counter()
    for line in lines:
        if "w26: version=" in line:
            require(not bracket, "multiple sessions")
            config = dict(x.split("=") for x in line.split("w26: ")[1].split())
            bracket = int(config["bracket_ns"])
            require(0 < bracket < 2**64 and config["version"] == "1" and config["scope"] == "host"
                    and config["clock"] == "plat_ns" and config["joins"] == "unknown", "bad startup")
        elif "w26-drain:" in line:
            d = fields(line.split("w26-drain:")[1], "edges posts bracket_ns verified " + reasons)
            require(bracket and (edges, posts, bracket, 0) ==
                    (d["edges"], d["posts"], d["bracket_ns"], d["verified"]), "invalid drain")
            for k in reasons.split():
                require(d[k] >= rejected[k], "counter reset")
                rejected[k] = d[k]
            edges = posts = 0
            drains += 1
        elif bracket and "w24-cv:" in line:
            pairs = line.split("w24-cv:")[1].split()
            cv = dict(x.split("=") for x in pairs)
            require(len(cv) == len(pairs), "duplicate CV field")
            gen = int(cv["gen"])
            require(gen and gen not in cvs, "duplicate landing")
            cvs[gen] = cv
        elif "w26-edge:" in line:
            e = fields(line.split("w26-edge:")[1],
                       "f at ns slot role id life core seq edge key group value lr", ("key", "lr"))
            edges += 1
            kind, slot, life, gen = e["edge"], e["slot"], e["life"], e["group"]
            require(bracket and slot < 256 and e["role"] < 6 and e["core"] < 4 and e["id"]
                    and life and e["ns"] and 0 < e["f"] <= e["at"], "bad owner or frame")
            prior = owners.get(slot)
            if prior and prior["life"] == life:
                require(e["id"] == prior["id"] and e["role"] == prior["role"]
                        and e["seq"] == prior["seq"] + 1 and e["ns"] > prior["ns"] + bracket,
                        "owner sequence or clock")
            else:
                require(e["seq"] == 1 and (not prior or life > prior["life"]), "invalid reuse")
            owners[slot] = e
            require(kind in (1, 2, 3, 4) and (kind == 4 or e["key"]), "bad event")
            counts[kind] += 1
            if not addresses or e["lr"] in addresses:
                sites[e["role"], kind, e["lr"]] += 1
            if kind in (1, 2):
                target = waits if kind == 1 else returns
                require(gen and gen not in target, "invalid wait generation")
                target[gen] = e
            elif kind == 3 and gen:
                require(e["value"] and gen not in signals, "invalid signal group")
                signals[gen] = e
            elif kind == 4:
                require(not gen and not e["key"] and 1 <= e["value"] <= 3, "invalid post")
                posts += 1
    require(drains and not edges, "missing or unfinished drain")
    require(returns.keys() <= waits.keys(), "orphan return")
    matched = ambiguous = 0
    selected = Counter()
    for gen, wait in waits.items():
        ret, cv = returns.get(gen), cvs.get(gen)
        if ret:
            require(all(wait[k] == ret[k] for k in ("slot", "life", "core", "key", "id", "f"))
                    and ret["seq"] > wait["seq"], "return lineage")
        if not cv or not ret or ret["value"]:
            continue
        group = int(cv["group"])
        sig = signals.get(group)
        if not sig:
            continue
        require(int(cv["id"]) == wait["id"] and int(cv["enqueue"]) == wait["ns"]
                and int(cv["key"], 16) == wait["key"] == sig["key"]
                and int(cv["signaler"]) == sig["id"] and int(cv["f"]) == wait["f"]
                and int(cv["result"], 16) == 0, "landing lineage")
        selected[group] += 1
        require(selected[group] <= sig["value"], "selection overrun")
        signal, landed = int(cv["signal"]), int(cv["core"])
        require(sig["ns"] <= signal <= landed <= ret["ns"] and
                int(cv["end_f"]) <= ret["at"], "invalid landing order")
        if min(sig["ns"] - wait["ns"], ret["ns"] - signal) <= 2 * bracket:
            ambiguous += 1
        else:
            matched += 1
    # Loss has no finer attribution than the process-wide counters.
    if rejected["overflow"] or rejected["incomplete"]:
        matched = 0
    return dict(drains=drains, counts=dict(counts), linked_cv=matched, ambiguous=ambiguous,
                unresolved=len(waits)-matched-ambiguous, rejected=dict(rejected), sites=sites,
                joins="unknown", retirement="unknown")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("report")
    parser.add_argument("--lr", type=lambda s: int(s, 0), action="append", default=[])
    args = parser.parse_args()
    opener = gzip.open if args.report.endswith(".gz") else open
    try:
        with opener(args.report, "rt", errors="replace") as stream:
            result = read(stream, args.lr)
        sightings = result.pop("sites")
        print(result)
        for (role, kind, lr), n in sightings.most_common():
            print(f"role={role} edge={kind} lr={lr:#x} n={n}")
    except (ValueError, KeyError, OSError) as exc:
        parser.error(str(exc))
