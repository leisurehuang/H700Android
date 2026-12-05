# issue #1：关机充电卡"加载中，请稍候"（2026-12-04）

现象：关机后插入充电器，屏幕闪一下电池图标，随后常亮停在启动 ramdisk 画的“加载中，请稍后”。

## 根因（实机逐步实证）

充电开机走的是 Android 的 **charger 模式**，这个模式在本 ROM 上有三处断链，叠加后屏幕永远停在 ramdisk 的那一帧：

1. **`vendor.charger` 服务从未注册。** `/init.rc` 第 10 行 `import /vendor/etc/init/hw/init.${ro.hardware}.rc`，但镜像里只有 `init.common.rc`，没有 `init.sun50iw9p1.rc`，而 `init.common.rc` 没有任何导入者。charger 模式不触发 `late-init`，所以 `/vendor/etc/init/*.rc` 也不会被补解析。`on charger` → `class_start charger` 匹配到零个服务。
2. **healthd 的 minui 图形初始化在这块板子的充电开机里从未完成。** 修好第 1 点后进程正常启动（输入设备、电池轮询都在跑），但进程 fd 表里始终没有 fb0，fb0 里的加载帧原样保留。具体卡在哪一步没有查清（enforcing 下的失败日志被内核 ratelimit 吞掉）。
3. **长按电源 2 秒会把 charger 进程崩掉。** AW 定制的 `process_key` 在触发开机前无条件调用 `healthd_draw->clear_screen()`；图形没初始化时它是空指针。所以设备只能强制重启。

关键旁证：充电开机 cmdline 实测为 `androidboot.mode=charger bootreason=charger`；探针 `setprop sys.boot_from_charger_mode 1` 能原地开机，说明开机链路本身正常。

## 修复

全部在 system/vendor 分区，不动 U-Boot、内核和 boot 分区：

| 改动 | 位置 |
| --- | --- |
| 补回 `init.sun50iw9p1.rc`（只含两个 charger 类服务，不带 BSP 的 mount/bootevent 流程） | `device/roc/h700-common/charger/init.sun50iw9p1.rc` → `/vendor/etc/init/hw/` |
| 新增 `roc-charge-screen`：每 2 秒按电量把预生成帧直写 fb0 | `device/roc/h700-common/charger/` → `/system/bin/`、`/res/images/charger/` |
| healthd 两处 `clear_screen()` 加空指针保护 | `snapshots/v5i-native35-20261028/system/core/healthd/healthd_mode_charger.cpp` |
| `ro.enable_boot_charger_mode=true`（长按电源原地开机，不重启） | `device/roc/h700-common/device.mk` |
| charger 域可执行 system 工具、`/res/images/charger` 标为 rootfs | `roc_os_release_candidate/sepolicy/private/` |
| healthd 自带动画 PNG（备用） | 同上 device.mk |
| 内容门禁 10 条断言 | `tools/public_build/verify_image_content.py`、`pack.py` |

帧为 640×480 BGRA，6 档电量，纯像素绘制的电池框 + 闪电，不含文字。

## 实机验证（RG35XX Plus，adb 直推等效文件）

- 充电开机：🔋 → 加载帧约 2 秒 → 充电屏持续显示 ✅（permissive su 域直推验证）
- 探针直接 `setprop sys.boot_from_charger_mode 1` → 原地开机 ✅
- 长按电源 2 秒原地开机：未验证（需要 healthd 空指针补丁，补丁只存在于源码）
- 拔线 10 秒自动关机：未验证

## 发布构建验证（2026-12-05，失败待查）

发布构建（含全部修复 + HDMI 音频修复，门禁 34/34）刷入后充电屏**仍不显示**，但：

- healthd 的行为链已恢复：**拔线约 10 秒熄屏**（UNPLUGGED 状态机工作）✅
- 长按电源不再崩溃 ✅（空指针补丁生效）
- enforcing 下仍有一层未知的执行链拒绝——permissive 下同一脚本可绘制（已验证）；selinux 三层授权（init execute / charger entrypoint / shell 解释器 read）已离线核验入策略，但实机仍有残留拒绝被内核 ratelimit 吞掉

**下一步（未执行）**：回到 Android 后用 `setprop ctl.start roc-charge-screen` 实时复现执行上下文，当场抓 dmesg 拒绝记录（该方法前两轮分别定位到 init execute 与 shell_exec read 两处缺失）。

## 已知限制

- 加载帧仍会闪现约 2 秒（去掉它要改 boot 分区的 ramdisk）。
- 充电屏只有图形没有百分比数字（脚本无法渲染文字）。
- healthd 图形为何不初始化未查清；本修复绕过它，没有修它。
- `init.common.rc` 本身仍未被解析，其中 BSP 的 `bugreport` 等服务依旧不生效（与本 issue 无关，未处理）。
