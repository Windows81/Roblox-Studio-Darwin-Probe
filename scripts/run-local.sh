#!/usr/bin/env bash
# Run the Darwin probe on a Mac you do not administer.
#
# Everything happens in the user's home directory: the bundle is unpacked
# there, re-signed there, and run from there.  No administrator password is
# needed and /Applications is never touched.
#
# Usage:
#   run-local.sh <RobloxStudioApp.zip>
#
# The zip is the file served at
#   http://setup.rbxcdn.com/mac/arm64/version-<hash>-RobloxStudioApp.zip
#
# Results:
#   $WORK/probe.log     the recorded calls
#   $WORK/studio.log    Studio's own output
set -euo pipefail

if [ $# -ne 1 ]; then
  echo "usage: $(basename "$0") <RobloxStudioApp.zip>" >&2
  exit 64
fi

ZIP=$1
[ -f "$ZIP" ] || { echo "$(basename "$0"): no such file: $ZIP" >&2; exit 1; }

HERE=$(cd "$(dirname "$0")/.." && pwd)
WORK=${WORK:-$HOME/StudioProbe}
mkdir -p "$WORK"
cd "$WORK"

echo "work directory: $WORK"
rm -rf Studio.app
unzip -q -o "$ZIP" -d unpack
APP=$(find unpack -maxdepth 2 -name '*.app' -type d | head -1)
[ -n "$APP" ] || { echo "$(basename "$0"): no .app found in $ZIP" >&2; exit 1; }
mv "$APP" Studio.app

clang -dynamiclib -O2 -o probe.dylib "$HERE/probe/interpose.c"
codesign --force --deep --sign - \
  --entitlements "$HERE/probe/probe.entitlements" Studio.app

export DYLD_INSERT_LIBRARIES="$WORK/probe.dylib"
rm -f "$WORK/probe.log"
PROBE_LOG=/tmp/studio-darwin-probe.log
rm -f "$PROBE_LOG"

echo "starting Studio; the log is $PROBE_LOG"
Studio.app/Contents/MacOS/RobloxStudio > "$WORK/studio.log" 2>&1 &
APP_PID=$!
sleep "${SECONDS_TO_RUN:-90}"
if kill -0 "$APP_PID" 2>/dev/null; then
  echo "Studio still running after ${SECONDS_TO_RUN:-90} s; stopping it"
  sample "$APP_PID" 3 -file "$WORK/sample.txt" 2>/dev/null || true
  kill -TERM "$APP_PID" 2>/dev/null || true
  sleep 3
  kill -KILL "$APP_PID" 2>/dev/null || true
else
  echo "Studio exited early"
fi

cp "$PROBE_LOG" "$WORK/probe.log" 2>/dev/null || : 
echo "--- probe log ---"
head -40 "$WORK/probe.log" 2>/dev/null || echo "(no probe log; interposition was refused)"
echo "--- Studio output ---"
head -20 "$WORK/studio.log" 2>/dev/null || true
