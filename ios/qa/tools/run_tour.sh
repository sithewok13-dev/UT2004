#!/bin/sh
# Runs the Linux client on an Autotest script under Xvfb and keeps the log.
#   run_tour.sh <script.txt> <out.log> [timeout seconds] [binary dir]
# Environment: DISPLAY (default :9, an Xvfb is started if none answers), NODXT=1 to hide the
# S3TC extensions from Mesa so every DXT texture is decompressed to RGBA (a GPU without BC).
set -e
SCRIPT=$(readlink -f "$1"); OUT=$(readlink -f "$2"); LIMIT=${3:-14400}
BIN=${4:-$(dirname "$0")/../../../build/linux64/System}
export DISPLAY=${DISPLAY:-:9}
xdpyinfo >/dev/null 2>&1 || { Xvfb "$DISPLAY" -screen 0 1280x720x24 >/dev/null 2>&1 & sleep 2; }
export ALSOFT_DRIVERS=${ALSOFT_DRIVERS:-null}
[ "$NODXT" = 1 ] && export MESA_EXTENSION_OVERRIDE="-GL_EXT_texture_compression_s3tc -GL_EXT_texture_compression_dxt1 -GL_ANGLE_texture_compression_dxt3 -GL_ANGLE_texture_compression_dxt5"
cd "$BIN"
UT2004_AUTOTEST="$SCRIPT" timeout "$LIMIT" ./ut2004-bin > "$OUT.stdout" 2>&1 || echo "exit $?" >> "$OUT.stdout"
cp ~/.ut2004/System/UT2004.log "$OUT"
