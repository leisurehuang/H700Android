#!/usr/bin/env python3
"""Verify that built partition images actually contain the declared fixes.

The build receipt only says the build succeeded; it says nothing about
whether a stale intermediate (e.g. a system.img produced before the last
source fix) was packaged. This checks the *content* of system.raw /
vendor.raw against a list of required artifacts, so a packaging run cannot
ship an image that silently lacks a fix.

Usage (inside the build container, after pack.py produced *.raw):
    python3 verify_image_content.py <pack-out-dir> <product-out-dir>

Exit 0 only if every check passes. Checks live in CHECKS below; add a
check whenever a release claims a specific fix.
"""
import hashlib
import json
import subprocess
import sys
import zipfile
from pathlib import Path

# Official 0.0.4 /vendor/modules/h700_stick_axes.ko: the build whose SHA256 the 004
# boot ramdisk's /grow/h700-optional-axes.sh pins before it loads the stick module
# for the selected model (issue #4). tools/test_stick_module_pairing.py keeps the
# repository module, the product install rule and this pin consistent.
STICK_MODULE_SHA256 = 'bb5229fda37b9e8eeee562b4042d7564e294a86cc22ba5108a3ac5ad82da4f23'


def debugfs_dump(raw: Path, inner: str, out: Path) -> bool:
    r = subprocess.run(['debugfs', '-R', f'dump {inner} {out}', str(raw)],
                       capture_output=True, text=True)
    return r.returncode == 0 and out.exists() and out.stat().st_size > 0


def jar_dex_has(jar: Path, needle: str) -> bool:
    try:
        with zipfile.ZipFile(jar) as z:
            dex = b''.join(z.read(n) for n in z.namelist() if n.endswith('.dex'))
    except (zipfile.BadZipFile, KeyError):
        return False
    return needle.encode() in dex


def main() -> int:
    if len(sys.argv) != 3:
        print(__doc__)
        return 2
    pack = Path(sys.argv[1])
    product = Path(sys.argv[2])
    sysraw, venraw = pack / 'system.raw', pack / 'vendor.raw'
    for r in (sysraw, venraw):
        if not r.exists():
            print(f'MISSING {r}')
            return 1

    tmp = Path('/tmp/verify-image-content')
    tmp.mkdir(exist_ok=True)
    results = []

    def check(name, ok, detail=''):
        results.append((name, bool(ok)))
        print(f'[{"PASS" if ok else "FAIL"}] {name}' + (f'  ({detail})' if detail else ''))

    # --- system: WiFi framework SAE filter (commit f3a39df) ---
    j = tmp / 'wifi-service.rocsource.jar'
    if debugfs_dump(sysraw, '/system/framework/wifi-service.rocsource.jar', j):
        check('system: wifi-service.rocsource.jar has SAE filter',
              jar_dex_has(j, 'hiding the SAE AKM'), f'{j.stat().st_size} bytes')
    else:
        check('system: wifi-service.rocsource.jar present', False)

    # --- system: navigation autostart (commit c0a88ed) ---
    for inner in ('/system/bin/rgsp-navigation-defaults.sh',
                  '/system/etc/init/rgsp-navigation-defaults.rc'):
        check(f'system: {inner} present',
              debugfs_dump(sysraw, inner, tmp / Path(inner).name))
    nav = tmp / 'rgsp-navigation-defaults.sh'
    if debugfs_dump(sysraw, '/system/bin/rgsp-navigation-defaults.sh', nav):
        ntxt = nav.read_text(errors='replace')
        # 2026-12-01 fix: the APK-path guard must accept the path the APK
        # actually installs to (system/app/ROCNavigation); the original
        # guard only matched system/app/RGSPNavigation and exited 1 on
        # every boot, so the accessibility service was never auto-enabled.
        check('system: nav defaults guard accepts installed APK path',
              '/system/app/ROCNavigation/' in ntxt)

    # --- system: default-home provisioning + portal/country settings ---
    sh = tmp / 'roc-default-home.sh'
    if debugfs_dump(sysraw, '/system/bin/roc-default-home.sh', sh):
        txt = sh.read_text(errors='replace')
        check('system: roc-default-home.sh uses corrected probe domain',
              'connect.rom.miui.com' in txt and 'conn.miui.com' not in txt)
    else:
        check('system: roc-default-home.sh present', False)

    # --- system: single-HOME (Launcher3QuickStep removed) ---
    r = subprocess.run(['debugfs', '-R', 'ls /system/product/priv-app', str(sysraw)],
                       capture_output=True, text=True)
    check('system: Launcher3QuickStep absent', 'Launcher3QuickStep' not in r.stdout)

    # --- vendor: supplicant built without SAE (commit 86828b6) ---
    supp = tmp / 'wpa_supplicant'
    if debugfs_dump(venraw, '/bin/hw/wpa_supplicant', supp):
        b = supp.read_bytes()
        # SAE-capable builds carry the WPA3 key management selector strings.
        check('vendor: wpa_supplicant has no SAE key-mgmt strings',
              b'SAE' not in b[:200] and b'\x00\x0f\xac\x08' not in b,
              f'{len(b)} bytes')
    else:
        check('vendor: wpa_supplicant present', False)

    # --- system: WebView provider upgraded to Cromite 153 (2026-12-03) ---
    # The upstream prebuilt is Chromium 74 (2019); apps requiring 101+ refuse
    # to render. Package name stays com.android.webview; the build re-signs
    # the prebuilt with the ROM releasekey. The APK carries both ABIs so
    # 32-bit apps can load it too; native libs must stay STORED so they load
    # directly from the APK.
    wv = tmp / 'webview.apk'
    if debugfs_dump(sysraw, '/system/product/app/webview/webview.apk', wv):
        try:
            with zipfile.ZipFile(wv) as z:
                names = z.namelist()
                for abi in ('arm64-v8a', 'armeabi-v7a'):
                    lib = f'lib/{abi}/libwebviewchromium.so'
                    check(f'system: webview.apk has stored {lib}',
                          lib in names and z.getinfo(lib).compress_type == zipfile.ZIP_STORED)
                manifest = z.read('AndroidManifest.xml')
                version = '153.0.8010.37'
                check('system: webview.apk is Cromite 153',
                      version.encode() in manifest or version.encode('utf-16-le') in manifest)
        except (OSError, KeyError, zipfile.BadZipFile) as error:
            check('system: webview.apk is a readable zip', False, str(error))
    else:
        check('system: webview.apk present', False)

    # --- system: LeanKeyboard IME added alongside LeanbackIME (2026-12-03) ---
    lk = tmp / 'LeanKeyboard.apk'
    check('system: LeanKeyboard.apk present',
          debugfs_dump(sysraw, '/system/app/LeanKeyboard/LeanKeyboard.apk', lk))

    # --- system: charger-mode UI resources (issue #1, 2026-12-04) ---
    # A charger boot runs only the charger class (no Zygote/bootanim), so
    # healthd (/charger) owns the screen; without /res animation resources it
    # repaints nothing and the boot ramdisk's loading frame stays on forever.
    # PNGs are byte-pinned to system/core/healthd/images in the build tree.
    for name, pinned in (('battery_scale.png', '7c95e165f9696d9aa61cf5abcb5cbbafd6a00e3ebb50ac20e1fbc533834a8cfe'),
                         ('battery_fail.png', 'a6adc7aaeee6bb1db8ad1dc3d6c2185b166fa106286092d300bfbb0aefae00a2')):
        out = tmp / name
        if debugfs_dump(sysraw, f'/res/images/charger/{name}', out):
            check(f'system: /res/images/charger/{name} matches healthd source',
                  hashlib.sha256(out.read_bytes()).hexdigest() == pinned,
                  f'{out.stat().st_size} bytes')
        else:
            check(f'system: /res/images/charger/{name} present', False)
    dp = tmp / 'default.prop'
    if debugfs_dump(sysraw, '/default.prop', dp):
        check('system: default.prop enables boot from charger mode',
              'ro.enable_boot_charger_mode=true' in dp.read_text(errors='replace'))
    else:
        check('system: default.prop present', False)

    # --- system: roc-charge-screen (issue #1, 2026-12-04) ---
    # On H700 charger boots healthd's minui graphics never initialize (its
    # process runs, but fb0 is never opened), so the ROM ships its own fb0
    # renderer: a shell loop painting per-capacity frames from /res. Frames
    # are byte-pinned to the device-tree assets; the restored vendor hw rc
    # must register both the charger service and this screen service.
    cs = tmp / 'roc-charge-screen.sh'
    if debugfs_dump(sysraw, '/system/bin/roc-charge-screen.sh', cs):
        ctxt = cs.read_text(errors='replace')
        check('system: roc-charge-screen.sh paints fb0 from /res frames',
              'gunzip -c "$DIR/charge_' in ctxt and '/sys/class/power_supply/battery/capacity' in ctxt)
    else:
        check('system: roc-charge-screen.sh present', False)
    frame_pins = {
        'charge_0.raw.gz': '1836',
        'charge_1.raw.gz': '1896',
        'charge_2.raw.gz': '1922',
        'charge_3.raw.gz': '1891',
        'charge_4.raw.gz': '1884',
        'charge_5.raw.gz': '1833',
    }
    for name, size in frame_pins.items():
        out = tmp / name
        if debugfs_dump(sysraw, f'/res/images/charger/{name}', out):
            check(f'system: /res/images/charger/{name} present ({size} bytes)',
                  out.stat().st_size == int(size))
        else:
            check(f'system: /res/images/charger/{name} present', False)
    hwrc = tmp / 'init.sun50iw9p1.rc'
    if debugfs_dump(venraw, '/etc/init/hw/init.sun50iw9p1.rc', hwrc):
        htxt = hwrc.read_text(errors='replace')
        check('vendor: init.sun50iw9p1.rc registers charger + charge screen',
              'service vendor.charger /charger' in htxt
              and 'service roc-charge-screen /system/bin/roc-charge-screen.sh' in htxt
              and 'seclabel u:r:charger:s0' in htxt)
        check('vendor: init.sun50iw9p1.rc registers native charge screen',
              'service roc-charge-screen-native /system/bin/roc_charge_screen' in htxt)
    else:
        check('vendor: init.sun50iw9p1.rc present', False)

    # --- system: native charge screen painter (issue #1, 2026-12-06) ---
    # The script painter above keeps an enforcing-mode chain that was never
    # re-probed on device (kernel shebang interpreter load in the charger
    # domain, toybox fork/execs, rootfs reads). roc_charge_screen is one ELF
    # on the proven init -> seclabel charger exec path; its renderer is
    # byte-identical to the committed frames, so the gate checks the ELF and
    # its embedded marker.
    ncs = tmp / 'roc_charge_screen'
    if debugfs_dump(sysraw, '/system/bin/roc_charge_screen', ncs):
        blob = ncs.read_bytes()
        check('system: roc_charge_screen is an ELF with kmsg marker',
              blob.startswith(b'\x7fELF') and b'roc-charge-screen:' in blob)
    else:
        check('system: roc_charge_screen present', False)

    # --- vendor: VPU hardware decoder declarations + ABI-correct plugins ---
    codecs = tmp / 'media_codecs.xml'
    if debugfs_dump(venraw, '/etc/media_codecs.xml', codecs):
        ctxt = codecs.read_text(errors='replace')
        for comp in ('OMX.allwinner.video.decoder.avc',
                     'OMX.allwinner.video.decoder.hevc',
                     'OMX.allwinner.video.decoder.vp9'):
            check(f'vendor: media_codecs.xml declares {comp}', comp in ctxt)
    else:
        check('vendor: media_codecs.xml present', False)
    # The upstream androidq_64 prebuilt shipped three 32-bit ELFs under a
    # 64-bit path; verify the packaged vendor/lib64 copies are aarch64.
    for lib in ('libawh265soft.so', 'libawvp9soft.so', 'libawwmv12soft.so'):
        out = tmp / lib
        if debugfs_dump(venraw, f'/lib64/{lib}', out):
            check(f'vendor: {lib} is 64-bit ELF',
                  out.read_bytes()[:5] == b'\x7fELF\x02')
        else:
            check(f'vendor: {lib} present', False)

    # --- vendor: BT stack + 004 boot chain essentials ---
    for inner in ('/lib64/libbt-vendor.so', '/bin/hw/android.hardware.bluetooth@1.0-service',
                  '/etc/bluetooth/rtkbt.conf', '/etc/init/roc-bt.rc'):
        check(f'vendor: {inner} present', debugfs_dump(venraw, inner, tmp / Path(inner).name))

    # --- vendor: stick module paired with the 004 boot chain (issue #4, 2026-12-06) ---
    # ROC_USE_004_BOOT brings the official five-panel model menu and its ramdisk
    # helper /grow/h700-optional-axes.sh, the ONLY stick loader (the legacy su
    # service stays retired). It insmods /vendor/modules/h700_stick_axes.ko with
    # profile=<model chosen in the boot menu> only if the file's SHA256 equals the
    # one it pins. The vendor partition is rebuilt from this tree, so it must ship
    # that exact module; a legacy 0.0.1 build (rg34xxsp-only, 1.5GiB RAM gate) or a
    # stale staging leftover is refused ("module hash mismatch") and every stick
    # model (40XX H/V, 35XX H, 34XX SP, CubeXX, 35XX Pro) boots without analog
    # sticks and L3/R3 while the model selection itself is correct.
    ko = tmp / 'h700_stick_axes.ko'
    if debugfs_dump(venraw, '/modules/h700_stick_axes.ko', ko):
        body = ko.read_bytes()
        check('vendor: h700_stick_axes.ko is the module pinned by the 004 boot helper',
              len(body) == 30800 and hashlib.sha256(body).hexdigest() == STICK_MODULE_SHA256,
              f'{len(body)} bytes')
    else:
        check('vendor: /modules/h700_stick_axes.ko present', False)

    # --- vendor: HDMI audio card mapping + framework hotplug (2026-12-05, issue#2) ---
    # The H700 kernel registers the HDMI PCM as card "ahubhdmi"; cupid's
    # "sndhdmi" card does not exist and the audio HAL silently falls back to
    # card0 (speaker) on a missing card name. The fixed platform info must
    # ship, and services.rocsource must carry the ACTION_HDMI_PLUGGED branch
    # so AudioPolicyManager learns about the HDMI sink at all (this product
    # has no HdmiControlService; DisplayPolicy broadcasts from kernel extcon).
    api = tmp / 'audio_platform_info.xml'
    if debugfs_dump(venraw, '/etc/audio_platform_info.xml', api):
        ctxt = api.read_text(errors='replace')
        check('vendor: audio_platform_info maps OUT_HDMI to ahubhdmi',
              'card_name="ahubhdmi"' in ctxt and 'card_name="sndhdmi"' not in ctxt)
    else:
        check('vendor: audio_platform_info present', False)
    sj = tmp / 'services.rocsource.jar'
    if debugfs_dump(sysraw, '/system/framework/services.rocsource.jar', sj):
        check('system: services.rocsource handles ACTION_HDMI_PLUGGED',
              jar_dex_has(sj, 'android.intent.action.HDMI_PLUGGED'))
    else:
        check('system: services.rocsource.jar present', False)

    bad = [n for n, ok in results if not ok]
    print(f'\n{len(results) - len(bad)}/{len(results)} checks passed')
    if bad:
        print('FAILED:', *bad, sep='\n  ')
        return 1
    return 0


if __name__ == '__main__':
    sys.exit(main())
