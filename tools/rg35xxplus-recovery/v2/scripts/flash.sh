#!/bin/sh
. /recovery/lib.sh
exec >>"$LOG" 2>&1
echo "=== flash $(date) ==="

TF1=$(tf1_dev)
if [ -z "$TF1" ]; then finish "TF1 not found"; exit 1; fi
mount_tf2 || exit 1

src=
if [ -f /mnt/tf2/card.img.gz ]; then
    src=/mnt/tf2/card.img.gz
    mode=gz
elif [ -f /mnt/tf2/card.img ]; then
    src=/mnt/tf2/card.img
    mode=raw
else
    finish "Put TF2/card.img or card.img.gz first"
    umount /mnt/tf2
    exit 1
fi

echo "Flashing $src -> $TF1"
if [ "$mode" = gz ]; then
    ok=$(gunzip -c "$src" | dd of="$TF1" bs=4M conv=notrunc 2>/dev/null; echo $?)
else
    ok=$(dd if="$src" of="$TF1" bs=4M conv=notrunc 2>/dev/null; echo $?)
fi
if [ "$ok" = 0 ]; then
    sync
    umount /mnt/tf2
    finish "Flash done. Reboot now."
else
    finish "Flash FAILED (see /tmp/recovery.log)"
fi
