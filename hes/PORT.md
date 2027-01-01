# HONOR WIN Pad · HES-W00

Experimental UniXNU board port for the HES-W00. The tablet has reached Finder. Rendering, touch and stability are still under investigation. Start with the offline tests below. The repository contains source code and fixtures only.

目标是 HES-W00（canoe，SM8850P，Adreno 840），macOS 27.3 开发版 26C5035r，16 KiB 逻辑页和 4 KiB 硬件翻译页，日用横屏 2304 × 1440，活动 165 Hz。只读系统卷和测试账户。JAiJ4P 首启后再次启动失败，暂停持久化。当前 [orMBZA](BALDUR.md#ormbza-实测) 使用临时 Data。桌面可用，开机采集的移动段约 108 帧/秒，点击仍有长帧。[系统文件七路首读](ufs/CANOE-MCQ.md#ormbza-实测)实测物理流量 713 MB/s。面板和内存布局取自一台设备。更换设备时要重新核对面板、触控、内存保留区和存储几何。

## 实机记录与已知问题

**2027-01-02 更新**　[YGn1MX](DRIVERS.md) 已进 Finder，Mac 和平板均确认 USB 5 Gb/s。当前使用临时 Data，原 16 GiB 分区保持不变。板级产品信息与系统兼容标识分开。个人构建如指定配对探测记录，会在私有启动镜像中包含该设备的可读序列号，不能作为公用刷机包发布。详见[完整审计](AUDIT-61b17e2.md)。

**2026-12-25 更新**　`vHEsMQ` 和 `cSj5ll` 均已到达 Finder 和 Dock，触控能够上报，用户仍报告拖动很慢、壁纸迟迟未出现，`cSj5ll` 打开应用也很慢。两版均未通过桌面验收。前 210 秒内，UFS 完成队列短等待的均值从 14.74 µs 降到 1.12 µs，设备记录的首次换帧分别为 47.091 秒和 47.164 秒。见[实机对照及复查命令](DESKTOP-15DGbk.md)和[存储测量说明](ufs/CANOE-MCQ.md)。当前实验未更改默认存储等待策略。

**2026-12-23 更新**　主测版 `cdSceD` 停在进度条，主机未收到系统日志。对照版 `HyCcrc` 仍然黑屏，用户报告机身发烫，测试停止，随后用户重启回安卓。两版均未通过桌面验收。不能单凭是否枚举出 USB 日志来判断图形配置的成败。

- 对照版的系统 USB 在重启约 35 秒后出现。以 USB 出现为零点，41 秒见首次画面传输，75.7 秒见 Finder 和 Dock 的启动标志。80.78 至 573.64 秒连续 84 份完整样本中，WindowServer 成功提交数保持 34，错误数保持 0。
- 第 31～33 帧的已知写入围栏均完成，源网格和中央采样均全黑，与复制副本一致。第 32 帧全屏只有 84 个非黑像素。没有采到旧版第 95～97 帧对应的场景。
- Goodix 第二布局原始帧启动成功，采到类型 10 矩阵和基线。首条触点记录早于 HID 配对，之后出现触点输出异常和正文校验失败。尚未确认桌面能接收触摸。
- 完整 PDP 样本中 TSENS 最高 84.1°C，机身和电池温度未知。约 403 秒首次收到 Jetsam 空闲退出，晚于最早的黑帧。没有收到本轮 panic。

### 较早的 8c78Tu

首次启动和自动重启后是两个独立样本。下列 USB 时刻均从第二次启动的系统接口出现时算起。

| 项目 | 实机证据 | 尚需验证 |
| --- | --- | --- |
| 启动 | 约 9.5 秒出现 WindowServer 和 loginwindow，41.6 秒首次送显，70.4 秒见 Finder、Dock 进程 | 壁纸加载慢。只有左侧菜单可见，右侧菜单、桌面图标和 Dock 缺失 |
| 合成与显示 | 第 95～97 帧各抽样 1440 点，源帧非黑点为 1216、6、1216。第 111～113 帧中央均为 0/1024。源帧与送显副本在这些采样点一致 | 黑块和明暗交替在拷贝前已出现。尚无逐像素结果能区分合成器、GPU 命令和缓冲区复用的影响 |
| Goodix 触控 | 注册 IRQ 后出现无效帧头、解码失败和坏帧。HID 后续完成配对，仍无有效触点记录 | 需要检查真实中断边沿、版本响应、完整帧校验及抬起事件 |
| 重启 | 第一次启动的屏幕报告禁止抢占净时长 7.160 ms，超过 5 ms 限值。报告地址在超时处理函数内 | 未获得开启该临界区的完整调用栈。第二次启动的 USB 日志无法补齐第一次崩溃的调用链 |
| UFS | G5 双通道，10 个队列有完成记录，深度 64，观测峰值 34。前 200 秒物理读 37.09 MiB/s，需求读 33.75 MiB/s | 这是启动混合负载。ITS 目标使能未确认，ESI 未启用，BCM 确认值为 0。尚缺同负载原厂对照 |

## 当前源码的修正

[FB 和 FD 双配置启动镜像](DESKTOP-15DGbk.md#fb-和-fd-双配置启动镜像--2026-12-25)已完成等长内核替换和成品离线回放。`aeX6G8` 带 Goodix，`g7D0GN` 关闭触控。两份候选均未刷机，未重新运行全量预检。

[2026-12-25 双配置验证](DESKTOP-15DGbk.md#goodix-启动阶段与双配置内核--2026-12-25)已覆盖带 Goodix 和无触控版预链接内核。`HES_KERNEL_ONLY=1 HES_GOODIX=1 bash hes/build-rmy-control.sh` 与 `HES_KERNEL_ONLY=1 bash hes/build-no-touch-control.sh` 均跳过登录卷准备和打包。新版 USB FB 包携带触控启动阶段，旧日志的 `goodix=unknown` 表示配置未知。尚无新版 FB 和 FD 的实机记录。

[VFUQIq 已刷入一次](DESKTOP-15DGbk.md)，用户确认黑屏。连续 12 个观测点的 WindowServer 提交和返回都为 37 次。配对后已采到 HID 上报成功，未验证桌面响应。离线已复现并修正配对晚到时按住漏报、单次坏帧后基线重学导致漏触。桌面黑屏原因仍未确定。

[Sri8VA 候选](DESKTOP-15DGbk.md#sri8va-候选仅去掉-ca-节流参数--2026-12-23)仅去掉 `ca-triple-buffer=1`、`ca-free-wakeup=1`、`ci-mps=0`，其余载荷与 VFUQIq 逐字节相同。实机已能画出 Dock、通知与对话框，但壁纸为黑；随后因 `maintenance_ack_ipi` 中断处理器超过 500 µs 触发 `HES LATE PANIC`，触屏无响应，第二次启动的 USB 日志在桌面阶段前断开。[Ub36HZ 候选](DESKTOP-15DGbk.md#ub36hz-候选延迟中断屏蔽门限-8-ms--2026-12-23)在该版基础上只新增 `ml-timeout-interrupt-masked-b=8000000000`。19:59 刷入 Ub36HZ 后桌面（菜单栏、Finder 回收站窗口、Dock）完整渲染，中央仍停在 Keyboard Setup Assistant 且壁纸黑；采集到 WindowServer 首次提交 `rc=0`，但 USB 日志在 89.1 秒（WindowServer/loginwindow 启动点出现 `MARK USB SETUP_PENDING` / `MARK USB REARM RESET` 及 EP0 `e00002ed` 后）再次断开，未采到 THP 与壁纸阶段。

- [UFS 调频](ufs/canoe_perf.h) 从启动即按 5 ms 窗口统计命令，取消等待 Dock 期间单次读盘请求最高档的行为。芯片温度达到 80°C 或读数缺失时撤销自己的加速请求，至少 1 秒且读数回落至 72°C 及以下后才允许重新加速。
- [Goodix 与 HID](package/HesTouchFilter.h) 在完整校验的前提下为一次正文错误重读整帧。沿用 Iceland 过滤和移动限速，适配荣耀的触点编号及坐标，7 个及以上同时触点会被过滤。记录实际 HID 报告结果。
- [WindowServer](gpu/ws_activity.py) 分别统计提交入口、首次获锁和返回，以及围栏等待和送显接口的调用、返回。USB F9 使用独立计数器，跨线程采样有时差。报告只在两次有效采样完全相同时提示未返回的调用数。新增的 [FD 采样和看门狗对比](DESKTOP-15DGbk.md#桌面提交与看门狗回放--2026-12-25)已通过离线验证，尚无实机 FD 样本。

此前已纳入两版的改动如下。

- [显示同步](display/surface_probe.inc) 修复了一个可离线重现的时序缺口。旧路径首次等待返回就绪后，即使后续查询发现 Surface 仍有写入，也可能直接拷贝。现在每次映射源帧都查询写入状态，等待后重新查询，向 DPU 提交私有副本前再检查一次。写入尚未完成、提交锁忙或复制期间写入发生变化时，保留上一帧并延至下一次垂直同步。旧实机日志没有同帧的完整围栏数据，尚不能把中央黑块归因于此。
- [Adreno 840](gpu/hes-a840-render.patch) 按芯片选择窗口裁剪、图层数组、LRZ 和 MRT 寄存器。旧版在模拟小图层切回全屏时保留了错误裁剪范围。新版覆盖内联状态与分组绘制状态、混合格式和多种目标尺寸。实际像素仍需实机确认。
- [触控](package/HesGoodix.cpp) 按原厂版本和描述符选择帧布局与命令地址，核对校验和、命令回显及应答，再检查矩阵、基线和触点。两种布局均通过模拟 SPI 回放。启动命令成功也需要实机验证点击、拖动和抬起。
- [抢占诊断](patches/xnu/hes-preempt-trace.patch) 在启用 `hes-preempt-trace=1` 的开发内核中，24 MHz 时基且原限值为 5 ms 时，分别保留净时长落在 [5, 10) ms 与 [10, 15) ms 的首条有效记录。达到 15 ms 仍走原超时处理。此设置改变了容错行为，临界区耗时仍需定位。
- [UFS](ufs) 实现异步 MCQ、S1 地址转换、DMA 和预读。当前实验不向持久化 Data 写入。并发工作线程的累计等待时间可以重叠。

### Iceland 显示对照

HES 与 OPD2513 共用 SM8850P 和 Adreno 840。Iceland 的[验证记录](https://github.com/zhangxucheng018/UniXNU-iceland/blob/ed9dc17c91cfc994d755c8bc76c2de70aed3c20d/porting.toml#L165-L174)覆盖 WindowServer 和安装进度画面，仍列出交互桌面的调优项。HES 使用本机面板、显示寄存器、触控和原厂 GPU 固件。直接照搬 OPD2513 的 DSI 地址会把 HES 的 DP 区域当作 DSI。

在具备完整私有构建输入的工作区，`HES_ICELAND_DISPLAY=1 bash hes/build-quiet-desktop.sh` 使用 [Iceland 的两处 QuartzCore 改动](https://github.com/zhangxucheng018/UniXNU-iceland/blob/ed9dc17c91cfc994d755c8bc76c2de70aed3c20d/board.toml#L118-L121)，涉及 8 位 BGRA 和图层更新区域。另与 [v15 启动记录](https://github.com/zhangxucheng018/UniXNU-iceland/blob/ed9dc17c91cfc994d755c8bc76c2de70aed3c20d/evidence/full-6subsys-v15-boot.log#L469)对齐 19 项共用图形参数，其中新增 `fb-gpu=1`、`fb-bgra=1` 和 `gpu-bundle-system=1`。默认设置 `HES_ICELAND_DISPLAY=0` 保留原格式选择和插件路径。旧开关 `HES_CA_BGRA=1` 现在启用整组配置。该组实验无法单独判断每一项的贡献。

两份成品的内核、GPU 插件包、信任缓存与临时 Data 相同。可用 `python3.14 -B hes/scripts/test-iceland-display.py --images "$experiment" "$control"` 从两份 boot 镜像中直接解包复核。实验版使用本项目的 NativeMetal 插件，未验证与 Iceland 实机使用的二进制完全一致。

用 [frame-report.py](scripts/frame-report.py) 和 [login-display-report.py](scripts/login-display-report.py) 从标准输入读取同一次采集的 `events.txt`。前者把 `FLOW`、`TAP` 与 `RT`、`MIX` 按 USB 实例、帧序号、匿名缓冲区标识及围栏匹配。后者区分插件视图、纹理导入、触控及进程启动。丢失、重复或冲突的记录不用于推断三帧写入完成。命令摘要只描述首层命令中首次直接绘制之前的显式状态，不能证明最终目标或实际渲染像素。

## Offline tests

Run from the repository root with Python 3.11 or later, Bash, Clang with ASan and UBSan, and a tool that can read Mach-O symbols. On macOS the IOKit reader also needs Xcode and the macOS SDK. Other hosts use `llvm-nm` and skip the reader build. The USB protocol tests still run. The first command needs no extra checkout, proprietary input or connected device.

```sh
PYTHON=python3 bash hes/test-offline.sh
```

The base suite runs USB log parsing, DPU simulation, touch and HID pairing, asynchronous UFS, SMMU and storage tests. The UFS runner reports an optional external comparison separately. Assertions must be enabled.

For the extended suite, use a fresh checkout. The setup command downloads pinned public dependencies into ignored directories and refuses to overwrite existing trees. Tests run locally after setup.

```sh
bash hes/prepare-test-sources.sh
PYTHON=python3 bash hes/test-offline.sh --sources
```

This adds Goodix GPI and SPI tests, HID publication and late attachment, framebuffer queries, Gen8 clear, shader policy and ring submission. The host fixture exercises both the Iceland and HES packet builders. It also tests firmware submission failures and fence retirement with a mock GMU.

## Source layout and private build inputs

[Host tool selection](scripts/hes-toolchain.sh) accepts executable names or absolute paths in `PYTHON`, `CC`, `CXX` and `HES_NM`. Use an absolute directory for `HES_LLVM_BIN`. The offline tests can run without a Homebrew installation. A full boot image still requires macOS, Xcode, the matching SDK and private inputs.

Built-in defaults preserve the local workspace layout. To move private inputs, set the variables below to absolute paths. File checksums and seed checks still apply.

| Variable | Input |
| --- | --- |
| `HES_M6_SEED` | Deployed M6 external Data image |
| `HES_APP_SEED` | Original boot jobs image used when the local baseline is absent |
| `HES_KERNELCACHE` | Original mac17j kernel collection |
| `HES_SYSTEM_TRUST` | System trust cache |
| `HES_D104_INPUT` | Directory containing the D104 build inputs |
| `HES_SHIM_PYTHON` | Interpreter with the firmware replay dependencies |

The repository root retains the UniXNU fork. The HES build scripts resolve a separately pinned `upstream/` next to `hes/`. The test setup checks out only the modules used by host tests. A full development workspace also needs the other pinned submodules, the SoC feed, matching OS files, UEFI trees, host tools and board-specific staging files.

| Path | Source | Revision or patch |
| --- | --- | --- |
| `upstream/` | [UniXNU](https://github.com/UniXNU/UniXNU/tree/484b8a6c688ff05271750ee98a81ebfb4a422453) | `484b8a6c` with [build changes](patches/deps/unixnu.patch) |
| `upstream/drivers/ArmCpu` | [ArmCpu](https://github.com/UniXNU/ArmCpu/tree/13a27d44b1693cfe9073af6ab6264f8a307eccf7) | `13a27d44` with [interrupt routing](patches/deps/armcpu.patch) |
| `NativeMetal/` | [NativeMetal](https://github.com/UniXNU/NativeMetal/tree/bb5a94e9436866d5ed7327c5229421c84f547f07) | `bb5a94e9` with [Gen8 changes](patches/deps/native-metal-gen8.patch) |
| `iceland/` | [UniXNU-iceland](https://github.com/zhangxucheng018/UniXNU-iceland/tree/ed9dc17c91cfc994d755c8bc76c2de70aed3c20d) | `ed9dc17c`, A840 reference |
| `sheng/` | [UniXNU-sheng](https://github.com/UniXNU/UniXNU-sheng/tree/2b4662bca3615c412d73f565cc78d0d57639986e) | `2b4662bc`, HID helpers |
| `ShengHidInput/` | [ShengHidInput](https://github.com/UniXNU/ShengHidInput/tree/57ad33add7ec79c129c0c657307e009c2f09ff3a) | `57ad33ad` |
| `UniXNU-sm8850-common/` | [SM8850 platform](https://github.com/Sunshineix/UniXNU-sm8850-common/tree/01dc053d5bc4a8590b4f66a65761bbb998de8066) | [feeds.toml](feeds.toml) and [unixnu.lock](unixnu.lock) |
| `private/mu/` | [myron-uefi](https://github.com/Typeun/myron-uefi/tree/ce8e5e58a522d3d7fbba472ab0d70da735fbe8df) | `ce8e5e58`, source template |
| `private/silicium/` | [Mu-Silicium](https://github.com/Project-Silicium/Mu-Silicium/tree/08427148f2f344615b0106922aefdfaea6f1269c) | `08427148`, [HES generation](scripts/prepare-uefi.py) |

Keep the bundled `upstream/drivers/NativeMetal` submodule at its recorded revision. [hes_metal.py](scripts/hes_metal.py) applies the separate HES render patch automatically to a temporary copy of the top-level NativeMetal tree. Applying it twice will fail.

The experimental desktop entry point is [build-quiet-desktop.sh](build-quiet-desktop.sh). It requires an existing private staging workspace. See [proprietary-files.txt](proprietary-files.txt) and [GPU firmware digests](gpu-firmware.sha256). A public checkout alone cannot produce a bootable image. The diagnostic profile uses temporary Data, automatic login and relaxed timeout handling. Do not use it for daily work or assume its memory and storage layout applies to another unit.

When a local release and the required tools are available, [test-canoe-stack.sh](ufs/test-canoe-stack.sh) checks the UFS and touch paths. [test-hes-irq.py](scripts/test-hes-irq.py) replays timeout handling from the packed image. [test-air-tiles.py](scripts/test-air-tiles.py) checks GPU commands with local OS libraries. These tests do not flash the tablet.
