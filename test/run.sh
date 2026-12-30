#!/bin/sh
# Pulls the safety logic out of the firmware and tests it on this computer.
set -e
cd "$(dirname "$0")"
T=$(mktemp -d)
sed -n '/===CORE-BEGIN/,/===CORE-END/p' ../simulation/sketch.ino > "$T/core.h"
g++ -O2 -Wall -I"$T" core_test.cpp -o "$T/t"
"$T/t"
