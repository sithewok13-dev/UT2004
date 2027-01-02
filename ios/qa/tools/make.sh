#!/bin/sh
# Compiles the ModesQA watcher package into build/Scripts (never shipped, never committed).
# Run from anywhere; needs a Linux build in build/linux64 and the content linked next to System.
set -e
ROOT=$(cd "$(dirname "$0")/../../.." && pwd)
SYS=$ROOT/build/linux64/System
cd "$SYS"
rm -f ../../Scripts/ModesQA.u
sed 's/^EditPackages=AssaultBP$/EditPackages=AssaultBP\nEditPackages=ModesQA/' UT2004.ini > QAMake.ini
./ucc-bin make -NOH -SOURCE=../../../ios/qa/tools -INI=QAMake.ini -nohomedir | grep -E "error|warning|Error|Warning|Success" 
