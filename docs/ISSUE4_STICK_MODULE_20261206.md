# issue #4：初次开机选机型后摇杆无效（40XX H／V，2026-12-06）

现象：全新刷入社区版（patch1–patch6）后，首次开机的机型菜单里选好 40XX 机型并保存，进入系统后摇杆不能控制设备，看起来像“机型选择没生效”。

结论：**机型选择是生效且已持久化的，断点在 vendor 分区里的摇杆驱动模块**——社区版自编的 vendor 带的是 0.0.1 时代的旧模块，而 0.0.4 引导链的加载脚本只认官方 0.0.4 的那一个模块。所有带摇杆的机型都受影响（40XX H／V、35XX H、34XX SP、CubeXX、35XX Pro），只是维护者的 RG35XX Plus 没有摇杆，所以一直没有暴露。本文的取证全部来自已发布的打包产物与官方镜像，没有连接设备。

菜单里的 40XX 组是 40XX V 和 40XX H 两项（issue 里的“40xx+”指这一组）；目录里带“+”的是 35XX+（2025），那是无摇杆机型，不受本问题影响。

## 根因链

### 1. 机型选择与持久化：正常

- 首次开机的机型菜单是 0.0.4 引导链 ramdisk 里的五面板菜单（`/grow/roc-selector-init.sh` + `/grow/roc-boot-selector`），不是 Android 里的应用。
- 勾选“保存为启动默认”并确认后，选择以 `roc_saved_model=rg40xxh` 这类键写进 TF1 的 env 分区（p3），带 CRC、写后读回校验。
- 下次开机 U-Boot 早期桥读取该记录，按机型初始化面板，并把机型写进内核命令行：`androidboot.roc_model=rg40xxh androidboot.roc_sticks=2 androidboot.roc_route=start_saved`，跳过菜单直接进 Android。

这条链在发布镜像里是完好的，已对 patch6 发布构建的整卡产物逐项核对：

- boot 分区以外的引导区（155,189,248 字节：boot0、U-Boot、env、boot-resource 等）与官方 0.0.4 镜像逐字节一致；env 分区 CRC 正确，含完整机型分派，例如 `roc_boot_args_rg40xxh=setenv bootargs ${bootargs} androidboot.roc_model=rg40xxh … androidboot.roc_sticks=2 …`、`rg40xxv` 对应 `roc_sticks=1`。
- boot 分区的内核（`62c4feb1…`）、DTB、头命令行与官方一致；ramdisk 的 509 个条目未变，差异只有社区版新增的 `recovery/` 目录和注入恢复入口后的 `init`。机型菜单的钩子、选择器、状态工具与摇杆 helper 四个文件都和 0.0.4 相同。

### 2. 摇杆模块的唯一加载点：boot ramdisk 的早期 helper

ramdisk 的 `init` 在切换到 Android 之前调用 `/grow/h700-optional-axes.sh`，它：

1. 从 `/proc/cmdline` 读 `androidboot.roc_model` 与 `androidboot.roc_sticks`，两者必须与机型表一致；
2. 校验 `/vendor/modules/h700_stick_axes.ko` 的 SHA-256 等于它写死的值 `bb5229fd…`；
3. `insmod … profile=<所选机型>`，由模块按机型选择轴极性、ADC 通道与杆数。

Android 侧原来的 su 加载服务在本产品里已退役（`rgsp-stick-axes.rc` 是空的 retired stub）；官方 0.0.4 也是如此，所以这个 helper 是唯一的加载点。日志写到 `/data/rgsp-persist/RGSP_SINGLE_CARD_BOOT.log`。

### 3. 发布镜像的 vendor 里是旧模块

| 来源 | `/vendor/modules/h700_stick_axes.ko` | 说明 |
| --- | --- | --- |
| 社区版发布构建（patch3、patch6 打包产物的 vendor 分区，debugfs 读取） | 20160 字节，SHA-256 `9c8eacf8…` | 0.0.1 的 RG34XXSP 专用模块：`parm=profile:Explicit board profile; only rg34xxsp is supported`，并带 1.5 GiB 运存门槛 |
| 官方 0.0.4 镜像的 vendor 分区 | 30800 字节，SHA-256 `bb5229fd…` | helper 钉住的模块：`parm=profile:Canonical manually selected model; no RAM identity heuristic` |

于是 helper 读到的机型是对的，但模块被拒：

```text
[h700-input] model=rg40xxh module hash mismatch; retaining base controller
```

基础控制器保留，十字键和按键正常，模拟摇杆轴与 L3／R3 全部没有——正是用户看到的“摇杆无法控制设备”。

### 4. 旧模块从哪里来：OUT 暂存目录的残留，不是构建规则装的

- 上游 overlay 的 `h700_rgsp.mk` 原本有一条 `PRODUCT_COPY_FILES` 把该模块装进 vendor。提交 `9339586`（蓝牙打通）用工作树副本整体替换 overlay 里的这个文件时，这条安装规则被一并带掉了，commit message 没有提到。
- 当前构建图（生成的 ninja）里没有任何规则产出 `vendor/modules/h700_stick_axes.ko`。
- 2026-11-25 首次全量构建时规则还在（暂存目录里该文件的时间戳是当天 19:51），旧模块被拷进 `target/product/roc_os_source64/vendor/modules/`；此后 `vendorimage` 按暂存目录的实际内容打包，这个残留文件就一直进了每一版 vendor.img。
- 按当前构建图，一棵干净的 OUT 目录构建出来的 vendor 根本没有这个模块（helper 会报 `module/kernel unavailable`），结果同样是没有摇杆。

这与 patch3 首发时“OUT 残留被打回镜像”是同一类事故：镜像内容不来自任何现行规则。

## 离线复现（真实字节）

把发布卡 boot ramdisk 里的 helper 原文（SHA-256 `6188e45d…`）和同一个 ramdisk 的 BusyBox（`ac739b9a…`，qemu-aarch64 运行）放到主机上，只拦截 `insmod`，命令行按 U-Boot 的格式构造：

| vendor 里的模块 | rg40xxh | rg40xxv | rg35xxh | rg34xxsp | rg35xxplus（无杆） |
| --- | --- | --- | --- | --- | --- |
| 发布镜像的 `9c8eacf8…` | hash mismatch | hash mismatch | hash mismatch | hash mismatch | sticks=0，无需加载 |
| 官方 0.0.4 的 `bb5229fd…` | insmod profile=rg40xxh，add-on active | insmod profile=rg40xxv，add-on active | insmod profile=rg35xxh，add-on active | insmod profile=rg34xxsp，add-on active | sticks=0，无需加载 |

模块本身的静态信息（`.modinfo`）：两个都是 AArch64 ELF64、`vermagic=4.9.170 SMP preempt mod_unload modversions aarch64`、无依赖；差别在机型表与门槛。发布卡里的内核 SHA-256 是 `62c4feb1…`，与上游 Test11 的 `kernel_binding.json` 绑定的 Test8／Test9 内核是同一个。

## 修复

全部在 system／vendor 的构建输入与发布门禁，不动 U-Boot、内核、boot 分区：

| 改动 | 位置 |
| --- | --- |
| 入库官方 0.0.4 的摇杆模块原字节（30800 字节，GPL；源码即仓库里的 `tools/input_profiles/stick_recovery_v4`），ABI 回执同步为上游 Test11 的 `abi.json` | `android/h700-android10/device/roc/rgsp/input/prebuilt/h700_stick_axes.ko`、`kernel-abi.json` |
| 显式安装规则：`device/roc/rgsp/input/prebuilt/h700_stick_axes.ko:vendor/modules/h700_stick_axes.ko`，放进候选产品前置的复制表（先于继承表解析） | `build-support/public/overlay/device/roc/roc_os_release_candidate/roc_os_release_candidate.mk` |
| manifest：该路径由“从 0.0.1 镜像提取的输入”改为仓库输入，模块、回执、makefile 三项重新绑定；`statistics` 按实际条目重算 | `build-support/public/source-manifest.json` |
| 内容门禁 +1：vendor 的模块必须是 `bb5229fd…` | `tools/public_build/verify_image_content.py` |
| 主机配对回归（模块、安装规则、manifest、helper 行为） | `tools/test_stick_module_pairing.py` |

为什么不重编模块：helper 钉死的是模块的 SHA-256；重编需要作者的内核构建缓存（`Module.symvers`），不在 Mac 构建链里，也无法保证字节一致。官方模块已对 `62c4feb1…` 内核完成导入符号与 CRC 绑定，直接沿用是唯一确定的做法。

安装规则进入 vendor.img 本身，所以整卡镜像和 `roc-update.zip` 两条发布路线都带上新模块；已保存机型的卡升级后无需重选，下次开机即按已存机型加载。

`statistics` 重算顺带修正了 main 上的既有偏差：此前的 `files`／`repository` 计数停在 1766／633，实际是 1795／662，`validate_manifest.py` 和 `test_public_build.py` 在 main 上本来就有一项因此失败。

## 软件验证

- 内容门禁：对 patch6 发布构建的打包产物运行，34/35，唯一失败就是新断言（20160 字节）；把同一份 vendor 的该文件换成官方模块后 35/35。
- `tools/test_stick_module_pairing.py`：42/42。反向对照：main 上放入旧模块 17/42 失败，main 上没有模块 14/33 失败，六个有杆机型全部报出 `module hash mismatch`（或 `module/kernel unavailable`）。
- `validate_manifest.py` 通过；`test_public_build.py` 11/11。
- 模块源码主机回归（`tools/input_profiles/stick_recovery_v4/run_host.py`，单核、CPU 0–1、nice 19）：38 个正向场景、6 个负控、1846 项检查通过；源码哈希集合与上游模块回执一致。
- 未执行：完整 Android 构建（共享构建树不在本次授权范围内）、任何设备操作。

## 实机验证（待维护者）

1. 同步本 PR 的受管文件到构建树，`release.sh --doctor` 确认 manifest 无漂移，然后走一遍正常发布构建。门禁应为 35/35。
2. 40XX H 或 40XX V 全新刷入：首启按音量减 1 次切到 40XX 组，选机型并保存。进系统后：

   ```sh
   adb shell su -c "tail -5 /data/rgsp-persist/RGSP_SINGLE_CARD_BOOT.log"
   # 期望：[h700-input] model=rg40xxh sticks=2 add-on active（修复前：module hash mismatch）
   adb shell su -c "sha256sum /vendor/modules/h700_stick_axes.ko"   # bb5229fd…
   adb shell su -c "grep h700_stick_axes /proc/modules; dmesg | grep h700_stick_axes | head"
   adb shell getevent -lp     # 基础控制器设备应多出 ABS_X/Y/Z/RZ 与 BTN_THUMBL/R
   ```

3. 摇杆四方向、松手回中、L3／R3，以及摇杆当方向键导航界面（系统附带的手柄检测工具可直接看轴值）。
4. 重启后仍保持（已保存机型，`roc_route=start_saved`）；关机后按住音量减再开机重选机型，`profile=` 应跟随新机型。
5. 无杆机型回归（RG35XX Plus）：日志应为 `sticks=0; no ADC/GPIO add-on requested`，其余功能不变。
6. `roc-update.zip` 路线：升级后 vendor 的模块哈希同样变为 `bb5229fd…`。

## 已知限制

- 上游文档注明 40XX H、CubeXX、35XX Pro 等机型的轴极性是未逐机实测的候选值；本修复让模块按机型加载，不改变这些取值。
- Android 侧的加载脚本保持退役状态，与官方 0.0.4 一致；若将来需要 Android 内二次加载，须一并恢复 rc 与 `tools/memory_swap_v1/rgsp-stick-axes.sh`。
- 上游公共构建（0.0.1 引导资产、`tools/release/h700_optional_axes.sh` 钉 `9c8eacf8…`）与本仓库的模块不再配套；社区版发布始终使用 `ROC_USE_004_BOOT=1` 的 0.0.4 引导链，不受影响。
