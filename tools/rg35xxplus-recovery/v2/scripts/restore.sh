#!/bin/sh
. /recovery/lib.sh
exec >>"$LOG" 2>&1
echo "=== restore $(date) ==="

TF1=$(tf1_dev)
if [ -z "$TF1" ]; then finish "TF1 not found"; exit 1; fi
mount_tf2 || exit 1

f=/mnt/tf2/restore.img.gz
if [ ! -f "$f" ]; then
    finish "Put TF2/restore.img.gz first (explicit name)"
    umount /mnt/tf2
    exit 1
fi

echo "Restoring $f -> $TF1"
if gunzip -c "$f" | dd of="$TF1" bs=4M conv=notrunc 2>/dev/null; then
    sync
    umount /mnt/tf2
    finish "Restore done. Reboot now."
else
    finish "Restore FAILED (see /tmp/recovery.log)"
fi
