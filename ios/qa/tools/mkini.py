#!/usr/bin/env python3
"""Writes a QA ini from the build's UT2004.ini: no master server uplink, matches start
without human players, and the ModesQA watcher on every map.
  mkini.py <in UT2004.ini> <out.ini> [Section.Key=Value ...]"""
import sys, re
src, dst = sys.argv[1], sys.argv[2]
text = open(src, encoding='latin-1').read()
sections = {}
order = []
cur = None
for line in text.splitlines():
    m = re.match(r'^\[(.+)\]\s*$', line)
    if m:
        cur = m.group(1); order.append(cur); sections.setdefault(cur, [])
        continue
    if cur is None:
        continue
    sections[cur].append(line)

def setkey(sec, key, val, add=False):
    if sec not in sections:
        sections[sec] = []; order.append(sec)
    lines = sections[sec]
    if not add:
        lines[:] = [l for l in lines if not l.startswith(key + '=')]
    # before trailing blank lines
    i = len(lines)
    while i > 0 and lines[i-1].strip() == '':
        i -= 1
    lines.insert(i, f'{key}={val}')

setkey('Engine.GameEngine', 'ServerActors', 'ModesQA.QAWatch', add=True)
setkey('IpDrv.MasterServerUplink', 'DoUplink', 'False')
setkey('IpDrv.MasterServerUplink', 'UplinkToGamespy', 'False')
setkey('IpDrv.MasterServerUplink', 'SendStats', 'False')
setkey('UnrealGame.DeathMatch', 'MinNetPlayers', '0')
for kv in sys.argv[3:]:
    sk, val = kv.split('=', 1)
    sec, key = sk.rsplit('.', 1)
    setkey(sec, key, val)
with open(dst, 'w', encoding='latin-1') as f:
    for sec in order:
        f.write(f'[{sec}]\n')
        for l in sections[sec]:
            f.write(l + '\n')
