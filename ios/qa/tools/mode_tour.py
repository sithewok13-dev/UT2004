#!/usr/bin/env python3
"""Map tour for the team game modes on a Linux dedicated server.

Starts ucc-bin server with bots on the first map of a mode (?QuickStart=1, as a
dedicated server with no human never leaves the countdown), puts every given map
in that mode's map list and lets each match end by itself (short time limit,
sped-up action), so the server goes to the next map the normal way. Stops after
every map was loaded once and the list came back to the first map. A match that
does not end within --permap seconds (an overtime nobody scores in) is marked and
the driver moves on with servertravel.

Per map it reports: loaded, the top player score and the team scores (asked with
"getall" on the server's stdin every 15 s; bots are not in the stats log), how the
match ended (local stats log), criticals from the log, and whether the next map
came up. Writes <out>/tour-<mode>-<port>.json and the server's stdout there.

Usage:
  mode_tour.py --system build/linux64/System --mode ctf --maps CTF-Maul,CTF-Face3 \
      --out /tmp/tour-ctf [--timelimit 4] [--speed 3] [--bots 8] [--port 7800]

--maps all takes every map with the mode's prefix from ../Maps.
Needs the retail content next to System (Maps, Textures, ...), and the game run
once so that ~/.ut2004/System/UT2004.ini exists.
"""
import argparse, os, re, signal, subprocess, time, glob, json

MODES = {
    "dm":  ("XGame.xDeathMatch",  "XInterface.MapListDeathMatch",        "DM-"),
    "tdm": ("XGame.xTeamGame",    "XInterface.MapListTeamDeathMatch",    "DM-"),
    "ctf": ("XGame.xCTFGame",     "XInterface.MapListCaptureTheFlag",    "CTF-"),
    "br":  ("XGame.xBombingRun",  "XInterface.MapListBombingRun",        "BR-"),
    "dom": ("XGame.xDoubleDom",   "XInterface.MapListDoubleDomination",  "DOM-"),
}

HOME = os.path.expanduser("~/.ut2004")


def set_section(lines, section, values):
    """values: dict key -> list of values. Replaces all those keys in section."""
    out, i, found = [], 0, False
    hdr = "[%s]" % section
    while i < len(lines):
        out.append(lines[i])
        if lines[i].strip().lower() == hdr.lower():
            found = True
            i += 1
            body = []
            while i < len(lines) and not lines[i].startswith("["):
                body.append(lines[i]); i += 1
            body = [l for l in body if l.split("=", 1)[0].strip().lower() not in [k.lower() for k in values]]
            while body and not body[-1].strip():
                body.pop()
            for k, vs in values.items():
                for v in vs:
                    body.append("%s=%s\n" % (k, v))
            body.append("\n")
            out.extend(body)
            continue
        i += 1
    if not found:
        out.append("\n" + hdr + "\n")
        for k, vs in values.items():
            for v in vs:
                out.append("%s=%s\n" % (k, v))
        out.append("\n")
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--system", required=True)
    ap.add_argument("--mode", required=True, choices=MODES)
    ap.add_argument("--maps", default="all")
    ap.add_argument("--out", required=True)
    ap.add_argument("--timelimit", type=int, default=3)
    ap.add_argument("--goalscore", type=int, default=0)
    ap.add_argument("--speed", type=float, default=3.0)
    ap.add_argument("--bots", type=int, default=6)
    ap.add_argument("--port", type=int, default=7777)
    ap.add_argument("--permap", type=int, default=240, help="seconds before a map counts as stuck")
    ap.add_argument("--extra", default="", help="more URL options, e.g. ?Mutator=...")
    a = ap.parse_args()

    game, maplist, prefix = MODES[a.mode]
    system = os.path.abspath(a.system)
    if a.maps == "all":
        maps = sorted(os.path.basename(p)[:-4] for p in glob.glob(os.path.join(system, "..", "Maps", prefix + "*.ut2")))
    else:
        maps = a.maps.split(",")
    os.makedirs(a.out, exist_ok=True)

    tag = "tour-%s-%d" % (a.mode, a.port)
    base_ini = os.path.join(HOME, "System", "UT2004.ini")
    ini = os.path.join(HOME, "System", tag + ".ini")
    lines = open(base_ini, encoding="latin-1").readlines()
    lines = set_section(lines, maplist, {"MapNum": ["0"], "Maps": maps})
    lines = set_section(lines, "Engine.GameInfo", {"bAllowMPGameSpeed": ["True"], "MaplistHandlerType": ['""']})
    lines = set_section(lines, "Engine.GameStats", {"bLocalLog": ["True"], "LogFileName": ["%s_%%Y%%M%%D_%%H%%I%%S" % tag]})
    # The query port of the last run is saved; a different port now fails an assert on purpose (PORTSWAP).
    # Console commands on stdin: the driver asks for the scores now and then (bots are not in the stats log).
    lines = set_section(lines, "Engine.GameEngine", {"ServerReadsStdin": ["True"]})
    lines = set_section(lines, "IpDrv.UdpGamespyQuery", {"OldQueryPortNumber": ["0"]})
    # A dedicated server waits for a human unless MinNetPlayers is 0; no master server or stats upload.
    lines = set_section(lines, "UnrealGame.DeathMatch", {"MinNetPlayers": ["0"], "NetWait": ["2"]})
    lines = set_section(lines, "IpDrv.MasterServerUplink", {"DoUplink": ["False"], "UplinkToGamespy": ["False"], "SendStats": ["False"], "DoLANBroadcast": ["False"]})
    # The default maplist manager swaps in its own stored lists; our MapList class config wins without it.
    open(ini, "w", encoding="latin-1").writelines(lines)

    statsdir = os.path.join(HOME, "UserLogs")
    os.makedirs(statsdir, exist_ok=True)
    for f in glob.glob(os.path.join(statsdir, tag + "_*")):
        os.remove(f)

    log = os.path.join(a.out, tag + ".log")
    url = "%s?Game=%s?NumBots=%d?MinPlayers=%d?TimeLimit=%d?GoalScore=%d?GameSpeed=%s?GameStats=true?QuickStart=1%s" % (
        maps[0], game, a.bots, a.bots, a.timelimit, a.goalscore, a.speed, a.extra)
    cmd = [os.path.join(system, "ucc-bin"), "server", url, "-port=%d" % a.port, "ini=%s.ini" % tag, "-log=" + log]
    print("run:", " ".join(cmd), flush=True)
    t0 = time.time()
    # The log file is flushed only at exit; stdout carries the same lines as they happen.
    outf = os.path.join(a.out, tag + ".stdout")
    proc = subprocess.Popen(cmd, cwd=system, stdin=subprocess.PIPE, stdout=open(outf, "w"), stderr=subprocess.STDOUT)

    seen, last_change, done_reason = [], time.time(), None
    last_ask = 0
    stuck = []
    while True:
        time.sleep(2)
        if time.time() - last_ask > 15:
            last_ask = time.time()
            try:
                proc.stdin.write(b"getall TeamInfo Score\ngetall PlayerReplicationInfo Score\n"); proc.stdin.flush()
            except (BrokenPipeError, OSError):
                pass
        if proc.poll() is not None:
            done_reason = "server exited with %s" % proc.returncode
            break
        try:
            text = open(outf, encoding="latin-1", errors="replace").read()
        except FileNotFoundError:
            continue
        loads = re.findall(r"Bringing Level (\S+?)\.myLevel up for play", text)
        if len(loads) != len(seen):
            seen = loads
            last_change = time.time()
            print("%5ds loaded %s (%d/%d)" % (time.time() - t0, loads[-1], min(len(loads), len(maps)), len(maps)), flush=True)
        if len(seen) > len(maps):
            done_reason = "came back to the first map"
            break
        if time.time() - last_change > a.permap:
            if not seen:
                done_reason = "no map loaded in %ds" % a.permap
                break
            # Match did not end (such as an overtime nobody scores in): note it and move on by hand.
            cur = seen[-1]
            stuck.append(cur)
            nxt = maps[(len(seen)) % len(maps)]
            print("%5ds %s did not end in %ds, servertravel %s" % (time.time() - t0, cur, a.permap, nxt), flush=True)
            try:
                proc.stdin.write(("servertravel %s\n" % nxt).encode()); proc.stdin.flush()
            except (BrokenPipeError, OSError):
                pass
            last_change = time.time()
    time.sleep(1)
    proc.send_signal(signal.SIGINT)
    try:
        proc.wait(20)
    except subprocess.TimeoutExpired:
        proc.kill(); proc.wait()
    print("stop:", done_reason, flush=True)

    text = open(outf, encoding="latin-1", errors="replace").read()
    report = summarize(text, maps, a.mode, statsdir, tag, stuck)
    report["stop"] = done_reason
    report["exit_code"] = proc.returncode
    json.dump(report, open(os.path.join(a.out, tag + ".json"), "w"), indent=1)
    for m in report["maps"]:
        print("%-24s %-5s %s" % (m["map"], m["result"], m["notes"]))


def summarize(text, maps, mode, statsdir, tag, stuck=()):
    # Split the engine log per map load.
    text = re.sub(r"^Log: ", "", text, flags=re.M)
    parts = re.split(r"(?=^Bringing Level \S+?\.myLevel up for play)", text, flags=re.M)
    head, parts = parts[0], parts[1:]
    per = {}
    for p in parts:
        m = re.match(r"Bringing Level (\S+?)\.myLevel", p)
        per.setdefault(m.group(1).lower(), []).append(p)
    stats = sorted(glob.glob(os.path.join(statsdir, tag + "_*")))
    statmaps = {}
    for f in stats:
        st = open(f, encoding="latin-1", errors="replace").read()
        mm = re.search(r"\tMapName\t([^\t\r\n]+)", st) or re.search(r"\bMap\t([^\t\r\n]+)", st)
        key = None
        # NewGame line: time NG date tz mapfile mapname ...
        ng = re.search(r"^[\d.]+\tNG\t[^\t]*\t[^\t]*\t([^\t]+)", st, re.M)
        if ng:
            key = ng.group(1).lower().replace(".ut2", "")
        statmaps.setdefault(key, []).append(st)
    rows = []
    crit_head = re.findall(r"^(Critical|Error).*$", head, re.M)
    order = [re.match(r"Bringing Level (\S+?)\.myLevel", p).group(1).lower() for p in parts]
    for i, mp in enumerate(maps):
        k = mp.lower()
        notes, result = [], "pass"
        if k not in per:
            rows.append({"map": mp, "result": "bug" if order else "not tested", "notes": "never loaded"})
            continue
        p = per[k][0]
        crit = re.findall(r"^(?:Critical|Error): .*$|^.*(?:Assertion failed|General protection fault|Unhandled).*$", p, re.M)
        warn = [w for w in re.findall(r"^Warning: .*$", p, re.M)]
        st = "\n".join(statmaps.get(k, []))
        # Highest player score and the team scores seen in the getall answers.
        pscores = [float(x) for x in re.findall(r"PlayerReplicationInfo \S+\.Score = (-?[\d.]+)", p)]
        # Team instances (not "Class ..." defaults); the last two answers are the final red/blue scores.
        tinst = [float(x) for x in re.findall(r"^\d+\) (?!Class )\S*(?:Roster|TeamInfo)\S* \S+\.Score = (-?[\d.]+)", p, re.M)]
        tscores = tinst[-2:] if mode != "dm" else []
        kills = int(max(pscores)) if pscores else 0
        endreason = re.findall(r"^[\d.]+\tEG\t(\S+)", st, re.M)
        ev = {}
        for e in re.findall(r"^[\d.]+\t(?:G|S|T)\t[^\t]*\t?([A-Za-z_]+)", st, re.M):
            ev[e] = ev.get(e, 0) + 1
        nexti = order.index(k) + 1 if k in order else None
        nxt = order[nexti] if nexti is not None and nexti < len(order) else None
        want = maps[(i + 1) % len(maps)].lower()
        if crit:
            result = "bug"; notes.append("critical: " + "; ".join(sorted(set(crit))[:3]))
        if k in [x.lower() for x in stuck]:
            result = "bug"; notes.append("match did not end within the wait (moved on with servertravel)")
        elif nxt is None:
            result = "bug"; notes.append("no level change after match")
        elif nxt != want:
            result = "bug"; notes.append("next map %s, wanted %s" % (nxt, want))
        if kills == 0:
            result = "bug"; notes.append("no player scored (bots idle?)")
        notes.insert(0, "top player score %d" % kills)
        if tscores:
            notes.append("team scores " + "/".join("%d" % v for v in tscores))
        if endreason:
            notes.append("ended by " + endreason[0])
        keep = [e for e in ev if e not in ("NG",)]
        if keep:
            notes.append("events " + ",".join("%s=%d" % (e, ev[e]) for e in sorted(keep)))
        if warn:
            notes.append("%d warnings (%s)" % (len(warn), "; ".join(sorted(set(w[9:80] for w in warn))[:2])))
        rows.append({"map": mp, "result": result, "notes": "; ".join(notes), "events": ev, "kills": kills})
    return {"maps": rows, "load_order": order, "startup_errors": crit_head[:5]}


if __name__ == "__main__":
    main()
