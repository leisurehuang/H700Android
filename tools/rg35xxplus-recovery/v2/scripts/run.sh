#!/bin/sh
# run.sh - launch one recovery action in the background and track its status.
# The UI stays responsive and keeps reading /tmp/recovery.log while this runs.
LOG=/tmp/recovery.log

echo "[ui] >>> $*" >> "$LOG"
rm -f /tmp/recovery-done
echo "$$" > /tmp/recovery-running

"$@" >> "$LOG" 2>&1
rc=$?

echo "[ui] <<< rc=$rc $*" >> "$LOG"
rm -f /tmp/recovery-running
echo "$rc" > /tmp/recovery-done
