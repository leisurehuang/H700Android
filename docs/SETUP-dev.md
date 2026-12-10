# ROC OS 本地开发环境配置指南

> 基于 LPF970915/H700Android（0.0.3，2026-11-17）+ 作者公开构建指南整理；
> **2026-12-01 更新至实际落地状态**（社区构建者：Apple M4 + OrbStack Rosetta，
> RG35XX Plus 实机，patch1–patch3 全链路已走通）。

## 零、总体认知：你要管理的三块资产

| 资产 | 位置 | 状态 |
| --- | --- | --- |
| Git 修改层仓库 | `~/Documents/35xx-plus/H700Android` → fork `leisurehuang/H700Android` | ✅ 与构建容器内 `/work/H700Android` 保持同 HEAD |
| 大文件（网盘→本地） | `~/Documents/35xx-plus/` + `/Volumes/MORE/roc-build/` | ✅ android.tar.gz(22G)、0.0.1/0.0.4 官方镜像、longan.tar.gz 齐备 |
| x86_64 Linux 构建机 | **OrbStack Rosetta 容器 `roc-build`**（Mac 上） | ✅ 实测全量 12–20h 可跑通，增量分钟级 |

铁律不变：**Git 管差异，大文件走磁盘**（几十 GB 不进仓库）。

## 一、当前工作区地图（已定型，勿随意改动）

```
Mac (Apple M4, APFS)
├── ~/Documents/35xx-plus/H700Android     ← Git 真源（fork；**实际位于 /Volumes/MORE/35xx-plus，Documents 下是符号链接**——整库随外置盘，插盘即用）
├── ~/Documents/35xx-plus/                ← 待办产物：taskmanager-holdout/、
│                                            rtl8821cs-v512/(v5.12 驱动待测)、
│                                            rocosrg35xxhrecovery/(上游参考)、
│                                            release-v0.0.4-patch3/(notes+哈希)
└── /Volumes/MORE/roc-build/  (exFAT)
    ├── roc-build.ext4.img                ← 200GB ext4 磁盘镜像（容器 /work）
    ├── android.tar.gz / 0.0.1 / 0.0.4 镜像 ← 灾备基线 + 管线输入
    ├── start.sh / build-launch.sh / card-test.sh / release.sh
    ├── patch3-fix/                        ← 当前发布资产本地副本
    ├── sync-out/                          ← VPU 硬解实验素材（硬解已上线，留作长尾格式参考）
    └── archive/                           ← 已归档现场（rec-build tar 等）
```

容器内（`docker exec roc-build`）：

```
/work  ← loop 挂载的 ext4（start.sh 负责；重开容器必须先跑它）
├── android/          ← 构建源码树（manifest 逐文件哈希锁定）
├── android-out/      ← OUT_DIR（soong 中间物 54G + target 16G，删了=全量重编）
├── H700Android/      ← Git 仓库镜像（发布前与 Mac HEAD 同步）
├── image-inputs/     ← 0.0.1 提取的启动资产（打包输入）
├── keys/             ← 自签 dev-keys（.private-signing 符号链接指向这里）
├── ccache/ swapfile(8G) boot-fixed.img
└── android-out/host-compat/lib  ← LD_LIBRARY_PATH 必需（镜像聚合阶段）
```

**日常复活顺序**：插外置盘 → `open -a OrbStack` → `docker start roc-build` →
`/Volumes/MORE/roc-build/start.sh`（loop 挂载 + swapon）→ `release.sh --doctor`。

## 二、算力路线（本工作区已选定 Mac + Rosetta）

| 方案 | 全量构建耗时 | 状态 |
| --- | --- | --- |
| **Mac M4 + OrbStack Rosetta x86 容器** | 12–20h（-j8 挂机） | ✅ 本工作区路线，实测跑通 |
| 云 x86 主机 / 旧电脑 Ubuntu | 2–20h | 备选，同标准管线 |
| Mac + QEMU 纯模拟 | — | ❌ 别 |

磁盘账：源码树 53G + 构建输出 72G + swap 8G + 整卡镜像中间物 ~15G（稀疏）。
镜像文件 200G 定额，`release.sh --doctor` 按稀疏实况预检磁盘。

## 三、环境初始化（新机重建时才需要；日常跳过）

容器 apt 依赖、ext4 镜像创建、swap、`image-inputs` 提取等一次性步骤见
`docs/WORKSPACE_RECOVERY.md`（灾备重建 runbook，含全部命令）。日常只与
四个工作区脚本 + `release.sh` 打交道。

## 四、日常开发循环（2026-12-01 起）

```
改源码（Mac 仓库 overlay / 树内文件）
  → 用 tools/public_build/manifest_tool.py set 更新 manifest 锁
    （唯一合法写入口；手改 json 会产生万行伪 diff）
  → 同步变更到容器 /work/android 与 /work/H700Android
  → /Volumes/MORE/roc-build/release.sh --doctor   （预检：漂移/磁盘/输入/绑定）
  → release.sh                                     （构建→回执→打包→zip→拉回）
  → 实机验证（balenaEtcher 整卡 或 TF2 升级包）
  → release.sh --upload + gh release edit（哈希/notes 回填）→ commit/push
```

安全网（不可跳过）：
- **内容门禁** `verify_image_content.py`：打包前 debugfs 内容级断言
  （11 项），"构建成功"不等于"修复在镜像里"——两次事故的教训
- **漂移守卫** manifest 逐文件哈希：树内任何未登记修改发布前必被拦下
- 设备侧快速迭代可用 eng 变体特性：`adb root && adb remount` 后直推
  /system 单文件（验证逻辑，正式产物仍走完整管线）

## 五、能力状态与待办（2026-12-01）

| 项 | 状态 |
| --- | --- |
| 蓝牙 RTL8821CS（RTS 根因 + 10 项修复） | ✅ 实测 |
| WiFi 三症状 + 5G 混合网络 | ✅ 实测 |
| Recovery（L1+R1，注入点 TF1 检测后） | ✅ 实测 |
| 导航服务自启（守卫修复） | ✅ 实测 |
| 升级免卡刷 + 内容门禁 + 一键发布 | ✅ |
| VPU 系统级硬解（H.264/HEVC/VP9） | ✅ **已上线**（patch4 起随镜像，CedarX 直连通道并存；长尾格式逐波扩展） |
| 纯 WPA3-SAE（v5.12 驱动） | ⏳ 未开始（`rtl8821cs-v512/` 仅为早期编译探索；阻塞点：4.9 内核 nl80211 缺 external-auth API） |
| OTG 主机模式（内核/DTB） | ⏳ 未开始（需 longan 内核路线） |
| 双击 Menu 后台管理器 | ✗ 已放弃（12-01 low_ram 无必要，12-10 维护者确认；记录 `taskmanager-holdout/NOTES-20261201.md`） |
| 全机型摇杆（issue#4） | ✅ 已发布（patch7 实机验证模块链路）；真 40XX 硬件游戏内确认**等待社区反馈** |

## 六、仓库实用工具（tools/）

镜像手术：`android_lp_extract.py` `android_sparse_to_raw.py` `android_bootimg.py`
`fdt_dump_props.py` `inspect_rgsp_apk.py`
公共管线：`tools/public_build/`（build/pack/record/verify 全套 + manifest_tool）
Recovery/升级链路：`tools/rg35xxplus-recovery/`（keycheck 源码、repack、
inject_init、update.sh、install-update.sh、simgstream.c、格式规范）
工作区：`tools/workspace/`（四个运维脚本）

## 七、纪律（不变）

- Git 管差异、大文件走磁盘；镜像/私钥/设备日志永不入库
- manifest 只经 `manifest_tool.py` 修改；两份仓库副本（Mac/容器）以 Mac 为真源
- 发布资产哈希一律写进 release notes；旧哈希文件及时下架
- exFAT 盘上的 `._*` 是 macOS 元数据幽灵，随见随删，不入库
