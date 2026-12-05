#!/bin/sh
. /recovery/lib.sh
exec >>"$LOG" 2>&1
echo "=== poweroff $(date) ==="
finish "Power off..."
sync
poweroff -f
