#!/usr/bin/env python3
"""Rendered map tour on the Linux client (OpenGL ES 3 through Mesa, like the phone's ANGLE path).

One ut2004-bin process on an X display (Xvfb) opens each map in turn from the
console with bots, so it also tests back-to-back map changes in one process.
After each load it takes a screenshot, writes the process's resident memory
(VmRSS) and checks the log for criticals. A crashed client is restarted and the
map marked.

Usage (Xvfb :99 -screen 0 1280x720x24 & first):
  DISPLAY=:99 render_tour.py --system build/linux64/System --maps DM-Rankin,CTF-Maul \
      --game-for-prefix --out /tmp/render [--wait 25]

Screenshots show retail content: keep them out of the repository and anything public.
"""
import argparse, os, re, subprocess, sys, time, json

GAMES = {"DM-": "XGame.xDeathMatch", "CTF-": "XGame.xCTFGame", "BR-": "XGame.xBombingRun",
         "DOM-": "XGame.xDoubleDom"}


def xdo(*a):
    subprocess.run(["xdotool"] + list(a), check=False, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)


def console(cmd, close=True):
    xdo("key", "grave")
    time.sleep(0.5)
    xdo("type", "--delay", "25", cmd)
    xdo("key", "Return")
    time.sleep(0.5)
    # The console stays open after Return; Escape closes it. A map change closes it by itself,
    # and an Escape then would open the in-game menu, which pauses a standalone game.
    if close:
        xdo("key", "Escape")
        time.sleep(0.5)


def rss_kb(pid):
    try:
        for l in open("/proc/%d/status" % pid):
            if l.startswith("VmRSS:"):
                return int(l.split()[1])
    except OSError:
        return None


def start(system, first, log):
    p = subprocess.Popen([os.path.join(system, "ut2004-bin"), first, "-log=" + log],
                         cwd=system, stdout=subprocess.DEVNULL, stderr=subprocess.STDOUT)
    return p


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--system", required=True)
    ap.add_argument("--maps", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--wait", type=int, default=25)
    ap.add_argument("--bots", type=int, default=4)
    a = ap.parse_args()
    system = os.path.abspath(a.system)
    os.makedirs(a.out, exist_ok=True)
    maps = a.maps.split(",")

    def url(m):
        g = next(v for k, v in GAMES.items() if m.upper().startswith(k))
        return "%s?Game=%s?NumBots=%d?QuickStart=1?SpectatorOnly=1" % (m, g, a.bots)

    rows, run = [], 0
    proc, log = None, None
    for i, m in enumerate(maps):
        fresh = False
        if proc is None or proc.poll() is not None:
            run += 1
            log = os.path.join(a.out, "client-%d.log" % run)
            proc = start(system, url(m), log)
            fresh = True
            time.sleep(a.wait + 10)
        else:
            console("open " + url(m), close=False)
            time.sleep(a.wait)
        alive = proc.poll() is None
        shot = os.path.join(a.out, m + ".png")
        if alive:
            subprocess.run(["import", "-window", "root", "-crop", "640x480+0+0", shot], check=False)
        r = rss_kb(proc.pid) if alive else None
        rows.append({"map": m, "alive": alive, "rss_kb": r, "fresh_process": fresh, "run": run})
        print("%-24s alive=%s rss=%s MB%s" % (m, alive, r and r // 1024, " (new process)" if fresh else ""), flush=True)
    console("quit", close=False)
    time.sleep(5)
    if proc.poll() is None:
        proc.terminate()
        proc.wait(20)
    # Per-map log checks: the log is written at exit, so read the whole run's log afterwards.
    for run_i in range(1, run + 1):
        lp = os.path.join(a.out, "client-%d.log" % run_i)
        if not os.path.exists(lp):
            continue
        text = open(lp, encoding="latin-1", errors="replace").read()
        parts = re.split(r"(?=^Log: Bringing Level \S+?\.myLevel up for play)", text, flags=re.M)
        for p in parts[1:]:
            mm = re.match(r"Log: Bringing Level (\S+?)\.myLevel", p).group(1)
            crit = re.findall(r"^(?:Critical|Error): .*$", p, re.M)
            crit = [c for c in crit if "Audio initialization failed" not in c]
            warn = len(re.findall(r"^Warning: ", p, re.M))
            for r in rows:
                if r["map"].lower() == mm.lower() and r["run"] == run_i:
                    r["critical"] = crit[:5]
                    r["warnings"] = warn
        if re.search(r"^Critical: ", text, re.M):
            print("run %d critical:" % run_i, "\n".join(re.findall(r"^Critical: .*$", text, re.M)[:12]))
    json.dump(rows, open(os.path.join(a.out, "render.json"), "w"), indent=1)


if __name__ == "__main__":
    main()
