#!/bin/sh
. /recovery/lib.sh
exec >>"$LOG" 2>&1
echo "=== backup $(date) ==="

TF1=$(tf1_dev)
if [ -z "$TF1" ]; then finish "TF1 not found"; exit 1; fi
mount_tf2 || exit 1

size=$(card_bytes "$TF1")
free=$(df -k /mnt/tf2 | awk 'NR==2 {print $4}')
echo "TF1=$TF1 bytes=$size TF2_free=${free}K"
if [ -z "$free" ]; then finish "Cannot read TF2 free space"; exit 1; fi
if [ "$size" -gt $((free * 1024)) ]; then
    finish "Not enough free space on TF2 (need ~$((size / 1048576)) MiB)"
    exit 1
fi

name="/mnt/tf2/tf1-$(date +%Y%m%d-%H%M%S).img.gz"
echo "Writing $name"
if dd if="$TF1" bs=4M 2>/dev/null | gzip -1 > "$name"; then
    sync
    umount /mnt/tf2
    finish "Backup done: ${name##*/}"
else
    rm -f "$name"
    finish "Backup FAILED (see /tmp/recovery.log)"
fi
