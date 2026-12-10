# HANDOFF · 交接文档（给下一个开发智能体）

> 最后更新 2026-12-01。前序智能体完成了 patch1–patch3 全链路
> （BT/WiFi/Recovery/自启/一键发布）。本文档是唯一的完整交接入口，
> 配合 `docs/SETUP-dev.md`（环境地图）、`docs/WORKSPACE_RECOVERY.md`
> （灾备）、`docs/ROSETTA_BUILD_20261125.md`（全部排障实录）使用。

## 0. 重装系统后从零恢复（Runbook · 2026-12-10 版）

**Mac 格式化会丢的只有宿主层**：OrbStack 及其容器定义（镜像已导出）、
gh/ssh/adb 凭据（已备份）、Documents 符号链接（一条命令重建）。
**外置盘 MORE 上的一切原样存活**：git 真源（/Volumes/MORE/35xx-plus）、
/work 构建盘（roc-build.ext4.img：源码树/构建输出/keys/ccache 全在）、
官方镜像基线、容器镜像 tar、patch7/8 资产、host-backup 凭据备份。

前置安装：OrbStack（含 docker，确认 Rosetta 启用）、git、python3、gh、
adb（platform-tools）、Clash Verge（gh 上传走本机代理，端口见 `scutil --proxy`）。

```sh
# 1) 凭据恢复（host-backup/ 在 /Volumes/MORE/roc-build/，含私钥勿外传）
mkdir -p ~/.ssh ~/.android
cp /Volumes/MORE/roc-build/host-backup/id_ed25519* ~/.ssh/ && chmod 600 ~/.ssh/id_ed25519
cp /Volumes/MORE/roc-build/host-backup/adbkey* ~/.android/
ssh -T git@github.com          # 应问候 leisurehuang
gh auth login                  # 交互登录（或 gh auth token 方式）

# 2) 符号链接（唯一约定入口，所有文档/脚本按此路径工作）
ln -s /Volumes/MORE/35xx-plus ~/Documents/35xx-plus

# 3) 容器复活（镜像已烘焙全部 apt 依赖；约 1.33GB tar 已备份在 roc-build/）
docker load -i /Volumes/MORE/roc-build/roc-build-deps-image.tar.gz
docker run -d --name roc-build --privileged --platform linux/amd64 \
  -v /Volumes/MORE:/more -v /Users/lei/Documents/35xx-plus:/mac \
  roc-build:deps sleep infinity

# 4) /work 复活（loop 挂载 + swap——跳过这步 /work 是空的）
bash /Volumes/MORE/roc-build/start.sh

# 5) 验证三件套
release.sh --doctor 2>&1 | tail -3      # 期望 1798 文件零漂移 + binding 一致
git -C ~/Documents/35xx-plus/H700Android status --porcelain | wc -l   # 期望 0
adb devices                             # 插设备；恢复过 adbkey 免授权

# 6) 之后一切按本文档第 4/6 节日常循环与发布管线走
```

兜底：若 docker load 不可用（如换架构），按 SETUP-dev 第二节从
ubuntu:24.04 重装 apt 依赖重建 roc-build:deps（约 30 分钟，清单在该节）。
若外置盘损坏：灾备重建见 WORKSPACE_RECOVERY.md（android.tar.gz 基线 +
overlay 全量 prepare，代价 12-20h 编译）。

## 0a. 开工前必读的三条铁律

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

## 4. 待办清单（2026-12-10 状态对齐）

| 任务 | 状态 | 备注 |
| --- | --- | --- |
| VPU 系统级硬解 | ✅ **已上线** | patch4 起随镜像（MediaCodec→allwinner 组件，H.264/HEVC/VP9 三格式实测）；长尾编码格式按 cupid 声明逐波扩展 |
| 全机型摇杆（issue#4） | ✅ 已发布 | patch7 修复并实机验证模块链路；**真 40XX 硬件游戏内确认等待社区反馈** |
| 纯 WPA3-SAE（v5.12 驱动） | ⏳ 未开始 | rtl8821cs-v512/ 目录仅有早期驱动编译探索，正式工作未启动；阻塞点：4.9 内核 nl80211 缺 external-auth API |
| OTG 主机模式 | ⏳ 未开始 | 内核/DTB 层，需 longan 内核路线 |
| 双击 Menu 后台管理器 | ❌ **已放弃** | 决策 2026-12-10；实验源码存 taskmanager-holdout/（唯一副本），随本状态一并退役 |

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
