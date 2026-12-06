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

## 发布镜像取证与原生补强（2026-12-06）

patch6 发布后仍未闭环。本次在没有设备的情况下，直接把 12-05 发布的 `roc-update.zip`（system/vendor）解开做了逐层取证，并补了一个不依赖未证实执行链的原生绘制器。

### 取证结论：patch6 的执行链在镜像里是完整的

对发布镜像逐一核验（debugfs + 明文 CIL + 二进制策略）：

- **文件**：`/system/bin/roc-charge-screen.sh`（0755）、`/system/bin/sh`（mksh 0755）、`cat/gunzip/sleep`（toybox 符号链接）、6 帧均在，ext4 `security.selinux` xattr 正确（脚本=roc_charge_screen_exec、帧=rootfs、sh=shell_exec）。
- **rc**：system `/init.rc` 第 10 行导入 vendor hw rc；`on charger → class_start charger` 在；vendor `/etc/init/hw/init.sun50iw9p1.rc` 含两个 charger 服务。
- **策略**：patch6 的 `precompiled_sepolicy`（vendor 分区，运行时实际加载的就是它）已编入全部三层授权；平台 CIL 里 charger→graphics_device fb0 读写、charger→rootfs 读、charger→sysfs_batteryinfo 读是 **patch5 时代就有的存量授权**；`domain` 属性覆盖 linker/系统库读。

即：静态上 patch6 已经没有任何缺失授权。"enforcing 残留拒绝"在源码/镜像层面无法再定位——剩下的是动态执行链上从未在实机复核的环节（内核对 shebang 解释器的加载、mksh fork/exec 四个 toybox、rootfs 帧读取），patch6 发布前的 ctl.start 探针停在第 2 轮，之后没有跑过第 3 轮。

### healthd 不画图的原因（旁证定型）

`healthd_mode_charger.cpp` 的 `update_screen_state()` 在创建 `HealthdDraw` 之前有 BSP 的 `screen_on` 门：返回 false 则"leave screen off"，**永远不创建 HealthdDraw、不打开 fb0**。本板实机观测（fd 表无 fb0、修复前的 `clear_screen` 空指针崩溃点恰好是 `healthd_draw`）只有一种解释：**screen_on 回调存在且恒为 false**——与 SELinux 无关。`BOARD_CHARGER_ENABLE_SUSPEND` 未定义，所以 request_suspend 是空操作，屏幕保持 ramdisk 帧常亮。本修复不动 healthd。

### 修复：原生绘制器（与脚本并存，像素完全一致）

新增 `device/roc/h700-common/charger/roc_charge_screen.c`（原生 ELF，`PRODUCT_PACKAGES` 编入 `/system/bin/roc_charge_screen`，标签复用 roc_charge_screen_exec）：

- 纯 syscall 渲染：读 sysfs 电量 → 按电量画 640×480 BGRA 电池框+闪电 → 直写 fb0，2 秒一轮；fb0 打不开就下轮重试。
- **渲染与已发布的 charge_0..5.raw.gz 六帧逐字节一致**（`tools/test_charge_screen_geometry.py` 编译本文件并逐一 diff，实测 6/6 EXACT）——12-04 实机 permissive 验证的正是这批帧的观感，像素不变则证据不变。
- 执行链每一环都有实证：init→seclabel charger 的 execve 与 vendor.charger 同一条（实机已证明能跑）；init execute + entrypoint 两项授权已在 patch6 策略里编好；fb0/sysfs/kmsg 是 patch5 时代存量授权；linker/libc 读取为 `domain` 属性存量授权（vendor.charger 同为动态 ELF，实机已验证）。脚本原有的未证实环节（shebang 解释器、toybox、rootfs 读）全部不存在。
- rc 新增 `roc-charge-screen-native`（class charger，seclabel 同 charger）；脚本服务保留——两者画的是同样像素，谁先谁后都无可见差异，等效于双保险。

配套：sepolicy file_contexts 加一条标签（.te 不动）；门禁加 3 条断言（native 服务注册、ELF 魔数+内嵌标记）；manifest 锁 +3 新文件、3 处哈希更新。

### 验证状态

- 本机（macOS，host cc）：`tools/test_charge_screen_geometry.py` 6/6 逐字节一致；`test_public_build.py` 11/11 通过；门禁脚本可编译。
- AOSP 侧编译（soong cc_binary static_exec）与实机验证仍需构建机/设备——**闭环仍以实机充电开机看到充电屏为准**。实机若仍不显示，下一步仍是文档里的 ctl.start 探针：现在两个服务名（`roc-charge-screen` / `roc-charge-screen-native`）可分别单独触发，定位余下环节。

### 已知限制

- 加载帧仍会闪现约 2 秒（改 ramdisk 才能去掉）。
- 充电屏仍只有图形没有百分比（两种绘制器都不含文字）。
- healthd 的 screen_on 门未改：healthd 自身仍不画图，屏幕由本修复的两个服务负责。

## 已知限制

- 加载帧仍会闪现约 2 秒（去掉它要改 boot 分区的 ramdisk）。
- 充电屏只有图形没有百分比数字（脚本无法渲染文字）。
- healthd 图形为何不初始化未查清；本修复绕过它，没有修它。
- `init.common.rc` 本身仍未被解析，其中 BSP 的 `bugreport` 等服务依旧不生效（与本 issue 无关，未处理）。
