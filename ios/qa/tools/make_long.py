#!/usr/bin/env python3
"""Writes an Autotest script for a long session on one map: the game sped up with slomo, a
mem line every --every real seconds, a garbage collection every --gc-every mem lines, so the
growth between collections (garbage) and across them (held) both show.

  make_long.py [--map DM-Deck17] [--game XGame.xDeathMatch] [--bots 12] [--slomo 3] [--minutes 90] > long.txt
"""
import argparse
ap = argparse.ArgumentParser()
ap.add_argument("--map", default="DM-Deck17")
ap.add_argument("--game", default="XGame.xDeathMatch")
ap.add_argument("--bots", type=int, default=12)
ap.add_argument("--slomo", type=float, default=3)
ap.add_argument("--minutes", type=float, default=90)
ap.add_argument("--every", type=float, default=120)
ap.add_argument("--gc-every", type=int, default=10)
a = ap.parse_args()
# No time or score limit, so one match lasts the whole session.
out = ["wait 5", f"cmd open {a.map}?Game={a.game}?NumBots={a.bots}?TimeLimit=0?GoalScore=0?QuickStart=1",
       f"waitmap {a.map} 240", "wait 3", "cmd fire", "wait 7", "cmd god", f"cmd slomo {a.slomo:g}", "gc", "mem t0+gc"]
n = int(a.minutes * 60 / a.every)
for i in range(1, n + 1):
    out += [f"wait {a.every:g}", "state", f"mem t{i}"]
    if i % a.gc_every == 0:
        out += ["gc", f"mem t{i}+gc"]
out += ["gc", "mem end+gc", "quit"]
print("\n".join(out))
