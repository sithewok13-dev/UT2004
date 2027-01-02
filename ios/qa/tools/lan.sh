#!/bin/bash
# LAN test on Linux: a dedicated server (or a listen server) with bots, one or two headless
# clients joining it over UDP or WebRTC, the watcher ending the match, and everyone following
# the server to the next map. Logs go to build/linux64/qa/lan-<name>-*.log.
#   lan.sh <name> <udp|webrtc> <dedicated|listen> <map URL> [seconds] [clients]
# Needs Xvfb (the clients draw with Mesa's llvmpipe), the build, the content and make.sh run.
set -u
NAME=$1 MODE=$2 HOST=$3 URL=$4 SECS=${5:-600} CLIENTS=${6:-1}
ROOT=$(cd "$(dirname "$0")/../../.." && pwd)
SYS=$ROOT/build/linux64/System
QA=$ROOT/build/linux64/qa
TOOLS=$ROOT/ios/qa/tools
mkdir -p "$QA"
cd "$SYS"
export XDG_RUNTIME_DIR=${XDG_RUNTIME_DIR:-/tmp}
PORT=$((9000 + RANDOM % 50 * 20))
SRVLOG=$QA/lan-$NAME-server.log
rm -f "$QA"/lan-$NAME-*.log
python3 "$TOOLS/mkini.py" UT2004.ini QA-lan-$NAME-srv.ini URL.Port=$PORT ModesQA.QAWatch.QAForce=1 ModesQA.QAWatch.QAStep=5 \
  SDLDrv.SDLClient.StartupFullscreen=False
PIDS=()
start_x() { # display number
  if [ ! -e /tmp/.X11-unix/X$1 ]; then Xvfb :$1 -screen 0 800x600x24 >/dev/null 2>&1 & sleep 2; fi
}
if [ "$HOST" = listen ]; then
  start_x 90
  DISPLAY=:90 ./ut2004-bin "$URL?Listen" -ini=QA-lan-$NAME-srv.ini -log=../qa/lan-$NAME-server.log -nohomedir >/dev/null 2>&1 &
else
  ./ucc-bin server "$URL" -ini=QA-lan-$NAME-srv.ini -log=../qa/lan-$NAME-server.log -nohomedir >/dev/null 2>&1 &
fi
PIDS+=($!)
for i in $(seq 240); do grep -q "QA: MAPSTART" "$SRVLOG" 2>/dev/null && break; sleep 1; done
sleep 3
TARGET=127.0.0.1:$PORT
if [ "$MODE" = webrtc ]; then
  for i in $(seq 120); do grep -q "WebRTC on port" "$SRVLOG" && break; sleep 1; done
  DET=$(grep -o "WebRTC on port [0-9]*, fingerprint [0-9A-F:]*" "$SRVLOG" | head -1 | sed 's/WebRTC on port \([0-9]*\), fingerprint \(.*\)/\1,\2/')
  if [ -z "$DET" ]; then echo "$NAME: server has no WebRTC"; kill "${PIDS[@]}"; exit 1; fi
  TARGET="$TARGET?WebRTC=$DET"
fi
for c in $(seq "$CLIENTS"); do
  python3 "$TOOLS/mkini.py" UT2004.ini QA-lan-$NAME-c$c.ini URL.Port=$((PORT + 100 + c)) SDLDrv.SDLClient.StartupFullscreen=False \
    URL.Name=QAClient$c
  start_x $((90 + c))
  DISPLAY=:$((90 + c)) ./ut2004-bin "$TARGET" -ini=QA-lan-$NAME-c$c.ini -log=../qa/lan-$NAME-client$c.log -nohomedir >/dev/null 2>&1 &
  PIDS+=($!)
  sleep 5
done
END=$((SECONDS + SECS))
RESULT=timeout
while [ $SECONDS -lt $END ]; do
  sleep 5
  for p in "${PIDS[@]}"; do kill -0 "$p" 2>/dev/null || { RESULT="process $p exited"; break 2; }; done
  N=$(grep -c "QA: MAPSTART" "$SRVLOG")
  if [ "$N" -ge 2 ]; then
    OK=1
    for c in $(seq "$CLIENTS"); do
      [ "$(grep -c "Bringing Level" "$QA/lan-$NAME-client$c.log")" -ge 2 ] || OK=0
    done
    if [ $OK = 1 ]; then sleep 30; RESULT=nextmap; break; fi
  fi
done
kill "${PIDS[@]}" 2>/dev/null; sleep 5; kill -9 "${PIDS[@]}" 2>/dev/null
echo "== lan $NAME mode=$MODE host=$HOST result=$RESULT"
grep -h "QA: MAPSTART\|QA: MATCHEND\|WebRTC\|NetComeGo\|Signal: SIG\|Critical\|General protection" "$SRVLOG" | sed 's/^/  server: /' | head -30
for c in $(seq "$CLIENTS"); do
  grep -h "Browse:\|Bringing Level\|WebRTC\|Failed\|Critical\|Signal: SIG\|NetComeGo\|General protection\|ConnectionFailed\|Pending" "$QA/lan-$NAME-client$c.log" | grep -v "^Log: Browse: Entry" | sed "s/^/  client$c: /" | head -30
done
