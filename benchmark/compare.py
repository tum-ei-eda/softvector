#!/usr/bin/env python3
"""Compare the speed of two builds of softvector.

Runs their svbench alternately, takes the shortest time of each case, and prints
the cases that differ by more than the threshold, and the mean of all cases.

Some cases vary a lot between processes, even with the same library. Repeat the
comparison, or use more runs, before trusting the difference of a single case.
"""

import argparse
import math
import subprocess
import sys


def run(svbench: str, args: list[str]) -> dict[str, float]:
    result = subprocess.run([svbench, *args], stdout=subprocess.PIPE, text=True)
    if result.returncode != 0:
        sys.exit(f"{svbench} failed")
    lines = (line.rsplit(maxsplit=1) for line in result.stdout.splitlines())
    return {name: float(ns) for name, ns in lines}


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("old", help="svbench of the old build")
    parser.add_argument("new", help="svbench of the new build")
    parser.add_argument("--runs", type=int, default=10, help="runs of each build (default: %(default)s)")
    parser.add_argument("--threshold", type=float, default=5, help="in percent (default: %(default)s)")
    parser.add_argument("--all", action="store_true", help="print all cases")
    args, svbench_args = parser.parse_known_args()

    old: dict[str, float] = {}
    new: dict[str, float] = {}
    for _ in range(args.runs):
        for svbench, best in ((args.old, old), (args.new, new)):
            for name, ns in run(svbench, svbench_args).items():
                best[name] = min(ns, best.get(name, math.inf))

    names = [name for name in old if name in new]
    if not names:
        parser.error("no common cases")
    change = {name: (new[name] / old[name] - 1) * 100 for name in names}

    print(f"{'ns per call':<26} {'old':>9} {'new':>9}")
    for name in names:
        if args.all or abs(change[name]) > args.threshold:
            print(f"{name:<26} {old[name]:9.2f} {new[name]:9.2f} {change[name]:+8.1f} %")

    slower = sum(c > args.threshold for c in change.values())
    faster = sum(c < -args.threshold for c in change.values())
    mean = math.exp(sum(math.log(new[name] / old[name]) for name in names) / len(names))
    print(f"\n{len(names)} cases: {slower} slower, {faster} faster (by more than {args.threshold:g} %), "
          f"geometric mean {(mean - 1) * 100:+.1f} %")


if __name__ == "__main__":
    main()
