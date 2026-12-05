#!/bin/sh
LOG=/tmp/recovery.log

log() { echo "[recovery] $*" >> "$LOG"; }
finish() { echo "$*" > /tmp/recovery-last; echo "[recovery] $*" >> "$LOG"; }
msg() { echo "$*" >> "$LOG"; }

tf1_dev() {
    for s in /sys/class/block/mmcblk*; do
        [ -e "$s" ] || continue
        case "$(readlink -f "$s")" in
            */sdc0/mmc_host/*/block/mmcblk*) echo "/dev/${s##*/}"; return 0;;
        esac
    done
    return 1
}

tf2_dev() {
    t=$(tf1_dev) || return 1
    t=${t##*/}
    for s in /sys/class/block/mmcblk*; do
        n=${s##*/}
        case "$n" in
            mmcblk[0-9]|mmcblk[0-9][0-9]) ;;
            *) continue;;
        esac
        [ "$n" = "$t" ] && continue
        case "$(readlink -f "$s")" in
            */sdc0/mmc_host/*) continue;;
        esac
        echo "/dev/$n"
        return 0
    done
    return 1
}

first_part() {
    d=$1
    if [ -b "${d}p1" ]; then echo "${d}p1"
    elif [ -b "$d" ]; then echo "$d"
    fi
}

mount_tf2() {
    d=$(tf2_dev)
    if [ -z "$d" ]; then finish "TF2 not found"; return 1; fi
    p=$(first_part "$d")
    if [ -z "$p" ]; then finish "TF2 has no usable partition"; return 1; fi
    mkdir -p /mnt/tf2
    if mountpoint -q /mnt/tf2; then umount /mnt/tf2; fi
    for fs in vfat exfat ext4 ext2 ntfs; do
        if mount -t "$fs" "$p" /mnt/tf2 2>/dev/null; then
            log "TF2 mounted: $p ($fs)"
            return 0
        fi
    done
    finish "Cannot mount TF2 ($p)"
    return 1
}

# Same as mount_tf2, but without touching the status line. Used while looking
# for an update package: a missing TF2 must not look like an update failure.
mount_tf2_quiet() {
    d=$(tf2_dev) || return 1
    p=$(first_part "$d") || return 1
    mkdir -p /mnt/tf2
    mountpoint -q /mnt/tf2 && umount /mnt/tf2 2>/dev/null
    for fs in vfat exfat ext4 ext2 ntfs; do
        if mount -t "$fs" "$p" /mnt/tf2 2>/dev/null; then
            log "TF2 mounted: $p ($fs)"
            return 0
        fi
    done
    return 1
}

syspart() {
    # Nth GPT partition of TF1 (the card the device boots from).
    t=$(tf1_dev) || return 1
    p="${t}p$1"
    [ -b "$p" ] || p="$t$1"
    [ -b "$p" ] && { echo "$p"; return 0; }
    return 1
}

card_bytes() {
    sectors=$(cat "/sys/class/block/${1##*/}/size" 2>/dev/null)
    [ -n "$sectors" ] || { echo 0; return; }
    echo $((sectors * 512))
}

part_bytes() {
    card_bytes "$1"
}

human_mib() {
    # bytes -> "N MiB" (integer, rounded down)
    echo $(($1 / 1048576))
}
