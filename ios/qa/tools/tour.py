#!/usr/bin/env python3
"""Runs the modes-b QA tours on Linux dedicated servers, several at once.

Each job is a map URL; its server gets its own ini (mkini.py: no master server, the ModesQA
watcher, the job's settings) and port, logs to build/linux64/qa/<job>.log, and is stopped
once its match has ended and the next map has started (or at its time limit). The "QA:"
lines and script warnings of every job go to build/linux64/qa/summary.txt.

  tour.py <job file> [parallel jobs] [first port, default 7800]

A job file line:  name | URL | timeout seconds | Section.Key=Value ...   (# starts a comment)
Needs build/linux64 built, the content linked next to System, and tools/make.sh run."""
import os, subprocess, sys, time, re, threading

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..', '..'))
# QA_BUILD=linux64-asan runs the AddressSanitizer build; its reports go to qa/<job>.asan.*
BUILD = os.environ.get('QA_BUILD', 'linux64')
SYS = os.path.join(ROOT, 'build', BUILD, 'System')
QA = os.path.join(ROOT, 'build', BUILD, 'qa')
MKINI = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'mkini.py')

def run_job(idx, name, url, limit, sets, out):
    port = out['port'] + idx * 10
    ini = os.path.join(SYS, f'QA-{name}.ini')
    log = os.path.join(QA, f'{name}.log')
    subprocess.run([sys.executable, MKINI, os.path.join(SYS, 'UT2004.ini'), ini,
                    f'URL.Port={port}'] + sets, check=True)
    if os.path.exists(log):
        os.remove(log)
    env = dict(os.environ)
    if 'asan' in BUILD:
        env['ASAN_OPTIONS'] = ('detect_leaks=0:alloc_dealloc_mismatch=0:halt_on_error=1:'
                               f'log_path=../qa/{name}.asan')
    start = time.time()
    p = subprocess.Popen(['./ucc-bin', 'server', url, f'-ini={os.path.basename(ini)}',
                          f'-log=../qa/{name}.log', '-nohomedir'], cwd=SYS, env=env,
                         stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    reason = 'timeout'
    second_at = None
    while p.poll() is None:
        time.sleep(2)
        try:
            text = open(log, encoding='latin-1', errors='replace').read()
        except OSError:
            text = ''
        if text.count('QA: MAPSTART') >= 2 and second_at is None:
            second_at = time.time()
        if second_at and time.time() - second_at > 15:
            reason = 'nextmap'
            break
        if time.time() - start > limit:
            break
    if p.poll() is None:
        p.terminate()
        try:
            p.wait(20)
        except subprocess.TimeoutExpired:
            p.kill()
            reason += ' (killed)'
    else:
        reason = f'exited rc={p.returncode}'
    text = open(log, encoding='latin-1', errors='replace').read() if os.path.exists(log) else ''
    lines = [l for l in text.splitlines()
             if 'QA:' in l or re.search(r'Accessed None|Critical|assert|Infinite script|runaway|General protection|Signal: SIG(SEGV|ABRT|BUS|FPE)', l)]
    # Collapse repeated warnings.
    seen = {}
    keep = []
    for l in lines:
        key = re.sub(r'\d+', '#', l) if 'QA:' not in l else l
        seen[key] = seen.get(key, 0) + 1
        if seen[key] == 1:
            keep.append(key if 'QA:' not in l else l)
    for a in sorted(os.listdir(QA)):
        if a.startswith(f'{name}.asan'):
            for l in open(os.path.join(QA, a), errors='replace'):
                if 'ERROR: AddressSanitizer' in l or re.match(r'\s+#[0-9] ', l):
                    keep.append('ASAN ' + l.strip())
    with out['lock']:
        out['f'].write(f'=== {name} {url} end={reason} secs={int(time.time()-start)}\n')
        for l in keep:
            n = seen.get(re.sub(r'\d+', '#', l) if 'QA:' not in l else l, 1)
            out['f'].write(('  ' + l.replace('ScriptLog: ', '')) + (f'  (x{n})' if n > 1 else '') + '\n')
        out['f'].flush()
    print(f'{name}: {reason}', flush=True)

def main():
    jobs = []
    for line in open(sys.argv[1]):
        line = line.split('#', 1)[0].strip()
        if not line:
            continue
        parts = [x.strip() for x in line.split('|')]
        name, url, limit = parts[0], parts[1], int(parts[2])
        sets = parts[3].split() if len(parts) > 3 and parts[3] else []
        jobs.append((name, url, limit, sets))
    par = int(sys.argv[2]) if len(sys.argv) > 2 else 3
    os.makedirs(QA, exist_ok=True)
    summary = os.path.join(QA, os.path.splitext(os.path.basename(sys.argv[1]))[0] + '-summary.txt')
    out = {'f': open(summary, 'w'), 'lock': threading.Lock(),
           'port': int(sys.argv[3]) if len(sys.argv) > 3 else 7800}
    sem = threading.Semaphore(par)
    threads = []
    for i, j in enumerate(jobs):
        def go(i=i, j=j):
            with sem:
                run_job(i, *j, out)
        t = threading.Thread(target=go)
        t.start()
        threads.append(t)
        time.sleep(1)
    for t in threads:
        t.join()
    print('summary:', summary)

if __name__ == '__main__':
    main()
