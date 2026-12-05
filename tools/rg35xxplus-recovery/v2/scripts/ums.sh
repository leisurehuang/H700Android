#!/bin/sh
. /recovery/lib.sh
exec >>"$LOG" 2>&1
echo "=== ums $(date) ==="

TF1=$(tf1_dev)
if [ -z "$TF1" ]; then finish "TF1 not found"; exit 1; fi

for r in $(find /sys/devices -name otg_role 2>/dev/null); do
    echo usb_device > "$r" 2>/dev/null
done

mkdir -p /sys/kernel/config
if ! mountpoint -q /sys/kernel/config; then
    mount -t configfs none /sys/kernel/config 2>/dev/null
fi
G=/sys/kernel/config/usb_gadget/roc
if [ -d "$G" ]; then
    finish "USB storage already active"
    exit 0
fi

mkdir -p "$G" || { finish "configfs gadget unavailable"; exit 1; }
echo 0x1d6b > "$G/idVendor"
echo 0x0104 > "$G/idProduct"
mkdir -p "$G/strings/0x409"
echo "ROC" > "$G/strings/0x409/manufacturer"
echo "ROCOS RECOVERY v2" > "$G/strings/0x409/product"
echo "0123456789" > "$G/strings/0x409/serialnumber"
mkdir -p "$G/configs/c.1/strings/0x409"
echo "mass storage" > "$G/configs/c.1/strings/0x409/configuration"
mkdir -p "$G/functions/mass_storage.0"
echo "$TF1" > "$G/functions/mass_storage.0/lun.0/file"
echo 1 > "$G/functions/mass_storage.0/lun.0/removable"
echo 0 > "$G/functions/mass_storage.0/lun.0/ro"
(
    cd "$G" || exit 1
    ln -s functions/mass_storage.0 configs/c.1/mass_storage.0 2>/dev/null
)

UDC=$(ls /sys/class/udc 2>/dev/null | head -1)
if [ -z "$UDC" ]; then
    finish "No USB device controller found"
    exit 1
fi
echo "$UDC" > "$G/UDC" || { finish "Could not bind UDC $UDC"; exit 1; }
finish "USB storage active: TF1 on $UDC"
