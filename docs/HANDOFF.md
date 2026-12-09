# HANDOFF · 交接文档（给下一个开发智能体）

> 最后更新 2026-12-01。前序智能体完成了 patch1–patch3 全链路
> （BT/WiFi/Recovery/自启/一键发布）。本文档是唯一的完整交接入口，
> 配合 `docs/SETUP-dev.md`（环境地图）、`docs/WORKSPACE_RECOVERY.md`
> （灾备）、`docs/ROSETTA_BUILD_20261125.md`（全部排障实录）使用。

## 0. 开工前必读的三条铁律

1. **Mac 仓库是唯一真源**：`~/Documents/35xx-plus/H700Android`（origin =
   fork `leisurehuang/H700Android`）。容器内 `/work/H700Android` 只是镜像，
   发布前同步到同 HEAD。构建树 `/work/android` 的受管文件由
   `source-manifest.json` 逐文件哈希锁定（issue#1 原生绘制器后 1798 项）。
2. **manifest 只经 `tools/public_build/manifest_tool.py set` 修改**
   （固定序列化契约；手改 json 会产生键序/缩进万行伪 diff 并分裂两份副本）。
3. **发布只走一键管线**：`/Volumes/MORE/roc-build/release.sh`
   （canonical: `tools/release/release_rg35xxplus.sh`）。先 `--doctor` 后
   全跑；上传需显式 `--upload`。内容门禁（11 项断言）在 pack 内强制执行，
   严禁 `ROC_SKIP_CONTENT_GATE=1` 出正式包。

## 1. 环境拓扑与复活

| 资产 | 位置 |
| --- | --- |
| 构建容器 | OrbStack 容器 `roc-build`（x86_64 Rosetta），bind: `/mac`=Documents、`/more`=MORE |
| /work | **loop 挂载**的 `/Volumes/MORE/roc-build/roc-build.ext4.img`（200G ext4）——不是 docker mount！ |
| 设备 | RG35XX Plus（serial 6c00107165434742192），adb 无线/USB 均可，eng 变体可 adb root/remount |

复活顺序（Mac 重启/换盘后）：插外置盘 → `open -a OrbStack` →
`docker start roc-build` → `bash /Volumes/MORE/roc-build/start.sh`
（loop 挂载 + swapon，**跳过这步 /work 就是空的**）→ `release.sh --doctor`。

拔盘前：杀构建进程 → `docker stop roc-build` → 退出 OrbStack（否则 dissent
eject）→ 才能弹盘。

## 2. 构建与发布的实操坑（全部实测踩过）

- **lunch 需要** `export ROC_RELEASE_KEYS_DIR=/work/keys`（必须用这个直值，
  不能用 `.private-signing` 符号链接路径——否则 env 不匹配触发全量重编）
- **镜像聚合阶段需要** `LD_LIBRARY_PATH=/work/android-out/host-compat/lib:...`
  （NOTICE 工具等 host prebuilt 依赖）
- 增量构建命令：`cd /work/android && source build/envsetup.sh && lunch
  roc_os_release_candidate-eng && make systemimage -j8`（OUT_DIR=/work/android-out）
- 构建被杀后 ninja 可能假报 "no work to do"：删
  `$OUT/target/product/*/obj/PACKAGING/systemimage_intermediates` + staging
  旧副本再跑；真正的兜底是内容门禁
- `pkill -f soong` 会自杀（自匹配）；用 `pgrep -f '[s]oong_ui|[c]kati'` 方括号技巧
- docker exec 写文件用 `docker exec -i roc-build sh -c 'cat > 路径' < 本地文件`
  （`docker cp` 对部分路径失效；`<<heredoc` 会被外层 shell 吃掉 `$()`）
- 大量读 /work 时 docker exec 会超时（Rosetta 慢），加大 timeout
- exFAT 外置盘会不断生成 `._*`/`.DS_Store` 幽灵——随见随删，已进 .gitignore
- **gh 上传资产必须走本机代理**：`uploads.github.com` 在本网络直连超时
  （github.com 本体可达）。上传前 `export HTTPS_PROXY=http://127.0.0.1:7897
  HTTP_PROXY=http://127.0.0.1:7897`（Clash Verge，端口以 `scutil --proxy`
  实测为准）；git push/gh api 不受影响
- 升级包 zip 结构：`META/MANIFEST`（format=1 + 双 sparse sha256）+ sparse
  system/vendor；recovery 端流式校验后才写分区

## 3. 发布资产与历史

- 当前 release：fork 仓库 `v0.0.4-patch6`（patch5 保留；patch6 = HDMI 音频路由修复 + Recovery v2（TF1 /sdcard 直读升级）+ 关机充电部分修复，详见 docs/PATCH6_20261205.md；main 已合并至 90d0ae6）。
  卡刷包 `78a20d90…`、升级包 `28d51b16…`、boot-fixed-v2.img `6f630b78…`（可选，仅换 recovery v2；boot 其余未动 c239f4e6）。
  哈希纪律：notes 必须回填，旧哈希资产下架。
  **已知未闭环**：issue #1 充电屏 enforcing 下不显示（部分修复已发布；调试记录与下一步见 docs/ISSUE1_CHARGER_SCREEN_20261204.md 与本文第 4 节 issue-1 行）；issue #2 HDMI 修复已实机验证并关闭。
历史 release：patch5（12-03：WebView 153 + LeanKeyboard + vendorimage 管线）、patch3（12-01：recovery boot +
  自启修复）。boot-fixed.img v1 `c239f4e6…`（被 v2 取代前保留）。
- 事故史（防重蹈）：①patch3 首发 stale system.img → 内容门禁诞生；
  ②recovery 注入卡 logo（init 注入点在 TF1 检测前）→ 注入点后移
  （`inject_init.py`）；③导航服务自启从未真正工作（APK 路径守卫错）
  →"文件在镜像里 ≠ 文件能工作"，门禁第二课。全细节见
  `docs/ROSETTA_BUILD_20261125.md` 与 `docs/RG35XXPLUS_RECOVERY_20261129.md`。

## 4. 待办清单（按建议优先级）

| 任务 | 素材/位置 | 技术上下文 |
| --- | --- | --- |
| **issue #1 关机充电修复（patch6 后新增原生绘制器，待实机验证）** | `docs/ISSUE1_CHARGER_SCREEN_20261204.md`（根因/方案/三轮验证 + 12-06 取证全记录） | 充电模式三断链已修并发布 patch6（hw rc / process_key 空指针 / selinux 三层授权）。12-06 对发布镜像逐层取证：**patch6 的文件、xattr、rc、编译策略全部正确**（含 precompiled_sepolicy 已编入全部授权；fb0/rootfs/sysfs 是 patch5 时代存量授权）——"enforcing 残留拒绝"在镜像层面无法再定位，剩下的是脚本动态链（shebang 解释器、toybox fork/exec、rootfs 读）未在实机复核。healthd 不画图定型为 BSP `screen_on` 门恒 false（与 SELinux 无关），未改。**新增修复：`roc_charge_screen` 原生 ELF**（纯 syscall 渲染同款六帧，`tools/test_charge_screen_geometry.py` 6/6 逐字节一致；执行链每环均有实机或策略实证），rc 以 `roc-charge-screen-native` 与脚本并存（同像素双保险）；门禁 +3 断言、manifest 锁同步。下一步：构建机出包 → 实机充电开机看充电屏；仍不显示则用 `ctl.start roc-charge-screen` / `ctl.start roc-charge-screen-native` 分别探针抓 dmesg |
| ~~用户验证新升级包/卡刷包~~ **✅ 已验证（12-01）** | release v0.0.4-patch3 资产（12-01 修复版） | 全新 TF 卡整卡刷实测通过：**导航自启三证据全过**（长按 Menu=快捷设置 / 应用内 B=返回 / 应用内 Menu=桌面），零 userdata 残留首启即生效；默认桌面/WiFi 扫描/BT 扫描同步确认。release 页已附实测注记，程序见 `docs/PATCH3_FRESH_FLASH_VERIFICATION_20261201.md`。遗留小项：WiFi 混合 AP 实连、recovery 进菜单（回归确认级，非阻塞） |
| ~~双击 Menu 后台管理器~~ **已放弃（12-01）** | `~/Documents/35xx-plus/taskmanager-holdout/`（**NOTES-20261201.md** 全记录） | 真机三轮定位后用户决策放弃——小内存设备无必要：①`ro.config.low_ram=true`，AMS 秒杀后台缓存进程（events 日志实锤）；②服务实跑 `platform_app` 域，SELinux 只许读同域进程 /proc，原设计注释声称的 su 域映射在树里不存在；③adb 注入键不进无障碍过滤器（验证必须物理按键）。期间修复 5 个真 bug（轴输入直译/焦点持有/prefs 读写/泄漏面板/杀灭诚实回报，诊断 APK 留档 built/），设备已恢复 release 版。**模块陷阱仍需记住：导航真身是 source64 的 ROCNavigation**（rgsp/RGSPNavigation 被 filter-out，改错目录产物进不了设备） |
| ~~VPU 系统级硬解接线~~ **✅ 已接线并发布 v0.0.4-patch5（12-03，含 WebView 153 与 LeanKeyboard）** | 实录 `docs/VPU_WIRING_M0W4_RESULTS_20261201.md`；ABI 补丁 `/Volumes/MORE/roc-build/binary-fixes/20261201-cedarx-abi/` | H.264/HEVC/VP9 三格式 MediaCodec 硬解全通（实机分量级 62–64fps 零崩溃）。根因：上游 androidq_64 三个"64 位"库实为 32 位 ELF（已换 amm60_64 正确版）；cedar_dev 权限 0660 mediacodec 进 ueventd；管线修复 vendor.img 此前从不重打（已接 make vendorimage+断言）；门禁扩 17 项。**整包上电回归已通过（12-02：分区直写实机，三格式 61.9–64.8fps 零干预全过，release notes 已回填）**；发布管线外置盘依赖 binary-fixes 目录（doctor 已强制校验哈希） |
| **纯 WPA3-SAE** | `~/Documents/35xx-plus/rtl8821cs-v512/`（v5.12 驱动已编译） | 阻塞点：kernel 4.9 的 nl80211 无 external-auth API；当前 supplicant 关 SAE 编译（kati 泄漏已修，见实录） |
| **OTG 主机模式** | 需 longan 内核路线（`/work/longan` 2.4G） | 内核/DTB 层，公开管线不覆盖 |

## 5. 设备与账号

- 设备当前系统 = 12-01 修复版 system（自启脚本为手动直推版）+ 修复版
  boot（含 recovery）。userdata 有导航服务启用设置 + 默认桌面 AT4K。
- GitHub：gh 已登录 `leisurehuang`（fork 的 push 权限走 Mac 的 ssh key）。
  官方上游 `LPF970915/H700Android`（只读参考，勿推）。
- 私钥：容器 `/work/keys`（dev-keys 自签，勿入库勿外传）。

## 6. 已知限制（对用户的话术）

纯 WPA3 不可用（驱动 v5.5.1 限制）；VPU 系统级硬解未接线（CedarX 直连
可用）；OTG 未解；热重启后 SDIO 可能需物理关机复位；eng 变体含 adb root
不建议安全敏感环境。

## 7. patch8 · 关机充电闭环与 Lid 门控（2026-12-10）

- issue#1 关机充电**全链路闭环**：PR #3 原生绘制器（roc_charge_screen，
  像素六帧 6/6 一致，与脚本链并存双保险）+ 首刷实机验证挖出的两处
  运行时断点修复（ff3ab36）：①充电服务补 `graphics` 补充组——fb0 为
  system:graphics 0660，root 非属主开它需 DAC_OVERRIDE 而 charger 域
  无此授权（**permissive 通过/enforcing 失败的历史谜题即此**，脚本链
  同受影响）；②电量节点为 `axp2202-battery/capacity` 非 battery/。
  实机验证动画显示，issue#1 已关闭
- issue#6 Lid 门控（ro.boot.roc_clamshell==1 硬门控）随 patch8 入镜像；
  修复 commit e0f64f6
- 教训入库：**活体探针法**（ctl.start 服务 + /proc/pid/fd + dmesg AVC）
  比"刷了再看"快一个数量级；门禁两次拦截真事故（patch7 摇杆模块、
  patch8 漏 vendor）；"容器仓库滞后"是树同步事故之源——**拷树文件前
  必须先把 /work/H700Android 同步到与 Mac 同 commit**
- patch8 资产：升级包 4f040173…（587,701,894 B）/ 整卡 defb8ded…
  （671,824,557 B）；notes 见 docs/releases/v0.0.4-patch8-notes.md
