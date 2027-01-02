# `UniXNU-Honor-Win-Pad` (`4b012c0`) 迁移与后续功能开发计划

记录时间：2027-01-02（Asia/Taipei）。  
目标：按用户最新指示，切换以 `xiangyongjun/UniXNU-Honor-Win-Pad`（固定提交 `4b012c0a75a9c35283357d10c84422cf20bbc0b3`）为新基座，先在本机以 **RAM-only `hes_chain_p2.efi`** 方式验证启动与 USB3/桌面/触控/Wi-Fi，再在其上逐项修复并推进用户要求的 12 个功能。

**本阶段隔离原则**：
- 新基座独立位于 `build/honor-win-pad-4b012c0/`（分支 `hes-w00-port`），**未修改**原有 `github-checkout`（`88b99be`）、`ath12k-boundary-checkout`（`e7e898b`）、`soccp-recovery-checkout`、`fan-auto-checkout`、以及 `#55/#62/#63/#64/#65` 任何 EFI 或实测归档。
- 全程 **0 平板操作**、**0 分区写入**；继续保护 `efisp`，不刷 `boot_a/b`，不加 `-bl`。

---

## 1. 基座验证基线

- **仓库与提交**：`https://github.com/xiangyongjun/UniXNU-Honor-Win-Pad.git` → 分支 `hes-w00-port` → `4b012c0a75a9c35283357d10c84422cf20bbc0b3`（与远端 `refs/heads/main` 一致）。
- **WSL2 x86_64 离线测试基线**（`CC=gcc CXX=g++ PYTHON=python3 bash hes/test-offline.sh`）：
  - **通过（14 组）**：`test-toolchain.py`、`test-hes-sources.py`（1474 文件、20 个 UEFI 模板、SMP/EDGE 时序）、`video-recovery.cpp`、`test-boot-events.py`、`test-boot-log-sink.py`、`test-frame-report.py`、`test-login-display-report.py`、`test-od-report.py`、`test-ufs-boot-summary.py`、`test-watch190.py`、`test-desktop-watchdog.py`、`test-present-report.py`、`test-clock-report.py`、`test-app-pressure.py`。
  - **预期宿主差异（非代码错误）**：
    - WSL2 `clang++` 未安装 `libclang_rt.asan` 静态库（可用 GCC ASan/UBSan 替代）；
    - `test-hes-dpu.py` 在 x86_64 下编译 `hes/display/HesFlipTimer.inc` 第 300/323/324 行报错（含 ARM64 内联汇编 `dsb`/`isb`/`mrs cntpct_el0`），因上游默认在 **Apple Silicon Mac** 上执行该测试。

---

## 2. 上游构建链与本机输入核对

### 2.1 上游构建链（`4b012c0`）
- 入口：`hes/build-daily.sh` → `hes/scripts/package-daily.sh` → `hes/build-no-notch.sh` → `hes/build-hid-slot-ids.sh` → `hes/build-intf-120.sh` → `hes/build-fast-present.sh` → `hes/build-high-ram.sh` → `hes/build-stream-io.sh` → `hes/build-balanced-io.sh` → `hes/build-kernel.sh` + `hes/prelink-d243.sh` + `hes/daily/build.py`。
- 日用服务总装：`hes/daily/build.py`（编译 `HesServices`、`HesBattery`、`HesWcn`、`HesAdsp`、`HesRadio`、`HesNet`、`HesBluetooth`、`HesBacklight`、`HesMotion`、`HesHaptics`、`HesRgbPort`、`HesAudio`、`hes/dp/build.py`、`hes/usb/build_host.py`、`Ath12kWifi` 128 个 `.o` 等）。
- **核心架构差异**：上游假设本机是一台已配置完私有目录 `private/` 的 **Apple Silicon Mac**（使用 `Xcode`、`hdiutil attach`、本地 `private/d12-work/mac17j`、`private/d105-work/hes-system.shngroot`、`private/ufs-active.M6sKO1/` 等）；而我们当前开发机是 **Windows + WSL2**，完整 macOS 内核编译与 prelink 通过 **GitHub Actions macOS runner** 完成，并通过 `hes_chain_p2.efi` **RAM-only** 引导本机 `unixnu`（`sda65`）。

### 2.2 已有输入 vs 需在 macOS CI/本地补齐输入

| 输入类别 | 上游需要 | 本机现状 | 迁移方案 |
| --- | --- | --- | --- |
| 公开上游仓库 | `UniXNU@484b8a6c`、`ArmCpu@13a27d44`、`NativeMetal@bb5a94e9`、`iceland@ed9dc17c`、`sheng@2b4662bc`、`ShengHidInput@57ad33ad`、`SM8850@01dc053d`、`Ath12kWifi`、`QcaBluetooth` | 本地 `build/reference/` 已有 `iceland-ed9dc17`、`sheng-2b4662b`、`ath-aa9a1b0`、`qca-bluetooth-2e10ce0` | CI 工作流按上游固定 commit 直接检出并应用 `hes/patches/deps/*.patch` |
| macOS 根镜像与 trustcache | `mac17j`、`hes-system.shngroot`、`system-trust.bin`、`OS/SystemOS/App` | 本机 `D:\honor-win-macos-ipsw\work\` 已有完整 `userdata-root.img`（`OS` / `SystemOS` / `App` + 3 个 `.vroot`）、`kernel.macho.vroot`、`kernel.macho.trustcache`、`data.dbr`（以及 `raw/`、`ipsw/`） | 复用本机已验证 `sda65`（`unixnu`）布局；**不照搬**上游 `board-daily.toml` 的 `root_uuid` 或写死 LBA |
| 无线/GPU/外设固件 | `amss20/m3/bdwlan/hmtbtfw20/hmtnv20/usb-qmp` 等 | 本机 `build/fan-next/private-stock-backup/` 与 `D:\honor-win-macos-ipsw\work\hes-firmware\` 已提取私有固件 | 保持私有本地注入（打包阶段注入 `gpuaddon` 或临时 Data），**严禁提交 Git** |
| 金属插件/着色器 | `hes-a840-render-v14..v31.1`、`SkyLightShaders.air64.metallib`、`QuartzCore` metallib | 本机已有 `stage4a-a840/kernel.macho.gpuaddon.publish`（Adreno 840 Metal 可用） | 第一阶段先复用已验证 `gpuaddon` 验证新基座内核启动与 USB3/Wi-Fi；需要 v14-v31.1 时再在 macOS CI 构建 |
| 签名与加密产物 | 私有 RSA-2048 公私钥 | 本机 `D:\honor-win-macos-ipsw\work\ci-keys\`（严禁打印/提交） | 沿用现有公开仓库加密产物模式（仅上传公钥 SPKI 加密后的内核归档） |

### 2.3 本机 `unixnu`（`sda65`）与上游 `board-daily.toml` 关键差异
- 本机实际分区为 `unixnu`（`sda65`，总容量 `169,586,196,480` B，`userdata-root.img` `16.395 GiB`，`OS` `14,493,417,472` B + `SystemOS` `2,917,138,432` B + `App` `54,525,952` B + 三个 `.vroot` 摘要表，详见 `D:\honor-win-macos-ipsw\work\userdata-root.json`）。
- **必须保留**本机 `board.toml` 的 `baldur-root-partition=unixnu`、`native-ufs-root=1`、`data-persist=2` 以及 `hes_chain_p2.efi` RAM-only 打包方式，避免误触 `userdata` 或 `boot_a/b`、`efisp`。
- 重点注意 `hes/daily/build.py` 中写死的 `private/d105-work/hes-system.shngroot`（用于 `bluetooth.py` 校验 `bluetoothd` 枚举）与 `hdiutil`（仅 macOS 可用），在迁移为 GitHub Actions 云构建前需抽象成输入参数或单独拆分校验步骤。

---

## 3. 12 项目标功能在 `4b012c0` 基座上的现状与路线

| # | 功能 | `4b012c0` 上游现状（证据来自 `hes/`） | 下一步开发/验证重点 |
| --- | --- | --- | --- |
| 1 | **USB 3** | 已实测协商 `5 Gb/s`（`YGn1MX` / `F5YoQz`），含 `HesQmp.h` / `HesRoleCore.h` / `stock243.h` / `HesHostMapper.inc`（私有 IOMapper + CB3 1 GiB IOVA 保护） | **最高优先**：验证在当前平板与扩展坞上 `5 Gb/s`、键鼠/U盘读写、正反翻面与持续传输 |
| 2 | **OTG 角色切换** | 已有 `HesDualRole.h`（设备端 `cb3_243.h` + 主机端 `HesHost.cpp` + DP 共用同一个口），仍标注“反复插拔与 DMA 隔离完善中” | 实测设备模式 ↔ 主机模式切换、热插拔恢复、与电脑回接不掉速（`E60A000C` / `E60B*` 排查） |
| 3 | **Wi-Fi** | 上游标注“已联网”（`Ath12kWifi` + `HesRadio.cpp` + `HesNet.cpp` + `HesWifiCurrent.inc`） | **可结合我们已完成的 `e7e898b` checked MMIO/PCI/MHI/BHI 补丁**，注入本机原厂固件与板型/NVM 后实测扫描/联网 |
| 4 | **蓝牙** | 独立窗口可发现配件（`HesBluetooth.cpp` + `bluetooth.py` + `HesBluetoothPanel.m`）；系统设置列表/配对/音频未通 | 打通 macOS `bluetoothd` / 系统设置配对、断线重连与蓝牙音频 |
| 5 | **风扇** | `HesFan.h` 已在测试机设为 7000 rpm 并读到转速反馈（`HES_CHASSIS`） | 接入自动温控闭环、起停滞回、息屏停转与看门狗保护，做实机温度/噪音/长稳验收 |
| 6 | **灯效（机身背灯）** | `HesRgb.h` / `HesRgbWorker.inc` / `HesLighting.m`；`M0JBft` 已把灯效供电与 ADSP/音频解耦，实机“机身背灯未亮” | 按 `MARK DAILY RGBRAIL` 日志排查供电、SUID 清单与控制器协议 |
| 7 | **外接显示器（DP Alt Mode）** | 已有 `hes/dp/` + `HesWcdSwitch.cpp` + `HesPll.inc`；`YGn1MX` 已检测到外屏但曾报 `E60A000C`/无信号 | 用实际 DP/HDMI 转接线抓取 `WCDPATH`/`DPTRACE`/`DPAHIST`/`DPHEAD`，推进到出图、热插拔与外屏音频 |
| 8 | **UFS 持久化** | 已有异步 MCQ + S1 直读（`713 MB/s`），但 `JAiJ4P` 曾首启后复启失败，**上游当前仍退回临时 Data** | 定位 `JAiJ4P` 二次启动失败根因；仅在充分备份与单次可控验证后再设计独立测试 Data 分区（**严禁破坏原厂或现有 `unixnu` 系统卷**） |
| 9 | **深度睡眠** | 上游当前仍以显示亮灭 + `idle-power`/`C4` 为主，未实现完整真休眠 | 依赖 USB/Wi-Fi/触控/ADSP 全链路 suspend/resume 稳定后再逐项攻关（PSCI/SS3 + 唤醒源） |
| 10 | **摄像头** | 上游无完整可用相机采集链（仅我们旧工程有 `HesCamera` 只读 census） | 保持排在基础外设稳定之后，从 CAMCC/CCI/CSIPHY/Sensor 上电与原厂固件逐层打通 |
| 11 | **快充** | 上游 `HesBattery.h` 含 `qti_battery_charger` + `adsp_battery` OEM 48B 电量与 `usb_mv`/`usb_ma` 只读读取；未验证 PD 快充功率协商 | 先打通精准电量与实时电流电压，再核对 PD 协商与快充状态 |
| 12 | **Apple ID & AirDrop** | `HesDevicePanel.m` / `identity.py` 分离了板级身份与系统标识；AWDL/Apple ID 登录尚未完成 | 依赖 Wi-Fi 稳定联网、BT 原生系统服务、正确序列号/MLB/ROM（仅本地私有注入，不公开）与 AWDL 桥接 |

---

## 4. 下一步执行顺序（Phase 2）

1. **搭建隔离云构建工作流（推荐先做，无需碰平板）**：
   - 将 `4b012c0` 的关键 USB3 双角色/主机栈（`HesQmp.h`、`HesRoleCore.h`、`HesDualRole.h`、`HesHost.cpp`、`HesHostMapper.inc`、`HesHostPages.h`、`HesWcdSwitch.cpp`、`stock243.h`）以及上游 `daily` 驱动层按模块迁入 GitHub Actions macOS runner 可构建的工程分支（保留我们本机 `unixnu` `sda65` 挂载与 `hes_chain_p2.efi` RAM-only 打包机制，不刷 `boot_a/b`）。
   - 或者先建立独立私有/分支工作流直接编译 `4b012c0` `hes/daily` 核心对象并与本机 `unixnu` 启动层链接（**先验证最小可启动内核，避免一次性全量移植带来难以定位的冲突**）。
2. **首次 RAM-only 启动验收基座**：重点测 USB 3（`5 Gb/s` + 键鼠/U盘/翻面）、桌面/触控、Wi-Fi（结合本机私有固件）。
3. **在稳定新基座上逐项修复与完善**：按 `USB3/OTG → 风扇/灯效 → 蓝牙 → 外接显示器 → 快充/精准电量 → 深度睡眠 → UFS 持久化 → 摄像头 → Apple ID/AirDrop` 顺序推进，每项独立提交、测试、记录实机证据。
