# HES 光标后黑屏与登录对照

本轮仅离线验证。[候选 Ag5PKP 的检查记录](../../private/ufs-active.Ag5PKP/release/persona-tests.txt)和[打包预检](../../private/ufs-active.Ag5PKP/release/preflight.txt)保留在本地。镜像含可恢复的测试账户凭据，请勿分发。

## 已有证据

- [4C1Gos 的 USB 重放](../../private/boot-log.IZsXmb/replay.txt)中，WindowServer、loginwindow 先后启动。早期已采样的合成帧 RGB 为零。第 64 帧只有 84 个非黑像素，在左上角 (13,10) 至 (23,27)。没有记录到 Finder 或 Dock 的启动，日志存在缺口。
- PID 96 在 tick 73770 报告异常，随后出现 `_gPersonaManager != nil` 断言。五个 usermanagerd 进程以信号 6 退出。只有 PID 96 的断言和栈能直接对应，不把其余四次退出归为同一原因。
- 只读检查 26C5035r 的 usr/libexec/usermanagerd。以断言返回地址 0x10074e408 匹配 arm64e 的 0x100045408，得到装载偏移 0x709000。其余栈地址减去该偏移得到 0x100017b14、0x10002bf74、0x10002bdc4，均能对上调用点。personaLoginWithPid 经同步分发来到 0x1000174ac，0x1000178cc 读取全局管理器，空值跳到断言。keybags 目录创建成功和失败都会经过这次检查，仅凭目录名不能认定权限错误。
- 同一可执行文件在 0x10001b4a0 调用 os_variant_uses_ephemeral_storage，为真时跳过 0x10000d82c。该初始化路径在 0x10000d92c 写入同一全局变量。程序还有其他初始化入口。构建目录 stage 中的 libsystem_darwin.dylib 从 hw.ephemeral_storage 读取标志，XNU 的 kern_mib.c 从 /chosen/ephemeral-storage 发布它。尚未读取实机运行时的 variant 缓存或确认分支命中。

## 对照设计

按 [FP16 构建命令](../gpu/README.md) 加入环境变量 `HES_PERSONA_DIAG=1`。缺省不生效。Ag5PKP 与 QdvEAH 内核和 RAM Data 字节一致，设备树仅 /chosen/ephemeral-storage 从 1 调为 0 以及 random-seed 变化。该标志会影响其他使用 OS variant 的服务。两者均未设置 data-persist，保持 PackedRAMDisk 和 16 GiB 易失性 Data。

```sh
python3 -B hes/scripts/hes_persona_adt.py private/ufs-active.QdvEAH private/ufs-active.Ag5PKP
```

将来实测时，分别核对 usermanagerd 断言与退出、Finder 和 Dock 启动、DPU RGBA16 换帧及屏幕内容。仅断言消失不足以证明登录成功。4C1Gos 与 Ag5PKP 还相差整个直扫实现，不能作为单变量对照。

## 磁盘持久化边界

历史部署回执指向 unixnu 第 65 分区。以 4096 字节为一块，候选区域为 [120162687,124357120)，含 16 GiB 数据、位图和头部，尾部另留 1 GiB。部署时 formatted_data_volume 为 false。4C1Gos 的 store_check=255、persist_state=0 表明持久化未开启，不能说明区域为空。

当前 Metal 配置删除了 data-persist 参数。HesWindow.cpp 的 verifyHes 要求现有 SHNGDATA 头部有效且页数和种子标识匹配。仅打开参数无法初始化空白介质。实际写入前应另行只读核对对应设备当前双份 GPT、系统区标识、候选区用途和已有内容，保留原数据。未检查实时介质，未启用写盘。测试系统使用软件 KeyStore，避免存放个人凭据。

## wR5lS8 只读头部检查（仅离线验证）

在 Ag5PKP 的构建环境追加 `HES_STORE_PROBE=1`。对比两份成品，Data、启动参数及除 random-seed 外的 ADT 一致。[打包预检](../../private/ufs-active.wR5lS8/release/preflight.txt)检查已链接的写入、缓存写入、同步函数直接返回失败，存储模式返回 0。[离线测试](../../private/ufs-active.wR5lS8/release/offline-tests.txt)含实际登录种子和模拟介质上的重启回读，未接触设备。

通过原有 30 处 GPT 和系统区抽样检查后，等待 NativeRamBlock 查询持久化模式。最多读取一次候选区首块，检查签名、版本、长度、CRC、页数和原生种子标识。数据区操作仅接受这一块的 READ(10)。不挂载叠加层，不发送写入或同步命令，不记录原始内容。与系统盘共用控制器，探测超时可能令后续系统读取停止。仅检查首块不能证明整区空闲、位图完整或 APFS 可用。

用 frame-report.py 解读 MARK STORE RO status。USB 快照里的 store_check 也保留结果，persist_state 应为 0。

| 值 | 含义 |
|---|---|
| 0 | 头部匹配当前种子 |
| 1 | 非全零，未识别 SHNGDATA |
| 2 | 版本、长度或 CRC 不符 |
| 3 | 页数或种子不同 |
| 4 | 读取失败 |
| 5 | 仅首块全零 |
| 6 | 设备或种子未就绪 |
| 255 或缺失 | 未获得探测结果 |

当前登录种子和旧版 data-od.dbr 的原生标识不同。不要把旧版叠加层用作当前登录版的数据盘。测试中的故障注入仅验证新增页面在位图未提交时重新打开仍不可见，不涵盖已有页写入中断或真实断电。

## PXLZxj 直扫源帧取样（仅离线）

沿用 wR5lS8 的构建参数、RAM Data 和单块只读探测。成品 ADT 除随机种子外一致。[内核预检](../../private/ufs-active.PXLZxj/release/preflight.txt)和[离线测试](../../private/ufs-active.PXLZxj/release/offline-tests.txt)已通过。镜像内含临时自动登录配置，勿公开分发。

成功直扫后、释放映射和通知生产者前，前八次及后续编号为二次幂的提交读取左上角 64×64 区域及其余 3236 个网格中心。SCAN 编号是提交采样编号，与按成功换帧计数的 DPU RGBA16 或 ZERO 编号可能不同。仅输出正有限 RGB 分量命中点数，忽略 Alpha。没有整帧复制。全零采样仍可能漏掉小块内容，非零也不代表面板已显示或已登录。转换回退时仍检查原 PIX 统计。

用 `python3 -B hes/scripts/login-display-report.py < replay.txt` 汇总进程、存储和显示记录。三次历史采集的 USB 序号不同，不合并。接收顺序会受队列影响。

| 历史采集 | 转换源帧统计 | 非 WindowServer GPU 提交计数峰值 |
|---|---|---:|
| [depUVk](../../private/ufs-active.PXLZxj/release/depUVk-timeline.txt) | 第 8、16 帧全黑，第 32 帧 3317760 个非黑像素 | 772 |
| [8Seaxx](../../private/ufs-active.PXLZxj/release/8Seaxx-timeline.txt) | 第 8 帧全黑，第 32 帧 58901 个非黑像素 | 333 |
| [IZsXmb](../../private/ufs-active.PXLZxj/release/IZsXmb-timeline.txt) | 第 32 帧全黑，第 64 帧 84 个非黑像素，有 Persona 断言 | 0，只有两条快照 |

对照记录只能说明各次启动采样时的合成内容不同。无法据此判定故障归属，或推断未采样时段的 GPU 状态。

## pXLqTe 离线诊断版

和 PXLZxj 比较，启动参数、RAM 根镜像及去除随机种子后的成品 ADT 相同。保持 RAM Data 和只读存储探测。临时账户自动登录仍开启，请勿公开镜像。[预检](../../private/ufs-active.pXLqTe/release/preflight.txt)和[离线测试](../../private/ufs-active.pXLqTe/release/offline-tests.txt)通过，尚未实机验证。

三次旧采集的累计启动位均包含 WindowServer、loginwindow，均未见 Finder、Dock。内核诊断队列累计丢弃峰值分别为 [depUVk 6258](../../private/ufs-active.pXLqTe/release/depUVk-timeline.txt)、[8Seaxx 6422](../../private/ufs-active.pXLqTe/release/8Seaxx-timeline.txt)、[IZsXmb 8682](../../private/ufs-active.pXLqTe/release/IZsXmb-timeline.txt)。最后一份还有 USB 序号 3487 到 3506 的跳变。两类缺失独立统计。

桌面只读探测版每 64 个回复在第 24 号位置用 E5 替换一次 DA，保留 panic 优先级和 DD 分片。使用本版 watch190.py、boot-events.py 和 login-display-report.py。E5 依次携带最近一次成功设置缓存时的模式、usermanagerd 成功读取时的模式、该服务读取次数、EXEC 记录数、信号 6 退出记录数、指定空值断言记录数和全局丢弃数。后三种服务事件在入队前计数。各字段分别采样，可能相差一次更新，重启用户空间后仍累计至内核重启。

仅按本地 26C5035r libsystem_darwin 样本解释 kern.osvariant_status 第 14 至 15 位。样本中 0x22a4 将值左移 14 位合并，0x28f4 提取这两位。线上字段 0 表示未观测，256 和 257 表示未知，258 表示非临时，259 表示临时。成功读取仅说明处理请求时的缓存状态。若读取非临时后仍出现断言，应继续检查初始化失败路径。若未观测读取，需考虑缓存复用和采集覆盖范围，无法据此判断分支。任何模式都不能证明磁盘持久化已生效。

## pXLqTe 之后的存储源码回归

本轮只修改源码和主机测试，沿用 pXLqTe 的打包种子。未重打包、刷机或访问设备。[回归记录](../../private/ufs-active.pXLqTe/release/store-regression.txt)末尾的 SHA-256 校验针对原有镜像。

HES 现有卷恢复接口拒绝写第 0 块、一次写多个位图块或从位图跨入数据区。种子摘要全零时拒绝打开。模拟 11 种绑定条件，包括未请求恢复、重置参数值为 0 或 1、种子不匹配、介质不可用和读取失败。只读探测保持独立，匹配卷头也不启用写入。

在内存中模拟 16 GiB 卷，覆盖一个已落盘页并新增九页，跨越传输和位图边界。30 种重放覆盖直写和缓存写入、命令执行前失败、执行后丢失完成通知、部分位图块持久化。逐页检查恢复可见性和内容。模型按完整块接收数据，未覆盖单块撕裂、实际 UFS 缓存行为或 APFS 一致性。已存在的页可能在请求返回失败前被覆盖，不能保证整笔请求回滚。

```sh
python3 -B hes/system/test_store_probe.py
python3 -B hes/system/test_store_layout.py private/ufs-active.pXLqTe
```

## D105 历史存储范围核对

[范围报告](../../private/ufs-active.pXLqTe/release/store-history.json)和[测试结果](../../private/ufs-active.pXLqTe/release/store-history-tests.txt)均来自本地文件。重新核对 133 个传输分块及完整 SHA-256，匹配原有部署凭据。历史主备 GPT 一致。按原 userdata 起点和两份超级块日志换算，每块 4096 字节，以下区间均不含右端。

|用途|起点 LBA|终点 LBA|
|---|---:|---:|
|SHNGROOT|57510400|61808128|
|拟用 Data 含元数据|120162687|124357120|
|尾部保留|124357120|124619264|

两个检查点均在原 F2FS 尾部的段 131371、145517、145542 留有计数。这些段均不与拟用范围相交。两份记录采集于缩容之后，旧尾部超出缩容后文件系统的管理范围。这些计数是历史残留，不能说明这些段现在仍被占用，也不能把计数为零的段视为空闲。拟用范围起始于段 225179 的第 383 块（从零计），核对时按整个相交段保守处理。

三次旧启动采集的 E4 均为 255，缺少卷头探测结果。新时间线会显示只发生写入或同步计数变化的情况。即使将来收到 5，也只代表首块全零。现有资料未覆盖目标范围当前内容，不能据此初始化。

```sh
python3 -B hes/system/store_history.py --verify-root
python3 -B hes/system/test_store_history.py
```

## 完整 Data 区域备份的离线检查

[检查器](../system/store_backup.py)仅接受普通文件。输入对应 unixnu 分区内偏移 256623767552 字节起的 17180397568 字节，依次包含 1 个卷头块、128 个位图块和 4194304 个数据页。每块 4096 字节。已有 data.raw、inspect.raw 各为 17179869184 字节，不满足输入长度。不要补零凑长度。

已有完整备份和采集时独立记录的 SHA-256 时，可执行以下命令。省略 --sha256 只计算摘要，不核实采集时的摘要。

```sh
python3 -B hes/system/store_backup.py "$WINDOW_BACKUP" --seed private/ufs-active.pXLqTe/d121-work/root.img --sha256 "$WINDOW_SHA256"
```

工具按 4 MiB 分块读取，校验卷头版本、CRC、页数与种子，统计置位数和非零页。仅对卷头匹配的备份报告位图未标记的非零页。这类页可能是旧内容或未提交的写入。位图本身没有校验和，不能从中推断文件系统完整性。all_bytes_zero 仅描述本地文件的逻辑字节。稀疏文件的空洞也可能返回零，possibly_sparse_or_compressed 只给出分配空间提示。即使摘要匹配也不能证实采集来源、时效或当前设备占用。

[六项测试](../../private/ufs-active.pXLqTe/release/store-backup-tests.txt)使用合成文件。完整尺寸用例仅最后一字节非零，检测到数据页索引 4194303。未读取设备。

```sh
python3 -B hes/system/test_store_backup.py private/ufs-active.pXLqTe/d121-work/root.img
```

## Android 只读采集工具

[store_collect.py](../system/store_collect.py) 默认离线，未指定 `--live-read` 时不调用 ADB。本轮只运行模拟测试。设备端命令、访问权限和传输速度均未实测。以后实机采集需要目标荣耀运行可通过已授权 ADB 直接取得 root 权限的 Android，并提供 busybox dd、awk 和 sha256sum。fastboot 可通过 fastboot oem kbladb 启用 KBL ADB。KBL native VFS 的命令集需要单独核实，Android 脚本依赖 Linux 挂载表和 sysfs。工具不会切换模式、提权、挂载或写入目标分区。

显式实时读取时检查目标型号、分区路径和几何、PARTUUID、持有者、挂载表、主备 GPT、SHNGROOT 首块及启动 ID。在设备端计算整个窗口 SHA-256，与本地等长全零字节摘要比较。默认不传输 Data 原始页。采集器要求 dd 同时报告完整的 4194433 个输入和输出块，任何部分块、缺少计数或摘要异常都会中止。介质在读取期间仍可能变化。若另传 `--detail-seed` 和目标版本打包的 root.img，则再将整个窗口分块传至主机内存，检查长度、卷头、位图、非零页及两次摘要是否一致，不保存原始页。两种模式均会读取 GPT 和系统首块用于核对。

此检查没有独占锁，无法排除采集期间的并发访问。匹配的全零摘要也不能证明区域归属，不会授权初始化。分区挂载、被持有、启动 ID 改变、摘要校验失败等情况会终止采集。

离线验证命令如下。

```sh
python3 -B hes/system/store_collect.py
python3 -B hes/system/test_store_collect.py
```

### KBL ADB 设备核对

[检查脚本](check-kbl-store.py)默认不访问设备。显式启用后先核对固定序列号、canoe、A 槽和 bootloader fastboot。若目标 ADB 尚未在线，才发送 fastboot oem kbladb。后续只调用 help 和三个 stat 核对 KBL native VFS、unixnu、userdata 和 efisp 容量。此步骤不验证 Data 内容，不运行 EFI 程序，也不清计数或切换槽位。

## pXLqTe 实机登录和后续黑屏

HES-W00，26C5035r，单次写入 boot_a。用户依次看到过苹果标志、光标、全屏壁纸，之后黑屏。[同一 USB 实例的时间线](../../private/boot-log.xc6Qnq/desktop-timeline.txt)显示 usermanagerd 两次读取值 258，未记录空值断言或信号 6 退出。第 32、64、128 帧走过 FP16 原页直扫，其他部分帧走了转换路径。用户照片确认有壁纸，未确认可用菜单栏或 Dock。

约重启后 14 分钟，日志首次收到全部图层关闭后的黑色填充记录。约 15 分钟时累计标志包含 Finder、Dock、WindowServer、loginwindow，无对应退出位。采集有间隔，接收时间不能代替启动时间。未证实关闭图层的原因。G0oQqW 曾离线打包主动请求 Finder 和 Dock 的实验，未刷入。看到两者已启动后已撤下该方案。

防息屏对照采用 HES_DESKTOP_AWAKE=1，沿用临时自动登录副本，仅加入由 launchd 运行的 /usr/bin/caffeinate -d -i -t 3600。时限从该程序开始运行算起，实机尚未验证。quz6kp 使用更新前的上游，内核与 pXLqTe 字节一致。无需改动用户权限、关闭锁屏验证或禁用驱动的正常清屏处理。

[读取性能](../../private/boot-log.xc6Qnq/ufs-performance.txt)来自 pXLqTe。启动时双向 HS-G5 双通道，接收最高档位为 5。E3 复用启动时采集的值。累计 172375 条读命令，计时 836.4 秒，平均 4.852 毫秒。计时包含主机侧路由核对、缓存维护、控制器访问和等待。E2 相邻快照平均每条约 17 KiB，睡眠轮询次数为 0。没有数据支持通过提升链路档位改善此瓶颈。

对照 Linux ufshcd_devfreq_scale 与 ufs_qcom_clk_scale_notify，动态变档依赖主机时钟、队列和链路状态协调。Iceland 的 hakios_iceland_ufs.c 使用固件协商的 G5 双通道并可独立配置自动休眠。HES 现有批量读取按启动链路限制 8、12 或 14 页，14 页受 64 KiB DMA 区约束。尚未修改硬件档位。

## 上游同步与 X8OWqr

UniXNU c0748a3 与所固定的五个更新子模块已同步，保留本地 ArmCpu 和 Metal 适配。Iceland main 4600ec2，另一参考仓库 a059578。ArmCpu 新增外接显示活动标志，HES 内屏版提供初始为零的弱定义。防息屏版 [预检](../../private/ufs-active.X8OWqr/release/preflight.txt)和[测试记录](../../private/ufs-active.X8OWqr/release/desktop-tests.txt)已通过。

```sh
HES_DESKTOP_AWAKE=1 HES_STORE_PROBE=1 HES_PERSONA_DIAG=1 HES_DPU=1 HES_AUTO_LOGIN=1 HES_A840_ONLY=1 HES_HWSCHED_RENDER=1 HES_HWSCHED_PROBE=1 HES_PAGE_SIZE=4096 HES_DESKTOP=1 HES_EDGE=0 HES_METAL=1 bash hes/build-hes16.sh
```

pXLqTe 的三段长采集间隔中平均读命令耗时 3.327、3.278、3.295 毫秒。连续采集的前四段为 5.263、5.219、5.245、5.277 毫秒。两组负载未严格配对。主机可选 HES_ADAPTIVE_USB=1，连续两次统计之间至少每秒 100 条读命令且计时占比达到 80% 时，下批 USB 采集延迟 8 秒。检测到错误、进程退出或断线时清空判断状态。可能漏掉更多队列记录。该选项不向设备发送调速命令。

### X8OWqr 实机桌面基线

HES-W00 仅刷 boot_a，激活 A 后重试次数 7。开启主机自适应 USB 采集。重启后约 670 秒首次同时收到 Finder 和 Dock 累计启动标志。tick 462985 的第 128 帧采样中，左上角 4053/4096、其他区域 3236/3236 有正 RGB 值。用户确认看到菜单栏或 Dock。该结果没有验证输入、长期防息屏或持久化。保留 [启动镜像预检](../../private/ufs-active.X8OWqr/release/preflight.txt) 和 [日志](../../private/boot-log.lzmsa4/live.txt)。

首个桌面进程快照附近的 seq 2018 共 173960 次读、781072 页，平均每次 17.96 KiB。按 (781072 − 617850 + 39837 − 114875) / 4 估算校验表读取 22046 次，约占 12.7%。计数器分开更新，可能含在途请求。启动链路 G5×2，sleep_polls 为 0。原厂 running.dts 的 ufshc@1d84000 含两条通道、MCQ 寄存器和 OPP。IcelandUfs.cpp 的 28 页请求超出当前 HES 64 KiB DMA 窗口扣除命令页和退出记录页后的 14 页上限。

后续试验在 HesWindow 中将每卷校验表缓存上限从 256 提至 1024，按卷大小裁剪，分配失败回退。保持单页验证。CHECK_EVICTION、CHECK_ADAPTIVE、CHECK_AHEAD、CHECK_TABLES 全开时，512 组循环访问三遍的模拟读命令从 3072 降至 2048。该场景专门覆盖缓存淘汰，不代表启动耗时降幅。对照结果见 [原版](../../private/boot-log.lzmsa4/before.txt) 与 [新版](../../private/boot-log.lzmsa4/after.txt)。

### Q1eRor 读取优化候选版

基于 53tFlN，将每卷可跟踪的交错读取流从 8 增至 32，每卷预读缓存从 448 KiB 增至 1792 KiB。分配失败时先回退 8 路，再关闭预读。单命令上限仍为 14 页，保留所有权检查、逐页验证与临时 Data。[原版](../../private/hes-perf.32VIO0/before.txt) 和 [候选版](../../private/hes-perf.32VIO0/after.txt) 对照中，模拟 32 路延迟重读的命令数从 1032 降至 520。离线分配和回收测试见 test_window_alloc.py。

每 128 次原有 USB 回复中，用序号余数 56 的普通 DA 位置传送一次 E7，不增加请求。UFS CUMULATIVE 的 route 是完整 GR0 清点时间占批处理服务时间的比例，未包含所有控制器访问。table_reads 统计校验表读取，batches 是调度批次，一批可有多条命令。root_KiB_per_batch 的分子只含完成的系统卷及校验表页，实验持久版的分母同时包含 Data 批次。旧日志的 table_ops 分母、KiB_per_op 分母和 UFS TIME commands 也是批次。MCQ 的 commands 才统计控制器完成数。计数器独立采样。E6 保留旧协议。下一次实测应对照 X8OWqr 首个 Finder 与 Dock 同时出现的快照、实机可见时间及 E3 累计耗时。不能从单个缓存测试外推原厂性能。[预检](../../private/ufs-active.Q1eRor/release/preflight.txt) 已通过，未刷写。

### GN5KNX 桌面与读取候选版

Y7ZYkD 已见菜单栏，未见 Dock。不能从 Dock 的累计启动标志判断它已经显示。上次采集丢弃峰值 15489，Dock 的普通事件可能被挤掉。原始日志已经回放核对。

本版在 Y7ZYkD 构建选项上增加 HES_DOCK_VISIBLE=1，要求同时启用 HES_DESKTOP_AWAKE、HES_AUTO_LOGIN 和 HES_STORE_PROBE。仅复制临时种子，在 hes 用户偏好中指定底部、64 点、关闭自动隐藏、放大、启动动画和最近使用项目。保留原生会话启动与一小时防息屏任务，不注入额外 Finder 或 Dock 启动作业。尚未证明缺失 Dock 的原因。

Dock 启动与退出提升记录优先级。E9 在观测到 Dock 进程后占用每 128 次回复的第 88 号位置，E5 仍保留第 24 号位置。DOCK 记录跨进程累计 BSD 系统调用、部分文件打开成功数、排除 ENOENT/EAGAIN/EINTR 后的正错误码次数及最后一次错误。没有采集参数或路径。PID 变化包含初次观测，计数可能跨线程交错。计数停滞不能证明进程挂死，计数增长也不能证明视窗可见。

HesWindow 在持有缓存锁时拼接多个相邻缓存片段，遇到首个空洞后对余下部分发起一次读取。每页仍在交给调用方之前检查摘要。保留每批两次完整 DMA 路由检查。USB 在 JointTransition 下修改表项，DPU 读取全局表核对自身路由。尚不能证明固件与其他活跃设备不会修改路由。

离线验证包含 test-dock-snapshot.py、test-boot-events.py、test-login-display-report.py 和带 CHECK_EVICTION、CHECK_AHEAD、CHECK_ADAPTIVE、CHECK_TABLES 的 test_window_io.py。反向填充三段再合并读取的额外设备请求由一次降至零。此特例不能推断实际启动改善。
