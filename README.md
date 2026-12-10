# ROC OS · H700 Android 10

**为 H700 掌机适配的 Android 10，用实体按键操作没有触摸屏的安卓设备。**

[English](README.en.md) · [当前状态](docs/CURRENT_STATUS.md) · [下载与校验](docs/PUBLIC_DOWNLOADS.md) · [构建指南](docs/PUBLIC_BUILD.md)

**当前正式版 0.0.4 · 2026-11-22**。社区增强版 **v0.0.4-patch8 · 2026-12-10**（[Releases](https://github.com/leisurehuang/H700Android/releases)：**关机充电动画全链路闭环（issue#1）** + **全机型摇杆修复（issue#4）** + 翻盖服务机型门控（issue#6）+ HDMI 音频修复 + Recovery v2（TF1 直读升级/新界面）；patch4-5 的 VPU 三格式硬解接线 + WebView 153 + LeanKeyboard 输入法 + 蓝牙/WiFi/自启全链路修复全部保留）。一张系统卡支持十二款 H700 掌机。首次开机默认进入 35XX H 组，音量键切换五组面板，十字键只在当前组内选机型。保存后，下次按电源直接进入 Android。

[各机型首次开机按键表](docs/H700_BOOT_GUIDE_0.0.4_zh-CN.md) · [0.0.4 发行说明](docs/ROC_OS_0.0.4_20261122.md) · [网盘与 SHA-256](docs/PUBLIC_DOWNLOADS.md)

## 当前功能

- 首次开机默认使用 35XX H 面板。五组菜单只显示本组机型，启动和保存前再次检查，避免选到其他面板的机型。
- 40XX V/H 单独一组，默认按 V 初始化。直板 34XX 和 34XX SP／RGSP 分开点屏，直板沿用实测有效的显示参数。开机 Logo 等比缩至 480×320。
- 手柄 A 键使用 Android 标准 BUTTON_A 映射，锁屏和屏幕键盘支持实体 A 确认。内置手柄增加数字 L2／R2 的 Android 扳机轴，系统附带手柄检测工具。
- 内置可用方向键操作的离线中文拼音输入法。USB0 默认以设备模式连接电脑，系统沿用 MTP 和已授权 ADB。

系统保留十字键导航、虚拟鼠标、翻盖服务、双 ABI 应用支持和默认 2 GiB TF1 交换空间。

## 源码与自行构建

仓库提供 H700 适配层、源码覆盖、构建与验证工具及公开工程记录；大型基础源码和镜像通过网盘获取。当前公共 Android 覆盖层含 **1,775 个目标、642 个仓库输入**，已包括 Navigation18 和 ViewRoot 导航保护。

真实生产构建已完成 framework、双 ABI ART 及依赖 preopt，其产物继续包含在 0.0.4。公共构建入口仍从指定 **0.0.1 提取 kernel、DTB、bootloader 和基础 ramdisk**。公共指南的 Android 用户空间重编范围与作者的增量整卡封装范围见[构建验证状态](docs/PUBLIC_BUILD_STATUS.md)；最新组件与依赖入口见[源码地图](docs/TEST10_SOURCE_MAP.md)。

- [公共构建指南](docs/PUBLIC_BUILD.md)
- [H616 基础源码来源](docs/H616_ANDROID10_PROVENANCE_20260902.md)
- [第三方来源与许可](docs/THIRD_PARTY_INPUTS.md)
- [历史版本记录](docs/HISTORY.md)与[工具分类](tools/README.md)

构建者使用自己的签名密钥；官方私钥、设备身份和原始运行日志不公开。仓库不提供游戏 ROM 或商业游戏资源，各第三方组件保留各自许可。

## 社区实测：Rosetta 构建验证与实机能力增量（2026-11-25 起）

2026-11-25 至 12-02，社区构建者在 **Apple M4 + OrbStack Rosetta x86_64 容器**（Ubuntu 24.04）上完成了公开构建流程的首次端到端实测，并在 **RG35XX Plus 实机**上做出一系列增量修复，形成社区发布线 patch1→patch4（蓝牙 / WiFi / Recovery / 自启 / VPU 硬解 / 一键发布管线，每个声明修复均经镜像内容门禁与实机验证）：

- 全量构建成功（eng 图 80,351 步，-j8，约 12–20 小时），产物已在实机启动运行（`eng.root.20261125.194637`，自签 dev-keys）。
- 实机发现一项**公开流程关键缺陷**：0.0.1 引导资产的 `env` 不含 0.0.3+ 的 `roc_N_xxx` 面板 fdt 注入机制，产物在 RG35XX Plus 上必然黑屏；修复已固化为 `pack.py` 的 `ROC_USE_004_BOOT` 开关（以 0.0.4 官方引导区前 212 MiB 覆盖自编镜像头部）。
- 共记录 **16 项公开指南未覆盖的环境差异与修复**（符号链接实体化、longan 并排放置、toybox/nsjail/cgroup 自检、dex2oatd Rosetta 溢出、manifest 三层锁同步、FAT 卷挂载写干扰等）。
- 一键发布管线 `tools/release/release_rg35xxplus.sh`（doctor 预检 → 构建 → 回执 → **内容门禁** → 打包 → zip → collect → upload）：门禁从镜像内容级强制校验每个声明的修复（当前 17 项断言），"构建成功 ≠ 修复在镜像里"两次事故的教训已固化。

### 实机能力增量（相对官方 0.0.4）

| 能力 | 状态 | 摘要 |
| --- | --- | --- |
| **MediaCodec 硬解接线（H.264 / HEVC / VP9）** | ✅ 实测 | 普通 App 经 Android MediaCodec API 直接走 Allwinner VPU 硬解（`OMX.allwinner.*`），软解组件保留自动回退。真根因：上游 androidq_64 预编译库中三个"64 位"库实为 32 位 ELF；另修 `/dev/cedar_dev` 权限（0600→0660 mediacodec）。实机三格式各 121 帧连续解码 61.9–64.8 fps 零崩溃，AT4K 设备信息页自探 H.264✓/H.265✓。发布于 v0.0.4-patch4 |
| **WiFi 混合网络直连（WPA2/WPA3）** | ✅ 实测 | supplicant 关 SAE 编译（kati 全局泄漏修复）+ framework 解析 beacon 不对外声明 SAE，混合 AP 按 WPA2 直连（5200MHz 实测 434Mbps）；附带开关回弹根治、探测源替换、法规域固化。发布于 patch2/3 |
| **导航服务自启 + B 键返回** | ✅ 实测 | RGSPNavigation 随镜像自启：Menu 短按=桌面、长按=快捷设置、Select 长按 2 秒=鼠标模式、应用内 B=返回。2026-12-01 修复自启守卫 APK 路径错误，全新刷卡三证据验证（长按 Menu/B 返回/Menu=桌面全过） |
| **WebView 153 + LeanKeyboard 预装** | ✅ 实测 | Chromium 74→153（Cromite SystemWebView，ROM releasekey 重签，双 ABI），WebView 101+ 要求的 App 恢复可用；预装 LeanKeyboard TV 输入法（D-pad 友好，与内置拼音 IME 并存）。发布于 v0.0.4-patch5 |
| **HDMI 音频路由修复（外接电视出声）** | ✅ 实测 | 双断链：本产品无 CEC，AudioService 从不接收 HDMI 连接状态（补 ACTION_HDMI_PLUGGED → AUX_DIGITAL 路由）；audio_platform_info 把 OUT_HDMI 映射到不存在的 sndhdmi 卡（改映射 ahubhdmi）。实测：插 HDMI 电视出声、拔线回喇叭，铃声仍走喇叭（AOSP 标准）。发布于 v0.0.4-patch6 |
| **Recovery v2（TF1 直读升级 + 图形界面）** | ✅ 实测 | 升级作者 gtr85566-coder 的 ROCOS RECOVERY v2：LVGL 3×3 网格界面（UPDATE/BACKUP/RESTORE/FLASH/USB/LOGS/REBOOT/BOOTLOADER/POWER OFF），升级包可放 **TF1 用户数据根**（MTP 直传 `roc-update.zip`，无需 TF2），TF2 兜底；写前 SHA-256/CRC 校验，只写 system/vendor。与 v1 的 keycheck/simgstream 逐字节同源。发布于 v0.0.4-patch6 |
| **免卡刷升级包** | ✅ 三轮实测 | 升级包放 TF2 根目录，或（patch6 起）**TF1 用户数据根（`/sdcard`，MTP 直传）**→ L1+R1 recovery → UPDATE → 流式校验通过才写分区，只写 system/vendor，**用户数据全保留**。自 v0.0.4-patch4 起升级包同时携带 vendor 分区。基于移植 recovery 并集成作者 [ROCOS RECOVERY v2](tools/rg35xxplus-recovery/v2/README.md)，感谢原作者 |
| **关机充电动画（issue#1 闭环）** | ✅ 实测 | 关机插充电器显示电池+闪电动画循环，拔线约 10 秒自动关机，长按电源 2 秒原地开机。三层拼图：healthd/vendor rc/授权链（patch6）+ 原生绘制器 `roc_charge_screen`（纯 syscall，像素与六帧 6/6 逐字节一致，与脚本并存双保险，PR #3）+ 首刷实机探针挖出的两处运行时断点（fb0 为 system:graphics 0660，charger 域无 DAC_OVERRIDE——**permissive 通过/enforcing 失败的历史谜题即此**；电量节点实为 axp2202-battery）。取证与调试全录见 [docs/ISSUE1_CHARGER_SCREEN_20261204.md](docs/ISSUE1_CHARGER_SCREEN_20261204.md)。发布于 v0.0.4-patch8 |
| **全机型摇杆修复（issue#4 闭环）** | ✅ 实测 | vendor 装入 0.0.4 引导链钉住的摇杆模块（原为 OUT 残留的 0.0.1 旧模块，哈希不符被拒载，所有带摇杆机型受影响）；`insmod profile=<机型>` 四轴注册实测通过，真 40XX 硬件游戏内确认待验。发布于 v0.0.4-patch7 |
| IPTV/直播硬解播放（CedarX 直连通道） | ✅ 实测 | xplayerdemo 播 UDP 组播流：VPU 624MHz、H.264 连续解码零崩溃。注意内嵌 2017 年 OpenSSL 仅支持 TLS 1.0/1.1，IPTV 源需 http/udp 形态 |
| 蓝牙（RTL8821CS） | ✅ 实测 | uart1 H5 全栈：固件下载 132 块/1.15s、HCI 序列全绿、Adapter 稳定 ON、重启持久。真根因是 vendor lib 从不断言 RTS（芯片 CTS 接在 uart1 RTS 上被禁止发送），共 10 项用户态修复，零内核改动 |
| Recovery（按住 L1+R1 开机进入） | ✅ | TF1 备份/恢复/刷卡/USB 存储/升级安装。注入点已移至 TF1 检测之后（2026-12-01 修复启动时序阻塞，实机回归：正常开机与 recovery 进入均通过）。基于 [gtr85566-coder/rocosrg35xxhrecovery](https://github.com/gtr85566-coder/rocosrg35xxhrecovery) 移植，感谢原作者的 recovery 实现；移植实录见 docs/RG35XXPLUS_RECOVERY_20261129.md |
| 首启默认桌面 AT4K | ✅ | 一次性供给（`roc-default-home`）：写 HOME 角色后落标记，用户此后任何选择永久优先 |
| 单 HOME 精简 | ✅ | 移除 RGSPLauncher 与 Launcher3QuickStep（约 8.7M），镜像仅 AT4K 一个桌面 |
| 卡刷包可复现 | ✅ | 同环境两次 pack 逐字节一致（仅 ext4 固有时间戳差异）；`ROC_USE_004_BOOT` + `E2FSPROGS_FAKE_TIME` 固化 |

仍在开发清单上：**纯 WPA3-SAE**（v5.12 驱动已编译，阻塞于 4.9 内核 nl80211 缺 external-auth API）与 **OTG 主机模式**（内核/DTB 层，公开构建不覆盖）。编码路径与长尾格式（mjpeg/mpeg4/vc1/wmv 等）未接线，按 cupid 声明清单逐波扩展。

完整实录（逐项修复、制品清单与哈希、实测性能、CedarX/VPU 分层侦察与蓝牙排障全记录）见 [Rosetta 构建实录](docs/ROSETTA_BUILD_20261125.md)。

## 反馈

通过 [Issues](https://github.com/LPF970915/H700Android/issues) 提供机型、完整镜像文件名／哈希、触发步骤、是否刚熄屏或合盖，以及可用日志。请去除设备标识和账户、网络信息；重启后的暂时恢复不能独立证明故障已修复。
