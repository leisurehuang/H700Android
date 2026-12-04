#!/system/bin/sh
# ROC OS charge screen (issue #1, 2026-12-04): healthd's minui graphics never
# initialize in H700 charger boots (the process runs, its input/battery loops
# work, but fb0 is never opened), so this service draws the battery frame
# straight into fb0. The panel follows fb0 page0 live in charger boots
# (validated on an RG35XX Plus; byte order is BGRA, 640x480).
FB=/dev/graphics/fb0
DIR=/res/images/charger
last=-1
while true; do
    cap=$(cat /sys/class/power_supply/battery/capacity 2>/dev/null)
    case "$cap" in ''|*[!0-9]*) cap=0 ;; esac
    [ "$cap" -gt 100 ] && cap=100
    idx=$((cap * 6 / 101))
    if [ "$idx" != "$last" ]; then
        # repaint both fb pages; the panel follows page0 in charger boots
        gunzip -c "$DIR/charge_$idx.raw.gz" > "$FB"
        gunzip -c "$DIR/charge_$idx.raw.gz" > "$FB"
        last=$idx
    fi
    sleep 2
done
