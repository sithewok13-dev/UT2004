#!/usr/bin/env python3
"""Reads the "AUTOTEST MEM" lines of a UT2004.log and prints a table (sizes in MB):
per visit RSS, peak RSS (VmHWM), malloc heap in use, and object counts, with the change
since the previous line of the same kind. The Entry@ lines are the baselines between modes.

  mem_report.py ~/.ut2004/System/UT2004.log [--csv out.csv]
"""
import re, sys, csv

def parse(path):
    rows = []
    for line in open(path, errors="replace"):
        m = re.search(r"AUTOTEST MEM (\S+) (.*)", line)
        if not m:
            continue
        d = {"label": m.group(1)}
        for k, v in re.findall(r"(\w+)=(-?\d+)", m.group(2)):
            d[k] = int(v)
        rows.append(d)
    return rows

def main():
    rows = parse(sys.argv[1])
    if "--csv" in sys.argv:
        with open(sys.argv[sys.argv.index("--csv") + 1], "w", newline="") as f:
            w = csv.DictWriter(f, fieldnames=list(rows[0].keys()))
            w.writeheader(); w.writerows(rows)
    mb = lambda kb: kb / 1024.0
    print(f"{'label':34} {'rss':>7} {'hwm':>7} {'heap':>7} {'objects':>8} {'textures':>8} {'actors':>7} {'pkgs':>5}")
    for r in rows:
        print(f"{r['label'][:34]:34} {mb(r['rss']):7.0f} {mb(r['hwm']):7.0f} {mb(r['heap']):7.0f} {r['objects']:8} {r['textures']:8} {r['actors']:7} {r['packages']:5}")
    base = [r for r in rows if r["label"].startswith("Entry@") or r["label"] == "start-menu"]
    if len(base) > 1:
        print("\nbaselines (menu level after a GC):")
        for p, r in zip(base, base[1:]):
            print(f"  {r['label']:24} rss {mb(r['rss']):6.0f} ({mb(r['rss']-p['rss']):+6.1f})  heap {mb(r['heap']):6.0f} ({mb(r['heap']-p['heap']):+6.1f})  objects {r['objects']} ({r['objects']-p['objects']:+})")
    gc = [r for r in rows if r["label"].endswith("+gc")]
    if gc:
        top = sorted(gc, key=lambda r: -r["rss"])[:10]
        print("\nlargest maps (RSS after GC, MB):")
        for r in top:
            print(f"  {r['label'][:-3]:34} {mb(r['rss']):6.0f}  heap {mb(r['heap']):6.0f}")

main()
