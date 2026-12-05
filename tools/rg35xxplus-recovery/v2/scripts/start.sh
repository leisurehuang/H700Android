#!/bin/sh
export PATH=/recovery/bin:/bin:/sbin:/usr/bin:/usr/sbin

mount -t proc proc /proc 2>/dev/null
mount -t sysfs sys /sys 2>/dev/null
mount -t devtmpfs dev /dev 2>/dev/null
mkdir -p /mnt/tf1 /mnt/tf2 /mnt/tf1data /tmp

if [ -w /sys/class/graphics/fb0/blank ]; then
    echo 0 > /sys/class/graphics/fb0/blank 2>/dev/null
fi

# OTG port (usbc0) shares power with charging; force host for the mouse.
for r in $(find /sys/devices -name otg_role 2>/dev/null); do
    echo usb_host > "$r" 2>/dev/null
done

rm -f /tmp/recovery-running /tmp/recovery-done

mouse=""
i=0
while [ "$i" -lt 3 ]; do
    mouse=$(awk '/^H: Handlers=/ && /mouse/ {for (j=1; j<=NF; j++) if ($j ~ /^event/) print "/dev/input/"$j}' /proc/bus/input/devices | head -1)
    [ -n "$mouse" ] && break
    sleep 1
    i=$((i + 1))
done

echo "[recovery] start mouse=${mouse:-none}" >> /tmp/recovery.log
while :; do
    /recovery/bin/recovery-ui "$mouse"
    echo "[recovery] ui exited rc=$?" >> /tmp/recovery.log
    sleep 1
done
