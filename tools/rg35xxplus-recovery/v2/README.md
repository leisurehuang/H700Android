# ROCOS RECOVERY v2 集成（gtr85566-coder）

来源：作者发布的 `rocosrg35xxhrecoveryv2`（boot.img SHA-256
`9f849abd7d752a90c79e906a6e40559342ab2d7dd2057382c2b531dc1c3b4c77`，作者
SHA256SUMS 核对一致）。v2 构建基座即本项目发布的 boot-fixed.img：本目录
资产自该 boot.img 提取并经逐项比对，kernel/DTB/cmdline/init/grow 与基座
逐字节一致，仅 /recovery 树为 v2。

## 与 v1 的差异

- 新 LVGL 3×3 网格 UI（UPDATE/BACKUP/RESTORE/FLASH/USB/LOGS/REBOOT/
  BOOTLOADER/POWER OFF），破坏性操作默认 CANCEL 确认，LOGS 实时日志。
- UPDATE 优先读 TF1 `/sdcard`（用户数据根，MTP 直传即可，无需 TF2），
  TF2 兜底；支持 zip/目录、sparse/raw；`META/MANIFEST` 键名与本项目
  roc-update.zip 发布格式一致（format=1、`system_sparse_sha256` 等），
  写前流式校验，无 manifest 时校验 zip CRC。
- 只写 p5/p6；vendor 先写、system 后写；p4/p7 永不触碰。
- 新增 poweroff.sh / restore.sh / run.sh；update.sh 被 install-update.sh
  取代；start.sh/lib.sh/ums.sh 更新。
- `bin/keycheck`、`bin/simgstream`、`bin/reboot2` 与 v1 逐字节一致。

## 本目录内容

- `bin/` — 作者编译产物（自 v2 boot.img ramdisk 提取，SHA 见 SHA256SUMS）：
  recovery-ui（LVGL 界面）、keycheck（L1+R1 检测，与 v1 同）、
  simgstream（sparse 流式展开）、reboot2。
- `scripts/` — recovery 脚本与 UI 源码（main.c、lv_conf.h、lv_drv_conf.h
  为界面源码；重新编译需作者的 WSL 构建环境，见其 build-v2.sh）。

## 构建 boot-fixed-v2.img

以 `/work/boot-fixed.img`（本项目基座）为基座，替换 ramdisk 的
`/recovery` 树后按原 mkbootimg 参数重打包；构建脚本存档于
`/work/bootfix-v2/build-v2.sh`（容器）。产物校验：kernel/DTB/cmdline/
init/grow 与基座逐字节一致，仅 /recovery 为 v2。

## 升级包兼容性

本项目发布的 `roc-update.zip`（zip 根：`META/MANIFEST` + `system.img` +
`vendor.img`，sparse）可被 v2 直接识别：UPDATE → 校验 → 仅写 p5/p6。
