#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Step 0 of the road to a pemu without a host kernel: the number of KINDS of host operation (HOP_<n>, host/hop.h) src/ asks for can only go down.

tests/data/hop_allow.txt lists them in two sections:
    [baseline]   the operations src/ used when the list was frozen: bare names, one per line
    [new]        operations added since: "name | reason", the reason is required (why can this not be done inside pemu or with an operation that is already there?)
This fails when src/ uses a HOP_ that is in neither section, or a [new] entry has no reason.  An entry nothing uses any more is only reported: delete it, the count went down.
usage: python3 tools/check_hop_baseline.py [ROOT]      python3 tools/check_hop_baseline.py --freeze [ROOT]   (writes the [baseline] section from the current src/)"""
import os
import re
import sys

TOKEN = re.compile(r"\bHOP_([a-z0-9_]+)\b")
MIN_REASON = 10


def used(root):
    found = set()
    for dp, _, fs in os.walk(os.path.join(root, "src")):
        for f in fs:
            if f.endswith((".h", ".c")):
                with open(os.path.join(dp, f), encoding="utf-8", errors="replace") as fh:
                    found.update(TOKEN.findall(fh.read()))
    return found


def load(path):
    base, new, bad, sec = set(), {}, [], None
    for n, line in enumerate(open(path, encoding="utf-8"), 1):
        line = line.strip()
        if not line or line.startswith("#"):
            continue
        if line in ("[baseline]", "[new]"):
            sec = line
        elif sec == "[baseline]":
            base.add(line)
        elif sec == "[new]":
            name, _, reason = (p.strip() for p in line.partition("|"))
            if len(reason) < MIN_REASON:
                bad.append("%s:%d: HOP_%s needs a reason after '|' (at least %d characters)" % (path, n, name, MIN_REASON))
            new[name] = reason
        else:
            bad.append("%s:%d: entry outside [baseline] / [new]" % (path, n))
    return base, new, bad


HEADER = """# Host operations (HOP_<n>) that src/ may use.  Checked by tools/check_hop_baseline.py (build.sh).
# The aim is to make this list SHORTER: every operation here is something the host kernel has to provide (see host/host.h, the road map).
# Adding an operation: put it under [new] as "name | why it cannot be done inside pemu or with an operation already listed".
# Removing the last use of one: delete its line (the check reports it as unused).
"""


def main():
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    root = args[0] if args else os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
    path = os.path.join(root, "tests", "data", "hop_allow.txt")
    now = used(root)
    if "--freeze" in sys.argv:
        # re-freezing must not throw away the written reasons: [new] entries that are still used stay in [new]
        keep = {}
        if os.path.exists(path):
            _, old_new, _ = load(path)
            keep = {n: r for n, r in old_new.items() if n in now}
        base_names = sorted(now - set(keep))
        with open(path, "w", encoding="utf-8") as fh:
            fh.write(HEADER + "\n[baseline]\n" + "".join(n + "\n" for n in base_names) + "\n[new]\n"
                     + "".join("%s | %s\n" % (n, keep[n]) for n in sorted(keep)))
        print("wrote %s (%d operations frozen, %d kept under [new])" % (path, len(base_names), len(keep)))
        return 0
    if not os.path.exists(path):
        print("%s is missing: python3 tools/check_hop_baseline.py --freeze" % path)
        return 1
    base, new, bad = load(path)
    for b in bad:
        print(b)
    for n in sorted(base & set(new)):
        print("HOP_%s is in both [baseline] and [new]: keep one" % n)
        bad.append(n)
    allowed = base | set(new)
    for n in sorted(now - allowed):
        print("src/ uses HOP_%s, which is not in tests/data/hop_allow.txt: add it under [new] as \"%s | <why pemu cannot do it itself>\"" % (n, n))
        bad.append(n)
    for n in sorted(allowed - now):
        print("note: HOP_%s is no longer used: delete it from tests/data/hop_allow.txt (the count went down)" % n)
    if bad:
        print("host operations: %d problem(s)" % len(bad))
        return 1
    print("host operations: %d kinds used (%d baseline + %d new), none unexplained" % (len(now), len(base & now), len(set(new) & now)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
