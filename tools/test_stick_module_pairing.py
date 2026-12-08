#!/usr/bin/env python3
"""Host pairing test for the vendor stick module and the 004 boot chain (issue #4).

The first-boot model menu persists the chosen model in the TF1 environment and
hands it to the kernel as androidboot.roc_model / androidboot.roc_sticks. The
0.0.4 boot ramdisk's /grow/h700-optional-axes.sh is the only stick loader: it
insmods /vendor/modules/h700_stick_axes.ko profile=<model> only if the file's
SHA256 equals the one it pins. The vendor partition is rebuilt from this
repository, so four things must stay consistent. This test checks them on any
POSIX host; it needs no Android tree, kernel build, device or image:

  1. module     - the committed module is the official 0.0.4 build the helper
                  pins (SHA256 shared with the content gate) and a usable AArch64
                  4.9.170 module;
  2. install    - the product makefile parses under GNU make and installs exactly
                  that file as vendor/modules/h700_stick_axes.ko;
  3. manifest   - source-manifest.json binds the module, its ABI receipt and the
                  makefile to the committed bytes, and validates as a whole;
  4. behaviour  - the shipped helper text (derived from tools/memory_swap_v1 by
                  the documented pin swap, bound to the release boot images by
                  SHA256) accepts the module and loads it with the selected model
                  for every stick model, stays neutral for stick-less models and
                  refuses any other module bytes.

Run:  python3 tools/test_stick_module_pairing.py
"""

from __future__ import annotations

import hashlib
import json
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(REPO / "tools/public_build"))
sys.path.insert(0, str(REPO / "tools/boot_selector"))
import validate_manifest  # noqa: E402
import verify_image_content as gate  # noqa: E402
from reference_model import MODEL_CATALOG  # noqa: E402

MODULE = REPO / "android/h700-android10/device/roc/rgsp/input/prebuilt/h700_stick_axes.ko"
ABI_RECEIPT = MODULE.with_name("kernel-abi.json")
MAKEFILE = REPO / "build-support/public/overlay/device/roc/roc_os_release_candidate/roc_os_release_candidate.mk"
MANIFEST = REPO / "build-support/public/source-manifest.json"
KERNEL_BINDING = REPO / "docs/baselines/roc-os-h700-stick-adc-control-test11-20261117/kernel_binding.json"
HELPER_SOURCE = REPO / "tools/memory_swap_v1/h700_optional_axes.sh"
MODULE_TREE_PATH = "device/roc/rgsp/input/prebuilt/h700_stick_axes.ko"
MODULE_VENDOR_PATH = "/vendor/modules/h700_stick_axes.ko"
KERNEL = "4.9.170"
# Official 0.0.4 /vendor/modules/h700_stick_axes.ko; the content gate must pin the same build.
MODULE_SHA256 = "bb5229fda37b9e8eeee562b4042d7564e294a86cc22ba5108a3ac5ad82da4f23"
# Kernel component inside the release boot images (read from the packed cards);
# upstream's Test11 binding covers it as the Test8/Test9 card kernel.
RELEASE_KERNEL_SHA256 = "62c4feb1650f1c311e79ebfe75a979bac89f3da77f1ab6e46ad46a8924fdb6e6"
# The published helper pins the Test9 module; the release helper differs only in
# the pin (tools/input_profiles/stick_recovery_build_v2/prepare_loaders.py).
HELPER_SOURCE_PIN = "5a017572b601ac8ae70216852cce3763428d5fa5793c4767812c8caf7b2d0deb"
# /grow/h700-optional-axes.sh inside the release boot images (boot-fixed.img,
# boot-fixed-v2.img and their 0.0.4 parent), read from the packed cards.
SHIPPED_HELPER_SHA256 = "6188e45dbca5d7c9d2648d891f6d3e91d09f1e0f7efba0d11d221bd4ac6fe002"

FAILURES = 0
CHECKS = 0


def check(ok: bool, what: str, detail: str = "") -> bool:
    global FAILURES, CHECKS
    CHECKS += 1
    if not ok:
        FAILURES += 1
    print(f'{"ok" if ok else "FAIL"}: {what}' + (f"  ({detail})" if detail else ""))
    return bool(ok)


def sha256(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def modinfo(data: bytes) -> dict:
    """Read .modinfo from a little-endian ELF64 relocatable object."""
    if data[:6] != b"\x7fELF\x02\x01":
        return {}
    section_offset = struct.unpack_from("<Q", data, 0x28)[0]
    entry_size, count, names_index = struct.unpack_from("<HHH", data, 0x3A)
    table = [struct.unpack_from("<IIQQQQIIQQ", data, section_offset + i * entry_size)
             for i in range(count)]
    names = table[names_index]
    strings = data[names[4]:names[4] + names[5]]
    rows = {}
    for section in table:
        name = strings[section[0]:].split(b"\0", 1)[0]
        if name == b".modinfo":
            body = data[section[4]:section[4] + section[5]]
            rows = dict(row.decode().split("=", 1) for row in body.split(b"\0") if row)
    return rows


def read(path: Path) -> bytes | None:
    return path.read_bytes() if path.is_file() else None


def module_checks() -> bytes | None:
    """Return the committed module bytes, or None when the file is absent."""
    body = read(MODULE)
    if not check(body is not None, "committed module file exists", str(MODULE.relative_to(REPO))):
        return None
    digest = sha256(body)
    check(digest == MODULE_SHA256, "committed module is the official 0.0.4 build the boot helper accepts",
          f"{len(body)} bytes {digest[:16]}…")
    check(getattr(gate, "STICK_MODULE_SHA256", None) == MODULE_SHA256,
          "content gate pins this module for the vendor image")
    check(body[:6] == b"\x7fELF\x02\x01" and struct.unpack_from("<H", body, 16)[0] == 1
          and struct.unpack_from("<H", body, 18)[0] == 183,
          "module is a little-endian AArch64 ELF64 relocatable object")
    info = modinfo(body)
    check(info.get("vermagic") == KERNEL + " SMP preempt mod_unload modversions aarch64",
          "module vermagic matches the shipped kernel", info.get("vermagic", ""))
    check(info.get("depends") == "", "module needs no other module")
    check(info.get("parmtype", "").find("profile:charp") >= 0
          and "no RAM identity heuristic" in info.get("parm", ""),
          "module takes the selected boot model as its profile", info.get("parm", ""))
    receipt = json.loads(ABI_RECEIPT.read_text())
    check(receipt.get("module_sha256") == digest and receipt.get("passed", True),
          "kernel-abi.json is the receipt of this module",
          f"{receipt.get('module_imports_matched')} imports / {receipt.get('reference_crcs_matched')} CRCs")
    binding = json.loads(KERNEL_BINDING.read_text())
    bound = [card for card in binding.get("cards", []) if card.get("kernel_sha256") == RELEASE_KERNEL_SHA256]
    check(binding.get("passed") is True and binding.get("module_sha256") == digest and bound
          and all(card.get("module_imports_matched") == receipt.get("module_imports_matched") for card in bound),
          "upstream Test11 bound this module to the kernel shipped in the release boot images",
          ", ".join(card["image"] for card in bound) or "no matching card")
    return body


def install_checks() -> None:
    text = MAKEFILE.read_text()
    pairs = re.findall(r"^\s*(\S+):(\S+)[ \t]*\\\s*$", text, re.M)
    installed = sorted((source, dest) for source, dest in pairs if dest.endswith("/modules/h700_stick_axes.ko"))
    check(installed == [(MODULE_TREE_PATH, MODULE_VENDOR_PATH.lstrip("/"))],
          "makefile installs the managed module and nothing else under modules/h700_stick_axes.ko",
          " ".join(":".join(pair) for pair in installed))

    # Parse the product makefile with GNU make. The product inherits a large BSP
    # graph; only the copy list matters here, so the two inheritance calls are
    # stubbed and the guarded key checks are bypassed by a different product name.
    make = shutil.which("make")
    if not check(make is not None, "GNU make is available to parse the product makefile"):
        return
    with tempfile.TemporaryDirectory(prefix="stick-pairing-make-") as tmp:
        stub = Path(tmp) / "stub.mk"
        stub.write_text("inherit-product =\ninherit-product-if-exists =\n"
                        ".PHONY: print-copy-files\nprint-copy-files:\n"
                        "\t@printf '%s\\n' $(PRODUCT_COPY_FILES)\n")
        # Run in the makefile's directory under its bare name: the product includes
        # a sibling via $(lastword $(MAKEFILE_LIST)), which cannot carry spaces.
        done = subprocess.run(
            [make, "--no-print-directory", "-s", "-f", str(stub), "-f", MAKEFILE.name,
             "TARGET_PRODUCT=pairing-harness", "print-copy-files"],
            cwd=MAKEFILE.parent, capture_output=True, text=True, timeout=60)
        listed = [line for line in done.stdout.splitlines() if ":" in line]
        if not check(done.returncode == 0, "product makefile parses under GNU make",
                     (done.stderr or done.stdout).strip()[-300:] if done.returncode else f"{len(listed)} copy pairs"):
            return
        sources = [line.split(":", 1)[0] for line in done.stdout.split("\n")
                   if line.split(":", 1)[-1:] == [MODULE_VENDOR_PATH.lstrip("/")]]
        check(sources == [MODULE_TREE_PATH], "resolved PRODUCT_COPY_FILES installs exactly this module once",
              " ".join(sources) or "no rule")


def manifest_checks() -> None:
    manifest = json.loads(MANIFEST.read_text())
    entries = {entry["path"]: entry for entry in manifest["files"]}
    for tree_path, path, mode in ((MODULE_TREE_PATH, MODULE, 0o644),
                                  ("device/roc/rgsp/input/prebuilt/kernel-abi.json", ABI_RECEIPT, None),
                                  ("device/roc/roc_os_release_candidate/roc_os_release_candidate.mk", MAKEFILE, None)):
        data = read(path)
        entry = entries.get(tree_path)
        check(data is not None and entry is not None
              and entry["input"].get("kind") == "repository"
              and entry["input"].get("path") == path.relative_to(REPO).as_posix()
              and entry["bytes"] == len(data) and entry["sha256"] == sha256(data)
              and (mode is None or entry["mode"] == mode),
              f"manifest binds {tree_path} to the committed file",
              "" if data is not None and entry is not None else "file or manifest entry missing")
    try:
        result = validate_manifest.validate(MANIFEST)
    except (OSError, ValueError, KeyError, TypeError) as error:
        check(False, "source-manifest.json validates (payloads, recipes, statistics)", str(error))
    else:
        check(result["passed"], "source-manifest.json validates (payloads, recipes, statistics)",
              f"{result['files']} files, {result['input_kinds']['image']} image inputs")


def shipped_helper() -> bytes:
    source = HELPER_SOURCE.read_bytes()
    old, new = HELPER_SOURCE_PIN.encode(), MODULE_SHA256.encode()
    if not check(source.count(old) == 1, "published helper source pins the Test9 module once"):
        return b""
    helper = source.replace(old, new)
    check(sha256(helper) == SHIPPED_HELPER_SHA256,
          "helper derived from the repository is the helper shipped in the release boot images",
          sha256(helper)[:16] + "…")
    return helper


# Test double for the ramdisk BusyBox: real host cat/grep/awk and a real SHA-256
# tool, with insmod only recorded. Any other applet fails the case loudly.
FAKE_BUSYBOX = """#!/bin/sh
app=$1
shift
case "$app" in
    cat|grep|awk) exec "$app" "$@" ;;
    sha256sum) exec {hash} "$@" ;;
    insmod) printf '%s\\n' "$*" >> "$STICK_TEST_INSMOD_LOG"; exit "${{STICK_TEST_INSMOD_RESULT:-0}}" ;;
    *) echo "unexpected busybox applet: $app" >&2; exit 97 ;;
esac
"""


def run_helper(helper: Path, work: Path, name: str, module: bytes | None, model: str, sticks: str, **kw):
    """Run the real early helper the way init calls it; return (exit, insmod calls, log)."""
    module = kw.get("module_bytes", module)
    case = work / name
    case.mkdir()
    root = case / "root"
    if module is not None:
        (root / "vendor/modules").mkdir(parents=True)
        (root / "vendor/modules/h700_stick_axes.ko").write_bytes(module)
    cmdline = case / "cmdline"
    tokens = kw.get("cmdline", f"androidboot.roc_model={model} androidboot.roc_sticks={sticks}")
    cmdline.write_text(f"console=ttyS0,115200 {tokens} androidboot.roc_route=start_saved\n")
    modules = case / "modules"
    loaded = kw.get("loaded_profile")
    modules.write_text("h700_stick_axes 30800 0 - Live 0x0\n" if loaded else "")
    parameters = case / "sysmodules/h700_stick_axes/parameters"
    parameters.mkdir(parents=True)
    parameters.joinpath("profile").write_text(loaded or "")
    log = case / "insmod.log"
    hash_tool = "sha256sum" if shutil.which("sha256sum") else "shasum -a 256"
    busybox = case / "busybox"
    busybox.write_text(FAKE_BUSYBOX.format(hash=hash_tool))
    busybox.chmod(0o755)
    done = subprocess.run(
        ["/bin/sh", str(helper), str(root), str(modules), str(busybox),
         kw.get("kernel", KERNEL), str(cmdline), str(case / "sysmodules")],
        capture_output=True, text=True, timeout=60,
        env=dict(os.environ, STICK_TEST_INSMOD_LOG=str(log),
                 STICK_TEST_INSMOD_RESULT=str(kw.get("load_result", 0))))
    output = done.stdout + done.stderr
    calls = log.read_text().splitlines() if log.exists() else []
    return done.returncode, calls, [line for line in output.splitlines() if line.startswith("[h700-input]")], output


def behaviour_checks(helper: bytes, module: bytes | None) -> None:
    if not helper:
        return
    with tempfile.TemporaryDirectory(prefix="stick-pairing-helper-") as tmp:
        work = Path(tmp)
        helper_path = work / "h700-optional-axes.sh"
        helper_path.write_bytes(helper)
        for model in MODEL_CATALOG:
            sticks = str(model.sticks)
            code, calls, lines, output = run_helper(helper_path, work, model.model_id, module, model.model_id, sticks)
            if model.sticks:
                ok = (code == 0 and calls == [f"{work / model.model_id}/root{MODULE_VENDOR_PATH} profile={model.model_id}"]
                      and lines[-1:] == [f"[h700-input] model={model.model_id} sticks={sticks} add-on active"])
                what = f"selected {model.model_id}: helper loads the module with profile={model.model_id}"
            else:
                ok = (code == 0 and not calls
                      and lines[-1:] == [f"[h700-input] model={model.model_id} sticks=0; no ADC/GPIO add-on requested"])
                what = f"selected {model.model_id} (no sticks): helper requests no add-on"
            check(ok, what, " | ".join(lines) if not ok else "")

        # issue #4 signature: any module other than the pinned build is refused
        # after the model was read correctly, so stick models lose their sticks.
        if module is not None:
            code, calls, lines, _ = run_helper(helper_path, work, "refused", b"!" + module[1:], "rg40xxh", "2")
            check(code == 0 and not calls and lines == [
                "[h700-input] model=rg40xxh module hash mismatch; retaining base controller"],
                "legacy or foreign module: refused with the issue #4 log line", " | ".join(lines))
        refusals = (
            ("missing module", "rg40xxh", "2", dict(module_bytes=None),
             "[h700-input] model=rg40xxh module/kernel unavailable; retaining base controller"),
            ("wrong kernel", "rg40xxh", "2", dict(kernel="4.9.170-other"),
             "[h700-input] model=rg40xxh module/kernel unavailable; retaining base controller"),
            ("stick metadata mismatch", "rg40xxh", "1", {},
             "[h700-input] model=rg40xxh stick metadata mismatch; retaining base controller"),
            ("non-canonical model id", "RG40XXH", "2", {},
             "[h700-input] explicit canonical boot model unavailable; retaining base controller"),
            ("missing model", "", "2", {},
             "[h700-input] explicit canonical boot model unavailable; retaining base controller"),
            ("duplicate model token", "rg40xxh", "2",
             dict(cmdline="androidboot.roc_model=rg40xxh androidboot.roc_model=rg35xxh androidboot.roc_sticks=2"),
             "[h700-input] duplicate boot model; retaining base controller"),
            ("shell metacharacters in model token", "rg40xxh;touch", "2", {},
             "[h700-input] explicit canonical boot model unavailable; retaining base controller"),
        )
        for name, model, sticks, options, expected in refusals:
            code, calls, lines, output = run_helper(helper_path, work, name.replace(" ", "-"), module,
                                                    model, sticks, **options)
            check(code == 0 and not calls and lines == [expected], f"{name}: no load, base controller retained",
                  " | ".join(lines) if lines != [expected] else "")
        code, calls, lines, _ = run_helper(helper_path, work, "already-loaded", module, "rg40xxh", "2",
                                           loaded_profile="rg40xxh")
        check(code == 0 and not calls
              and lines[-1:] == ["[h700-input] model=rg40xxh sticks=2 matching add-on already loaded"],
              "module already loaded for this model: no duplicate load", " | ".join(lines))
        code, calls, lines, _ = run_helper(helper_path, work, "loaded-for-other-model", module, "rg40xxh", "2",
                                           loaded_profile="rg35xxh")
        check(code == 0 and not calls and lines[-1:] == [
            "[h700-input] model=rg40xxh loaded profile=rg35xxh differs; refusing duplicate load"],
              "module loaded for another model: wrong profile is never stacked", " | ".join(lines))
        code, calls, lines, _ = run_helper(helper_path, work, "hardware-refusal", module, "rg40xxh", "2",
                                           load_result=19)
        check(code == 0 and len(calls) == 1
              and lines[-1:] == ["[h700-input] model=rg40xxh add-on refused by hardware/ABI guards; "
                                 "retaining base controller"],
              "module refused by its own hardware guards: boot continues with the base controller",
              " | ".join(lines))


def main() -> int:
    module = module_checks()
    install_checks()
    manifest_checks()
    helper = shipped_helper()
    behaviour_checks(helper, module)
    if FAILURES:
        print(f"FAIL: {FAILURES} of {CHECKS} checks failed")
        return 1
    print(f"PASS: {CHECKS} checks")
    return 0


if __name__ == "__main__":
    sys.exit(main())
