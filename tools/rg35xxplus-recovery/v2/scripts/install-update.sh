#!/bin/sh
# install-update.sh - update Android system (p5) + vendor (p6) from an update
# package on the boot card (TF1 /sdcard) or on the removable card (TF2).
#
# Supported packages:
#   * ZIP with system.img + vendor.img, optionally META/MANIFEST
#     (images may be Android sparse images; sparse is expanded on the fly)
#   * A folder with system.img + vendor.img (META/MANIFEST optional)
#
# The boot partition (p4) and userdata (p7) are never written.
#
# Search order: TF1 userdata /sdcard root, its Download/update/firmware/ROC_OS
# folders, then TF2 root.  The archive may have a top-level folder inside.

. /recovery/lib.sh
exec >>"$LOG" 2>&1
set -o pipefail

echo "=== update $(date) ==="

TMP=/tmp/update
PKG=
KIND=
ZIP=
SYS_MEMBER=
VEN_MEMBER=
MAN_MEMBER=
IMG_MODE=
IMG_SIZE=

cleanup() {
    sync
    mountpoint -q /mnt/tf1data 2>/dev/null && umount /mnt/tf1data 2>/dev/null
    mountpoint -q /mnt/tf2 2>/dev/null && umount /mnt/tf2 2>/dev/null
    rm -rf "$TMP"
}

die() {
    finish "UPDATE FAILED: $*"
    cleanup
    exit 1
}

# ---------------------------------------------------------------- package search
zip_has_images() {
    f=$1
    names=$(unzip -l "$f" 2>/dev/null | awk 'NR>3 {print $NF}')
    [ -n "$names" ] || return 1
    printf '%s\n' "$names" | grep -qiE '(^|/)system\.img$' || return 1
    printf '%s\n' "$names" | grep -qiE '(^|/)vendor\.img$' || return 1
    return 0
}

scan_zip() {
    f=$1
    [ -f "$f" ] || return 1
    names=$(unzip -l "$f" 2>/dev/null | awk 'NR>3 {print $NF}')
    [ -n "$names" ] || return 1

    sys=$(printf '%s\n' "$names" | grep -iE '(^|/)system\.img$' | head -n 1)
    ven=$(printf '%s\n' "$names" | grep -iE '(^|/)vendor\.img$' | head -n 1)
    [ -n "$sys" ] && [ -n "$ven" ] || return 1

    sysbase=${sys##*/}
    venbase=${ven##*/}
    sp=${sys%$sysbase}
    vp=${ven%$venbase}
    [ "$sp" = "$vp" ] || return 1

    SYS_MEMBER=$sys
    VEN_MEMBER=$ven
    MAN_MEMBER=$(printf '%s\n' "$names" | grep -iE '(^|/)META/MANIFEST$' | head -n 1)
    ZIP=$f
    KIND=zip
    return 0
}

scan_dir() {
    d=$1
    [ -d "$d" ] || return 1

    for n in roc-update.zip update.zip ROCOS.zip rocos.zip ROC_OS.zip firmware.zip; do
        [ -f "$d/$n" ] && scan_zip "$d/$n" && return 0
    done
    for f in "$d"/*.zip "$d"/*.ZIP; do
        [ -f "$f" ] || continue
        scan_zip "$f" && return 0
    done

    if [ -f "$d/system.img" ] && [ -f "$d/vendor.img" ]; then
        PKG=$d
        KIND=dir
        return 0
    fi
    for sub in ROC_OS roc-os rocos update UPDATE firmware Firmware roc-update; do
        if [ -f "$d/$sub/system.img" ] && [ -f "$d/$sub/vendor.img" ]; then
            PKG="$d/$sub"
            KIND=dir
            return 0
        fi
    done
    return 1
}

find_package() {
    for d in \
        /mnt/tf1data/media/0 \
        /mnt/tf1data/media/0/Download \
        /mnt/tf1data/media/0/update \
        /mnt/tf1data/media/0/UPDATE \
        /mnt/tf1data/media/0/firmware \
        /mnt/tf1data/media/0/Firmware \
        /mnt/tf1data/media/0/ROC_OS \
        /mnt/tf1data/media/0/roc-os \
        /mnt/tf1data/media \
        /mnt/tf1data/sdcard \
        /mnt/tf1data ; do
        scan_dir "$d" && return 0
    done

    if mount_tf2_quiet; then
        for d in /mnt/tf2 /mnt/tf2/update /mnt/tf2/UPDATE /mnt/tf2/firmware \
                 /mnt/tf2/Firmware /mnt/tf2/ROC_OS /mnt/tf2/roc-os; do
            scan_dir "$d" && return 0
        done
    fi
    return 1
}

# ---------------------------------------------------------------- image probing
probe_zip_member() {
    m=$1
    unzip -p "$ZIP" "$m" 2>/dev/null | dd bs=64 count=1 2>/dev/null > "$TMP/hdr" || true
    magic=$(od -An -tx1 -N4 "$TMP/hdr" 2>/dev/null | tr -d ' \n')
    if [ "$magic" = "3aff26ed" ]; then
        set -- $(od -An -tu4 -j 12 -N 8 "$TMP/hdr")
        IMG_MODE=sparse
        IMG_SIZE=$(( $1 * $2 ))
    else
        IMG_MODE=raw
        IMG_SIZE=$(unzip -l "$ZIP" "$m" 2>/dev/null | awk -v m="$m" 'NR>3 && $NF==m {print $1; exit}')
    fi
}

probe_file() {
    f=$1
    magic=$(od -An -tx1 -N4 "$f" 2>/dev/null | tr -d ' \n')
    if [ "$magic" = "3aff26ed" ]; then
        set -- $(od -An -tu4 -j 12 -N 8 "$f")
        IMG_MODE=sparse
        IMG_SIZE=$(( $1 * $2 ))
    else
        IMG_MODE=raw
        IMG_SIZE=$(wc -c < "$f")
    fi
}

check_partition() {
    label=$1
    dev=$2
    size=$3
    [ -n "$size" ] && [ "$size" -gt 0 ] 2>/dev/null || die "$label image size is unknown"
    pb=$(part_bytes "$dev")
    [ -n "$pb" ] && [ "$pb" -gt 0 ] 2>/dev/null || die "cannot read $label partition size"
    [ "$size" -le "$pb" ] || die "$label image is larger than its partition ($size > $pb bytes)"
    if [ "$size" -lt "$pb" ]; then
        log "WARNING: $label image is smaller than partition ($size < $pb bytes)"
    fi
}

check_zip_sha() {
    m=$1
    want=$2
    label=$3
    if [ -z "$want" ]; then
        log "No $label hash in manifest; checking archive CRC..."
        unzip -p "$ZIP" "$m" > /dev/null 2>&1 || die "$label archive CRC failed"
        log "$label archive CRC OK"
        return 0
    fi
    log "Verifying $label sha256 (this can take a minute)..."
    got=$(unzip -p "$ZIP" "$m" 2>/dev/null | sha256sum | awk '{print $1}')
    [ "$got" = "$want" ] || die "$label sha256 mismatch (got ${got:-empty})"
    log "$label sha256 OK"
}

check_file_sha() {
    f=$1
    want=$2
    label=$3
    if [ -z "$want" ]; then
        log "No $label hash in manifest; skipping hash check"
        return 0
    fi
    log "Verifying $label sha256 (this can take a minute)..."
    got=$(sha256sum "$f" 2>/dev/null | awk '{print $1}')
    [ "$got" = "$want" ] || die "$label sha256 mismatch (got ${got:-empty})"
    log "$label sha256 OK"
}

write_zip_member() {
    m=$1
    mode=$2
    dev=$3
    label=$4
    log "Writing $label -> $dev ($mode) ..."
    if [ "$mode" = sparse ]; then
        unzip -p "$ZIP" "$m" | /recovery/bin/simgstream | dd of="$dev" bs=4M conv=notrunc 2>/dev/null
    else
        unzip -p "$ZIP" "$m" | dd of="$dev" bs=4M conv=notrunc 2>/dev/null
    fi
}

write_file_image() {
    f=$1
    mode=$2
    dev=$3
    label=$4
    log "Writing $label -> $dev ($mode) ..."
    if [ "$mode" = sparse ]; then
        /recovery/bin/simgstream < "$f" | dd of="$dev" bs=4M conv=notrunc 2>/dev/null
    else
        dd if="$f" of="$dev" bs=4M conv=notrunc 2>/dev/null
    fi
}

mval() {
    [ -f "$TMP/MANIFEST" ] || return 0
    sed -n "s/^$1=//p" "$TMP/MANIFEST" | head -n 1
}

# ---------------------------------------------------------------- main flow
mkdir -p "$TMP"

TF1=$(tf1_dev) || die "TF1 not found"
SYS=$(syspart 5) || die "system partition (p5) not found"
VEN=$(syspart 6) || die "vendor partition (p6) not found"
DATA=$(syspart 7) || die "userdata partition (p7) not found"
log "TF1=$TF1 system=$SYS vendor=$VEN userdata=$DATA"

mkdir -p /mnt/tf1data
mountpoint -q /mnt/tf1data && umount /mnt/tf1data 2>/dev/null
if mount -t ext4 -o ro,noload "$DATA" /mnt/tf1data 2>/dev/null; then
    log "userdata mounted: $DATA (ro,noload)"
elif mount -t ext4 -o ro "$DATA" /mnt/tf1data 2>/dev/null; then
    log "userdata mounted: $DATA (ro)"
else
    die "cannot mount userdata $DATA"
fi

find_package || die "no update package found in /sdcard/ or on TF2"
log "package: $PKG"
[ "$KIND" = zip ] && log "archive: $ZIP" && log "system member: $SYS_MEMBER" && log "vendor member: $VEN_MEMBER"

if [ "$KIND" = zip ]; then
    if [ -n "$MAN_MEMBER" ]; then
        unzip -p "$ZIP" "$MAN_MEMBER" > "$TMP/MANIFEST" 2>/dev/null || die "cannot read $MAN_MEMBER"
    fi
elif [ -f "$PKG/META/MANIFEST" ]; then
    cp "$PKG/META/MANIFEST" "$TMP/MANIFEST" || die "cannot read $PKG/META/MANIFEST"
fi

FMT=$(mval format)
SYS_SHA=$(mval system_sparse_sha256)
VEN_SHA=$(mval vendor_sparse_sha256)
SYS_RAW=$(mval system_raw_bytes)
VEN_RAW=$(mval vendor_raw_bytes)

if [ -n "$FMT" ]; then
    [ "$FMT" = 1 ] || die "unsupported manifest format: $FMT"
    log "manifest: $(mval name) $(mval build_id)"
else
    log "MANIFEST not found: hash check skipped (zip CRC is still verified)"
fi

# --- probe both images before writing anything ---
if [ "$KIND" = zip ]; then
    probe_zip_member "$SYS_MEMBER"
    SYS_MODE=$IMG_MODE
    SYS_SIZE=$IMG_SIZE
    log "system.img: $SYS_MODE, $SYS_SIZE bytes"
    probe_zip_member "$VEN_MEMBER"
    VEN_MODE=$IMG_MODE
    VEN_SIZE=$IMG_SIZE
    log "vendor.img: $VEN_MODE, $VEN_SIZE bytes"
else
    probe_file "$PKG/system.img"
    SYS_MODE=$IMG_MODE
    SYS_SIZE=$IMG_SIZE
    log "system.img: $SYS_MODE, $SYS_SIZE bytes"
    probe_file "$PKG/vendor.img"
    VEN_MODE=$IMG_MODE
    VEN_SIZE=$IMG_SIZE
    log "vendor.img: $VEN_MODE, $VEN_SIZE bytes"
fi

[ -n "$SYS_SIZE" ] && [ "$SYS_SIZE" -gt 0 ] 2>/dev/null || die "cannot determine system.img size"
[ -n "$VEN_SIZE" ] && [ "$VEN_SIZE" -gt 0 ] 2>/dev/null || die "cannot determine vendor.img size"

if [ -n "$SYS_RAW" ] && [ "$SYS_RAW" != "$SYS_SIZE" ]; then
    die "system raw size mismatch (manifest $SYS_RAW, image $SYS_SIZE)"
fi
if [ -n "$VEN_RAW" ] && [ "$VEN_RAW" != "$VEN_SIZE" ]; then
    die "vendor raw size mismatch (manifest $VEN_RAW, image $VEN_SIZE)"
fi

check_partition system "$SYS" "$SYS_SIZE"
check_partition vendor "$VEN" "$VEN_SIZE"

# --- verify before touching the partitions ---
if [ "$KIND" = zip ]; then
    check_zip_sha "$SYS_MEMBER" "$SYS_SHA" "system"
    check_zip_sha "$VEN_MEMBER" "$VEN_SHA" "vendor"
else
    check_file_sha "$PKG/system.img" "$SYS_SHA" "system"
    check_file_sha "$PKG/vendor.img" "$VEN_SHA" "vendor"
fi

finish "Verified. Writing system + vendor..."
log "verification passed, writing partitions"

# vendor first, system second: a partial run is obvious and idempotent.
if [ "$KIND" = zip ]; then
    write_zip_member "$VEN_MEMBER" "$VEN_MODE" "$VEN" "vendor" || die "vendor write failed"
    write_zip_member "$SYS_MEMBER" "$SYS_MODE" "$SYS" "system" || die "system write failed"
else
    write_file_image "$PKG/vendor.img" "$VEN_MODE" "$VEN" "vendor" || die "vendor write failed"
    write_file_image "$PKG/system.img" "$SYS_MODE" "$SYS" "system" || die "system write failed"
fi

sync
log "sync done"
cleanup
finish "Update done. Reboot to Android."
