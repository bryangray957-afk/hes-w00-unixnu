# HES-W00 日用系统的 Baldur 移植记录
## HES 桌面 VM16K

日用构建经 `build-quiet-desktop.sh` 默认启用 [R156 移植](patches/xnu/hes-vm16k.patch)。HES 的启动内存大于 1 GiB 时，XNU 选择 16 KiB 逻辑页。硬件页和预链接对齐仍为 4096，保留 HES 自身的物理内存布局。设置 `HES_VM16K=0` 可构建旧的 4 KiB 逻辑页版本。

临时 Data 每个 VM 页容纳四个独立的 4 KiB 块，最后一块释放时才归还整页。RAM4K 统计的是块数。旧日志标签 VM4K 沿用原名，计数单位为当前 VM 页。上机请核对 `MARK RAMWIN page=16384` 与 `sysctl hw.pagesize vm.pagesize`。qPMvlc 已在实机上报 16384，进入桌面前发生内核崩溃。

### 16 KiB 实机故障和修复

[实机记录](../private/boot-log.j0mt3_m3/boot/live.txt)中，qPMvlc 首次上报 `MARK RAMWIN page=16384`，内存窗口共 823,680 页，合计 12,870 MiB。屏幕模式读回为 165 Hz。USB 收到 IOMemoryDescriptor.cpp:5695 断言，设备随后回到 Fastboot。缺失完整调用栈，无法据此断言请求来源或把 165 Hz 当作实测帧率。

* [UFS](display/canoe_client.inc) 原先用物理地址右移 12 位生成 XNU 的物理页号。用 qPMvlc 成品回放，一个 16 KiB 页的四个子块被当成四个不同内核页。现按 `_page_shift` 向 pmap 查询，保留每个 4 KiB 子块的写入预检与 SMMU 映射。16 KiB 下若无法确认直读地址，在提交 DMA 前退出该路径，交还现有校验读流程。避免向非连续设备分页器传入跨页片段。
* 崩溃寄存器中出现 `0xf000` 和 `0x9000`。前者作为非连续对象偏移时可在 16 KiB 模式复现 `KERN_FAILURE`，在 4 KiB 模式能通过。寄存器本身没有证明该数是实际请求偏移。内核的断言和对齐检查均保留。
* [GPU](gpu/HesVmPageGeometry.h) 原判断把内核页和 TCR 的翻译粒度绑定。中间包 ch5BlQ 的 [ARM64 回放](../private/boot-log.j0mt3_m3/ch5BlQ-replay.log)在正确硬件参数下返回 `0xe00002c7`。新判断核对 16 KiB VM 页、内核映射、4 KiB TG0/TG1、TTBR1 对齐和 MMU 状态，保留原始精度和 GPU 分块。未刷 ch5BlQ。
* [指令回放](scripts/test-vm16k-linked.py)在打包内核上执行设备分页、两条 UFS 直读路径和 A840 页大小查询。模拟寄存器、内存描述符输入、页分配和 pmap 服务。使用 `private/shim-test/bin/python -B hes/scripts/test-vm16k-linked.py private/ufs-active.版本号` 可复验成品。[GPU 主机检查](gpu/test-vm16k-geometry.py)覆盖系统内存、导入、页表和扫描输出。以上结果不能代替实机启动及帧时间统计。

**HajOmh 离线复核**　[内核配置](../private/boot-log.j0mt3_m3/HajOmh-vm16k.txt)确认 16 KiB、EDGE 和 262144 页压缩上限。[最终镜像](../private/ufs-active.HajOmh/linked.txt)解出的 ARM64 代码与打包前的[回放结果](../private/boot-log.j0mt3_m3/HajOmh-final.log)一致。分别覆盖 32 个 XNU 偏移、80 个 UFS 组合和 80 个 A840 组合。[旧镜像](../private/boot-log.j0mt3_m3/qPMvlc-replay.log)在相同的 UFS 页号检查中失败。[临时盘](../private/boot-log.j0mt3_m3/test-vm16k-data.log)覆盖 32768 个槽、相邻块隔离、跨页内存耗尽和释放。[GPU 主机测试](../private/boot-log.j0mt3_m3/test-adreno-hybrid.log)覆盖混合页、设备页表和扫描输出。

### 16 KiB 内存预算和启动参数

[日用打包](build-daily.sh)向内核、清单和成品检查传递同一个 `HES_VM16K`。`hes-pmap-mode.py` 切换页大小时保留 `vm_map.o` 的真实导出供 libpthread 读取，时间戳置旧，迫使 XNU 按新参数重编。旧时间戳或编译参数不符都不能通过最终检查。16 KiB 逻辑页不使用只适用于 4 KiB 页的缓存，清单与内核均不应出现 `cs-lazy`。硬件粒度和镜像文件名仍沿用 4K。

[XNU 压缩池](scripts/hes_high_ram.py)以逻辑页数为单位。4 GiB 在 16 KiB 模式传 `vm_compression_limit=262144`，4 KiB 模式传 `1048576`。两种模式保留 `vm_max_num_swap_files=1`。[容量检查](scripts/test-kmem-budget.py)将 ARM64 模拟器的映射粒度和内核页大小分开，校验压缩段大小、内存池、地址空间余量及混用页数时的拒绝路径。单独复验 16 KiB 成品时同样需设置 `HES_VM16K=1`。

[压力记录](scripts/app-pressure.py)按照每次 USB 启动的 `MARK RAMWIN` 换算空闲和压缩页。缺少页大小或出现冲突时仅报告原始页数。临时盘仍以 4 KiB 块为单位。

2026-12-29 更新了 [NativeMetal](../reference/NativeMetal-main) 到 `19d7e70`、[UniXNU](../reference/UniXNU-main) 到 `71222d6`（含 23 个子模块）、[Baldur](../UniXNU-baldur) 到 R177p `1e6e12ea`、[Sheng](../sheng) 到 `f9d82c2`（含 10 个子模块）、[Iceland](../reference/UniXNU-iceland-main) 到 `d0016a4`。另更新了 Hephaestus `d009b89`、honor-ylp-linux `96a4fce` 和 Snapdragon-Hackintosh `287888c`。sm8850-common、ShengHidInput、xnu-main 与 IOHIDFamily-main 在拉取时已是最新。

HES 在 `upstream`、`NativeMetal` 保留本地补丁，Iceland 编译路径仍锁定 `ed9dc17`。最新主线独立放在 reference 下，复用 Git 对象。A840 的 NativeMetal 与主线三方合并在 16 个文件出现 110 处冲突，v15 只引入核对过的提交逻辑。Baldur 的 NativeMetal 补丁未变化，[生成器](scripts/hes_baldur.py)保留 `5360e6ec`。

HES 用 4 KiB 硬件页、HD224、Goodix、Canoe 和 A840。运行时接口以本机的 macOS 27.3 26C5035r 为准。[SW27k6 刷入后用户反馈更卡](../HANDOFF.md#sw27k6-已刷入)。运行日志、网络配置和引导文件留在私有目录。

后续移植前先用 `git -C UniXNU-baldur fetch --no-recurse-submodules --no-tags origin device/baldur` 检查更新。确认分支、工作区和远端后，只快进 `device/baldur`。2026-12-29 22:00（UTC+8）本地和远端均为 R177p。移植用的文件摘要须在审阅差异、核对 HES 固件后更新。

22:51 将 [NativeMetal 主线](../reference/NativeMetal-main) 从 `19d7e70` 快进到 `46e522a`。yMdxjF 打包后才拉到这批提交。新提交 `1a15702` 处理一条绘制内部重叠图元，强制排序条件只选 A740。它不覆盖 A840，也不同于桌面分块间的等待。

2026-12-30 05:15（UTC+8）复查 Baldur 仍为 R177p `1e6e12ea9`，NativeMetal 参考树已快进至 `2ff51c48d9`。新提交 `ec29141` 和 `9cb2f08` 处理 A740 着色器屏障和清屏后缓存一致性。上游的默认值按 `!is_a750()` 判断，HES 对 A840 有独立的 UBWC 一致性处理。FzZERV 成品早于这批参考树更新，未改其同步策略。

## 点击与映射

[P0yGyX](../private/ufs-active.P0yGyX/release) 的 Metal v31 是 `a840-ws-private-lifetime-v8`。镜像 40,902,656 字节，SHA-256 `5560b1adc343f4cbf56a0a72cf7a344e980d9b4c4cb0df849ddc511ba273f172`。外置包与 FMI0qY 逐字节相同。保留临时 Data、横屏、165 Hz、原始透明与颜色效果、滑停防抖和热保护。UFS 读写及调度不变。新增 TapBurst 将共用性能线程内的输入时间戳后移 64 字节，更新[链接镜像检查](scripts/test-ufs-linked.py)的布局计算后，在[同一镜像上完成回读](../private/ufs-active.P0yGyX/linked.txt)。

* [桌面纹理缓存](gpu/HesTextureChoice.h)只保存已经完成的对象，按物理容量记账。桌面上限从 192 MiB / 128 个改为 256 MiB / 160 个，无预分配。大目标、CPU 视图、小目标和小视图按 176 / 48 / 8 / 16 MiB 分别保留最新一批。腾空间时计入来件和后台清零占用，先选齐被淘汰项，再一次压紧队列，容量不够则不丢弃老对象。GPU 私有纹理优先留出 256 KiB 至 4 MiB 以下的 CPU 视图。符合条件的 2D 单层小 TILE6_3 映射也可复用，交付前清零并登记 CPU 写入，失败重新分配。保留代际、栅栏、内存压力和故障处理。
* [点击调频](display/canoe_perf.inc)只在有效短按抬手后 45–128 ms、滑动检测失效且存在有效输入时借用当前 5 ms 工作线程。独立检查最近 10 ms 内[硬件校时通过的合成重任务](gpu/HesGpuTimes.h)与 XO0 忙碌时间。CPU 温度低于 70°C、GPU 与 DDR 各温区低于 62°C 且已有交互档时，才能短暂申请原有 826 MHz。无新定时器，未改 902 MHz 门槛。`--pipeline` 中 `open_samples` 是满足条件的次数，`retired_826_BW9` 统计实际回报在该档的完成任务，两者不能一一对应。
* [采集](scripts/panel-cadence.py)仍使用原有 128 字节 NOTE 和每条 96 字节事件。`--breakdown` 中 `IO_map_ms` 包含于 `CPUmap_ms`，布局计数可能重叠。`--clicks` 中 `wake_8ms_from_lift` 从左到右每位 8 ms，1 表示一个不短于 2 ms 的等待在此结束，不能推算运行时长。`registered` 仅说明曾记录该角色主线程。`EXEC` 表示观察到 Apps 或 Spotlight 启动，不意味着动画开始。旧记录可继续解码。

### 桌面短绘制与分页检查

v31 的 `a840-ws-private-lifetime-v9` 仅改渲染、提交与采样，不改分辨率、特效、UFS 和调频。外置包继续使用临时 Data。

* [分块读取](gpu/HesFetchRuns.h)由[桌面生成脚本](scripts/hes_metal_desktop.py)接入。WindowServer 单颜色 FP16、单采样、LOAD/STORE、最多 32 次绘制和 8 次非读回写入。要求进入每一段读回都存在绘制计划生成的像素依赖，最后一次绘制仍在读回。整段用原有的重叠及覆盖顺序，把每个分块的加载屏障留在开头。只有一次依赖、且没有更早读回时维持原有合并等待。显式屏障、附资源的屏障、悬空屏障、查询、间接命令和额外写入均不放宽。保留 [Turnip 分块结束等待](https://github.com/chaotic-cx/mesa-mirror/blob/main/src/freedreno/vulkan/tu_cmd_buffer.cc#L3703-L3707)和缓存清理。`HES_DISABLE_A840_SHORT_FEEDBACK=1` 关闭新增的读回顺序。`WK31 c` 统计实际使用新顺序的分块数。
* [负载估算](gpu/HesPassCost.h)对 9–64 个普通颜色绘制逐条检查与此前所有矩形外框的重叠。允许不超过当前绘制的八分之一，仍须通过原有总面积和目标合法性检查。读回列表保留完全分离的要求。单次绘制、输入丢弃、无帧缓冲读取的后处理可直接落到验证通过的目标。清屏保持原路径。
* [提交判断](gpu/HesPipelinePolicy.h)在同一队列、同一虚拟地址空间、所有依赖清单完整且驱动维护范围有效时才会进入。把相同句柄的所有读写按 4 KiB 页取最小起点和最大终点，包含中间的空隙。只在完整范围互不相交、导入仍有效、无物理别名及维护占用时允许跟随提交。任一在途任务不通过就等待，最多检查前两份，每份至多八个涉写的重用句柄。`CHAIN issued_disjoint_pages` 统计按此条件成功发出的任务，与 `issued_after_private_growth` 互斥，当前者不为零时优先计入前者。
* [165 Hz 提醒时间](gpu/HesCaCadence.h)只取相邻两次硬件桌面更新的实际开始时间。间距超过一周期且不超过 2.25 周期时，最多用上次迟到的 0.7 ms 补偿下一次唤醒。已回溯的时间从补偿中扣除，不延后更早的请求。原有长间距修正、单次立即唤醒与硬件确认保持不变。
* [PM4 回放](../private/boot-log.etf86pq1/pass43-new.log)在两个分块的混合读写例中，每个分块一次加载同步，合计由 4 次降至 2 次。包含两种平铺布局、横竖屏、重叠和稀疏列表、开关回退。另有 [Rust 资源用例](../private/boot-log.etf86pq1/pool43.log)、[签名验证](../private/boot-log.etf86pq1/metal43.wI4bwN/build.log)和[调度及页面边界检查](tests/fast-submit.cpp)。回放数据不能换算为实机帧率。

### 9V1JXz 实测

2026-12-30 22:36（UTC+8）[只写 boot_a](../private/boot-log.92u0b5nr/flash.log)。[165 Hz](../private/boot-log.92u0b5nr/boot/live.txt#L197)，[Finder](../private/boot-log.92u0b5nr/boot/live.txt#L554) 于 82.165 秒运行。用户反馈单独滑动和 Safari 播放视频时滑应用列表都更顺。没有记录到切换前后的准确缩放选项。

* [初段](../private/boot-log.92u0b5nr/boot/live.txt)和[续段](../private/boot-log.92u0b5nr/resume/live.txt)共 46 个有效移动窗，2,804 次确认换帧 / 39.023317 秒，按时间加权 71.85 帧/秒。最低 20.83，最高 129.80 仅持续 0.247 秒。675 帧在 10 ms 内，138 帧至少 20 ms。混合多种应用，不能与单独快滑对比。
* [523.348–527.381 秒](../private/boot-log.92u0b5nr/resume/live.txt#L1436) 84 帧中 83 帧直显，平均下一帧提交前空档 39.285 ms，等待 3.888 ms，准备 0.228 ms，确认 4.615 ms。577.732–581.733 秒 311 帧中 309 帧直显，GPU 317 次采样平均 11.558 ms。902 MHz 档平均 11.119 ms，646 MHz 档平均 14.512 ms。两段慢帧的原因不同。
* [挂起任务之后尝试提交的记录](../private/boot-log.92u0b5nr/resume/live.txt#L1984)截至 28,672 次桌面提交，3,175 次读写冲突、1,285 次映射变化。保留读写顺序和页面所有权检查。
* 桌面异常单独归档。[图标服务被回收](../private/boot-log.92u0b5nr/more/live.txt#L140)，[临时卷](../private/boot-log.92u0b5nr/more/live.txt#L1905)占 6.94 GiB，包含在约 8.82 GiB 的锁定内存内。没有直接证据证明壁纸进程退出。用户确认手动进 Fastboot，[关机超时](../private/boot-log.92u0b5nr/more/live.txt#L3912)发生在该阶段。暂缓持久化及 UFS 改动。

### 减少桌面 CPU 工作

v31 第十版 `a840-ws-private-lifetime-v10`，保留原始画质、临时 Data、手动亮度与 165 Hz。

* [VM 审核](gpu/pipeline.py)共用当前提交内的映射查询结果。已知会因为冲突重试的跟随任务，留到正式重试时检查全局物理页。[跨任务复用](gpu/HesImportProofs.h)逐个比对物理段地址和长度，[显示缓存](gpu/HesScanoutAudit.h)比对所有物理页。每次任意进程映射、解除映射及索引释放都作废。`MARK GMU MAP` 的四个累计计数依次为导入复用、导入实查、免查页数、显示复用。每 2048 个客户端任务上报一次，包含桌面提交。
* [A840 命令生成](scripts/hes_metal_packets.py)只复用不含地址的寄存器组和已验证的单颜色附件预算长度。实际附件、屏障、绘制指令、脏域仍按当前任务编码。`HES_DISABLE_A840_PACKETS=1` 可关闭。对照[两套命令流](../private/boot-log.92u0b5nr/pass44.log)共 2,698,748 字节一致，默认状态、裁剪、绘制前置、预算复用分别为 998、387、639、294 次。
* [提交队列](scripts/hes_metal_prefix.py)在外部更新结束时一次取得所有队列就绪序号，只协助至本次序号。无等待、截屏、显示回调、分段、同步回写的单笔异步任务拿到有效栅栏后允许桌面继续。完成回调、回收及 GPU 栅栏照旧。`HES_DISABLE_WS_PREFIX=1` 恢复等待队列清空。[主机回放](../private/boot-log.92u0b5nr/inline44.log)覆盖 3/8 截止、尾部继续和显式入队缺口。
* [稀疏区域](gpu/HesPassCost.h)仅对单个自动颜色读取屏障和受限绘制覆盖面积尝试直接渲染，保留依赖。`HES_DISABLE_A840_SPARSE_FEEDBACK=1` 可关闭。[慢滑](package/HesTouchFilter.h)以九次扫描判定连续同向移动，静止去抖与快速拖动分开处理。用 `panel-cadence.py --drag` 看实际移动确认帧，`touch-response.py` 看慢滑更新和时间，不记录坐标。

### qfpprU 实测

2026-12-30 23:28（UTC+8）刷入 v31 第十版。设备启动 [WindowServer](../private/boot-log.9vg3ugby/boot/live.txt#L90)、[Dock 和 Finder](../private/boot-log.9vg3ugby/boot/live.txt#L467)。[屏幕和桌面均为 165 Hz](../private/boot-log.9vg3ugby/boot/live.txt#L520)。采集中断后接回同一次开机，用户反馈“比之前的流畅很多”。没有单独确认慢滑是否完全稳定。

| [实测汇总](../private/boot-log.9vg3ugby/sampling-qfpprU.txt) | 有效移动秒数 | 确认换帧 | 加权帧/秒 | 区间最低至最高 |
|---|---:|---:|---:|---:|
| [Safari 启动](../private/boot-log.9vg3ugby/resume/live.txt#L1617)之前 | 1.547 | 170 | 109.89 | 57.54–127.76 |
| Safari 启动之后，含其他操作 | 55.868 | 4,868 | 87.13 | 50.90–129.44 |
| 全部 48 窗 | 57.415 | 5,038 | 87.75 | 50.90–129.44 |
| 其中有效移动至少 1 秒的 22 窗 | 48.229 | 4,140 | 85.84 | 50.90–108.89 |

同次启动按设备时间去重，只计相邻两次显示确认都处在同一滑动内的间隔。[129.44 帧/秒](../private/boot-log.9vg3ugby/resume/live.txt#L2905)对应有效移动 286 ms。[最低一段](../private/boot-log.9vg3ugby/resume/live.txt#L4179)为 3.222 秒、164 帧。10 ms 内完成 2,287 帧，占 45.4%，至少 20 ms 的有 230 帧，[最大单个间隔](../private/boot-log.9vg3ugby/resume/live.txt#L6120)454.674 ms。两版场景不一致，不据此推断加速百分比。

[映射复用](../private/boot-log.9vg3ugby/resume/live.txt#L3278)在客户端第 12,288 个任务时累计命中 4,305 次，省下 27,422 次物理页审核，复用 3,221 次显示审核。旧日志只给布局和次数，105.825 秒及 131.584 秒附近各有一次 UBWC 映射耗时 59.5 和 111 ms，无法反查存储类型。[续接段抽样](../private/boot-log.9vg3ugby/sampling-qfpprU.txt#L16)中，编码不到 10 ms 且提交阶段至少 4 ms 的 175 次更新，提交阶段平均 10.06 ms，主线程 CPU 平均 0.08 ms，与驱动调用重合 8.86 ms。各项有重叠，不能相加。

### 私有压缩纹理免 CPU 映射

v31 第十一版 `a840-ws-private-lifetime-v11`。2026-12-30 23:40（UTC+8）检查远端，NativeMetal `2ff51c4`、UniXNU-baldur `1e6e12ea` 和 UniXNU 主线 `bd69c18` 没有新提交。

* [上游 v437](../reference/NativeMetal-main/objc/NativeAdrenoMetalV2/NativeAdrenoMetalV2.mm#L45585)在选好 UBWC 布局后检查存储模式与层数。之前在这一步还要求桌面已运行 128 个任务、单采样和少数渲染目标格式。[分配入口](scripts/hes_metal_desktop.py)现在对 A840 的单层 Private、Memoryless 以及[独立的多级颜色布局](../reference/NativeMetal-main/objc/NativeAdrenoMetalV2/NativeAdrenoMetalV2.mm#L45880)都跳过 `BO_CPU_MAP` 和 `IOConnectMapMemory64`，包括应用、桌面冷启动、复用和重试。保留原来的 UBWC 布局选择限制。共享资源、外部 IOSurface、主分支的多层深度和 3D 纹理不在这项优化内。
* `0xb3` 和 `0xf3` 是驱动内部申请，后者允许首轮保留容量。独立多级纹理在第 8–11 位携带级数，第 12 位以上携带层数。按实际布局验证尺寸、行距和标记平面，失败时拒绝申请。控制位不会传入内核。GPU 在首次使用时初始化压缩标记。取消提交保留待初始化状态。私有压缩纹理只复用已退休且没有 CPU 映射的同布局资源。[小型 CPU 视图](gpu/HesTextureChoice.h)在原 256 MiB 内保留至多 24 个和 4 MiB 的软配额。
* [提交队列](scripts/hes_metal_prefix.py)允许只带 scheduled 回调的异步任务在获得有效栅栏、发布提交状态并交付回调队列后通知桌面。不改变 GPU 完成语义、回调顺序和内存回收时点。
* [禁用映射回放](tests/desktop-texture.rs)分别让申请 CPU 令牌及创建映射失败，验证私有纹理仍可用、共享分配按预期失败。[资源测试](../private/boot-log.9vg3ugby/pool45.log)和[队列回放](../private/boot-log.9vg3ugby/inline45.log)已通过。`panel-cadence.py --pipeline` 中 `UBWC` 每行报告 WindowServer 本进程累计的新建私有无映射、有映射、其他映射、GPU 复用重置计数。沿用已有的工作量消息。没有收到计数时无法判断是否达到零次。

### t0jclX 实测

2026-12-31 00:15–00:21（UTC+8）。[启动与桌面记录](../private/boot-log.x2f_j2_4/boot/live.txt#L518)，[滑动与提交统计](../private/boot-log.x2f_j2_4/sampling-t0jclX.txt)。用户反馈画面正常，体感和上版差不多。保持默认画质、横屏、面板 165 Hz 与临时 Data。

* [最后一条纹理累计记录](../private/boot-log.x2f_j2_4/boot/live.txt#L2821)在开机 243.137 秒。WindowServer 新建私有 UBWC 纹理 123 次，无一创建 CPU 视图，另有 166 次 GPU 复用重置。线性纹理仍有 CPU 视图。没有收到 Safari 启动标记，工作负载和 qfpprU 的混合滑动不一致。
* 按实际运动时长计算，8 段 1,066 帧共 9.185 秒，平均 116.06 帧/秒，窗口范围 79.33–129.35。4 段持续至少一秒的滑动共 954 帧、7.929 秒，平均 120.32，范围 116.45–129.35。317 次间隔超过 10 ms，其中 229 次编程前已超过 6.06 ms。最长 29.55 ms，至少 20 ms 一次。短窗口峰值和面板时钟都不代表持续帧率。
* 13 次抬手后各取 8 个间隔，汇总 75.57 帧/秒，64/104 超过 10 ms。开机 157.014 秒抬手后的 49.395 ms 长帧，同期桌面编码 32 ms，资源处理 23.75 ms。新建纹理合计 79 MiB，分配 23.5 ms，含 BO 申请 15.5 ms、GPU 映射 7.75 ms、CPU 映射 0 ms。耗时是嵌套统计。另有 82、54 和 27.5 MiB 的申请峰值。
* 编码短于 10 ms、提交等待至少 4 ms 的 48 个慢样本中，提交均值 11.73 ms，驱动调用占 10.80 ms。样本按耗时筛选，有重叠，无法代表所有帧。后续重点是动画开始时的大纹理失配和驱动调用内的等待。

### A840 私有显存跨布局复用

v31 第十二版 `a840-ws-private-lifetime-v12`。2026-12-31 00:56（UTC+8）检查三个远端，Baldur `1e6e12ea`、NativeMetal `2ff51c4`、UniXNU `bd69c18` 均未更新。

* [NativeMetal 的复用逻辑](../reference/NativeMetal-main/objc/NativeAdrenoMetalV2/NativeAdrenoMetalV2.mm#L7664)优先选能容纳目标的最小容量，同容量优先原布局。HES 在[桌面池](scripts/hes_metal_desktop.py)中允许已退休、无 CPU 映射的单采样私有颜色纹理在 UBWC、TILE6_3、LINEAR 之间复用。保留原池上限、压力释放、精度和图像尺寸。没有增加后台预分配、CPU 像素清零、转换或拷贝。
* [重设纹理](gpu/private_reuse.rs)把改描述符与首次使用标记合为一次。保留 GPU 地址和分配容量，逐次核验实际布局、资源所有权、代数和在途任务。离开 UBWC 时撤回尚未消费的标记，返回时重新标记。压缩标记仍由 GPU 首次使用时处理。`UBWC` 可选尾部报告同布局改尺寸与跨布局次数。计数只在有对应工作量消息时上报。
* [查页结果](gpu/HesImportProofs.h)只在同一导入代次、相同地址空间根、ASID、有效句柄、页数和物理段数下复用，所有进程的导入映射、取消及索引释放都会使它失效。保留租约、范围和退化索引检查。`MAP` 的 `live_mapping_hits` 统计凭存活映射避免的复查，包含在原命中数中。
* [分块选择](gpu/HesTilePlan.h)在原分配校验后直接求解单块、两行和两列的情况，保留原优先顺序，较复杂网格照旧。不会改变 GPU 分块、色彩、清晰度和写回顺序。[355,616 组对照](../private/boot-log.x2f_j2_4/grid46.log)含两个方向、非整齐尺寸与临界值。[指令回放](../private/boot-log.x2f_j2_4/pass46.log)比较了 IB1、IB2 和重定位。[驱动资源测试](../private/boot-log.x2f_j2_4/pool46.log)共 130 项，含提交时禁止大纹理映射、活动租约、取消后重用及三种布局互换。GPU 命令缓冲区仍需 CPU 写入。

### P0yGyX 实测

2026-12-30 22:00（UTC+8）[仅刷 boot_a](../private/boot-log.etf86pq1/flash.log)。[启动](../private/boot-log.etf86pq1/boot/live.txt#L469)后约 76 秒进入 Dock 和 Finder，面板 165 Hz。用户确认相对 FMI0qY 展开和滑动更顺，画面正常。USB 采集中断后在同次启动的同一设备上续接。下表只统计相邻两次硬件确认时都处于移动中的区间，时间是开机后秒数。完整四秒窗口会包括停顿。不同操作之间不能直接作为版间加速比。

| P0yGyX 区间 | 有效移动 | 换帧 | 帧/秒 | 等生产者 | 超过 10 ms |
| --- | ---: | ---: | ---: | ---: | ---: |
| [210.555–226.578](../private/boot-log.etf86pq1/resume/live.txt#L863) | 8.786 s | 1105 | 125.77 | 2.33 ms | 328 |
| 其中 214.559–218.563 | 2.148 s | 284 | 132.19 | 2.35 ms | 69 |
| [385.751–453.169](../private/boot-log.etf86pq1/resume/live.txt#L3596) 内五段 | 2.856 s | 238 | 83.32 | 5.59 ms | 173 |
| 其中 449.167–453.169 | 0.721 s | 50 | 69.34 | 9.13 ms | 50 |
| [647.182–666.073](../private/boot-log.etf86pq1/playback/live.txt#L456) 内四段 | 2.314 s | 127 | 54.89 | 12.63 ms | 127 |
| 三份日志全部 28 段，含启动和不同应用 | 20.315 s | 2047 | 100.76 | 3.69 ms | 953 |

* 快滑四个完整窗口约 114.64、123.66、121.38、118.85 帧/秒。运动样本平均等校验 1.53、等生产者 2.33、准备 0.31、等显示确认 3.78 ms。328 个超过 10 ms 的间隔中 268 个在一个周期以后才完成编程。165 Hz 每周期约 6.06 ms。四段按每次换帧分解，不能再叠加其他任务的执行时间。
* 用户补充 Safari 播放视频后滑应用列表。[Safari 启动](../private/boot-log.etf86pq1/resume/live.txt#L2483)在 354.581 秒，[解码服务](../private/boot-log.etf86pq1/resume/live.txt#L2871)在 378.145 秒。302–347 秒慢段早于本次 Safari 启动。25 和 30 帧/秒的无触摸更新符合视频节奏，日志没有记录画面或前台应用，无法逐帧归因。对比[快滑](../private/boot-log.etf86pq1/resume/live.txt#L829)与[重合成](../private/boot-log.etf86pq1/resume/live.txt#L3586)，每 128 次桌面提交中发生帧缓冲读取、目标至少 300 万像素的 FP16 GMEM 绘制从 0 增至 944–951 次。此计数不代表整屏拷贝，实际覆盖面积受裁剪影响。
* [9728](../private/boot-log.etf86pq1/resume/live.txt#L1242) 到 [13824](../private/boot-log.etf86pq1/resume/live.txt#L2378) 次桌面调用间，1052 次跟随提交退回等待。781 次因句柄写冲突，249 次因映射变化。旧记录不能证明多少实际访问了不同页。已收到的 STEP 中未观察到单击短暂提档。55 次释放后的第一帧中位 17.14 ms，P95 51.48 ms。903 条选取的 CA 记录中，122 条未截断、编码至少 10 ms 的记录平均分配 7.38 ms。189 条编码短、排空至少 4 ms 的记录平均排空 11.44 ms，内含系统调用 9.66 ms。以上均为条件统计。
* 用 `python3.14 -B hes/scripts/panel-cadence.py private/boot-log.etf86pq1/resume --drag` 回放。另两份目录为 `boot`、`playback`。`--frames`、`--pipeline`、`--clicks` 和 `--breakdown` 分别看完整窗口、硬件任务、点击和选取的桌面慢更新。各窗口按原始计数与时长加权，不平均各段帧率。

## 165 Hz 桌面耗时分解

本轮只处理渲染与排队。保留画面分辨率、横屏、FP16 色彩、透明效果、亮屏触控、滑停防抖、温控、临时 Data 与 Sjmv2a 的存储行为。

[FMI0qY 成品](../private/ufs-active.FMI0qY/release)为 `a840-ws-private-lifetime-v7`，[编译记录](../private/boot-log.m2ur4o2g/metal41.uu6qcs/build.log)和[成品回读](../private/ufs-active.FMI0qY/linked.txt)通过。镜像 40,902,656 字节，SHA-256 `68b7c9ac5d8036feaf36bf8f44c24608ee3ae033f2e82614ef0bc705ac91b46f`。外置 `hes-data.bin` 与 Sjmv2a 逐字节相同。

### FMI0qY 实测

[启动](../private/boot-log.tutz23w6/boot/live.txt#L679)至 Finder 为 81.701 秒，用户确认画面正常，展开和滑动都更顺。恢复 USB 采集后仍是同次开机，[续录](../private/boot-log.tutz23w6/resume/live.txt)里的旧帧记录以设备时间为准。主机收到的 tick 包括排队回放，不能作帧间隔。

* `--drag` 合计 3 段短移动，75 次换帧 / 671.393 ms = 111.71 帧/秒。32 帧超过 10 ms，其中 31 帧编程时已错过一个周期，最长 18.497 ms。采样太短，不能外推连续滑动或声称比上版更快。
* `--clicks` 27 次抬手，第一帧中位 12.939 ms，P95 34.928 ms。随后 216 帧中有 117 帧超过 10 ms，加权 76.41 帧/秒。5 次第二帧超过 60 ms。[487.204 秒](../private/boot-log.tutz23w6/resume/live.txt#L76)、[522.282 秒](../private/boot-log.tutz23w6/resume/live.txt#L712)、[530.634 秒](../private/boot-log.tutz23w6/resume/live.txt#L932)的第二帧分别 98.378 / 93.067 / 108.325 ms，校验前无 GPU 工作 78.660 / 73.387 / 86.519 ms。三个间隙都发生了 18 次合成器下一次唤醒查询，首次到期距前一更新结束仅 4.25 / 3.00 / 2.75 ms。查询并不等同于有新内容可显示，也不能据此归因为一次 80 ms 的内核排队。
* `--breakdown` 续录收到 47 条选取的更新，其中 21 条编码 ≥10 ms，平均 14.00 ms，纹理分配占 8.99 ms。7 次只新增约 0.5–1.5 MiB，但 CPU 视图建立耗时 5.25–12 ms。另有单次新增 77–79 MiB。另 5 条编码 <10 ms 且排空 ≥4 ms，排空平均 8.55 ms，其中提交系统调用 7.45 ms。各项可能并行，勿将等待与工作线程时间相加。续录没有保留下来对应的 `GMU CHAIN` / `WK31` 明细，不能具体认定是某项锁或覆盖率导致。

### Sjmv2a 基线

同一次开机分段记录。[解析器](scripts/panel-cadence.py)新增 `--breakdown`，按设备端更新结束时间去重。CA 会优先上报较慢的更新，时间以 0.25 ms 为单位向下取整。下表是收到的样本，不能用其数量推算掉帧率。时间列单位为毫秒。

| [采集目录](../private/boot-log.m2ur4o2g) | 编码 ≥10 ms 的样本 | 编码均值 | 其中纹理分配 | 编码 <10 ms 且排空 ≥4 ms 的样本 | 这组排空均值 |
|---|---:|---:|---:|---:|---:|
| boot | 65 | 18.90 | 10.74 | 98 | 11.78 |
| meter | 47 | 15.82 | 7.86 | 60 | 10.17 |
| recent | 64 | 15.62 | 7.80 | 57 | 11.49 |

* recent 慢编码里，分配存储平均 4.03 ms、GPU 映射 1.37 ms、CPU 映射 2.18 ms，单独计量时均有舍入。已覆盖的两个分配锁等待均值低于 0.01 ms。剩下的编码时间还包括命令录制和 Metal 之外的工作。另一组排空慢的更新平均只用 3.32 ms 编码、0.12 ms 分配。
* 从 [meter](../private/boot-log.m2ur4o2g/meter/live.txt#L1533) 到 [recent](../private/boot-log.m2ur4o2g/recent/live.txt#L858)，同一 USB 开机标识下新增 6,144 次 WS 调用，3,128 次尝试接在途任务，1,917 次退回等待，占尝试的 61.3%。记录之间有间断，不能全部归在某一次手势下。
* 点击、GPU 执行、排空和显示等候的时段可能交叠。见 [Sjmv2a 实测](#sjmv2a-实测)。主线程休眠不代表调度器迟到，显示器工作在 165 Hz 也不代表桌面交付了 165 个不同画面。

### 滑动阶段与参考项目

Sjmv2a 完整的 recent 日志最后还有[第十段](../private/boot-log.m2ur4o2g/recent/live.txt#L1483) 16 次换帧。此前只算前九段为 80.99 帧/秒，加上末段后为 79.22 帧/秒。247 次换帧中有 196 次间隔超过 10 ms。这些慢帧从上一帧确认到下一次验证就绪平均 1.13 ms，验证就绪到显示处理开始 8.62 ms，准备 0.26 ms，写入显示配置到确认 4.24 ms。[计时边界](display/HesFrameFlow.h#L470)将四段分开。中间的 8.62 ms 包含显示请求等待及生产者依赖，不能整段算成 GPU 执行。共 176 次在写入显示配置之前就已超过一个刷新周期。

Baldur [R167 同机记录](../UniXNU-baldur/records/2026-12-26-r167.md#L42)里，`two-moving` 为 165.00 帧/秒，[程序](../UniXNU-baldur/scripts/baldur-metal-check.mm#L787)向 Metal 图层提交绘制，移动上层窗口。默认全屏天气为 41.79 帧/秒，关闭 GMEM 为 30.25 帧/秒。拖窗、天气和应用列表的工作量不同。HES 验收以点开列表、第二次展开、持续手指移动时的确认换帧为准。

### Metal v31 第七版

* [资源登记](scripts/hes_metal_desktop.py)引入 NativeMetal `80333c5` 的渲染资源、堆、计算重放和驻留批处理。沿用原编码器内嵌的使用记录与临时向量，一次进 Rust 登记整组。保留阶段、写权限、第二平面、物理访问冲突和资源寿命处理。
* [纹理池](gpu/HesTextureChoice.h)仍限制为 192 MiB、128 项。按最新物理容量保护最多 128 MiB 的私有目标与 48 MiB 的已有 CPU 视图。可复用的桌面单层、单样本 GPU 私有彩色纹理第一次分配时，1 至 32 MiB 之间按当前二次幂区间的八分之一对齐，额外容量小于 12.5%。失败重试恢复精确大小。物理容量计入驻留，逻辑大小决定 UBWC 标志面，尺寸和行距不变。未提前申请内存。
* [同一颜色目标的相邻渲染](gpu/HesFetchPair.h)延长 GMEM 分块驻留，限相同附件、同一采样和安全的帧缓冲读取顺序。保留资源别名、写冲突、显式同步、分段栅栏和空间检查。可用 `HES_DISABLE_A840_FB_PAIR=1` 单独停用。[对照](../private/boot-log.m2ur4o2g/pass41.log#L1434)与[合并回放](../private/boot-log.m2ur4o2g/pass41.log#L106)中，分块执行从 4 次降到 2 次，等待从 12 条减为 8 条，保留 4 个分段栅栏。实际命中看 `WK31 j` 两个计数，不能将回放结果当作实机收益。
* [提交路径](gpu/pipeline.py)保留同队列、同 VM、完整访问清单和写冲突检查。仅对 WS 逐一验证上一次提交后新增的至多 32 个映射，必须全部为无别名、无设备维护、未占用的本地系统缓冲区。缺项、导入、别名、显式依赖仍走原等待。`--pipeline` 的 `CHAIN` 每 512 次调用输出累计退回分类及实际新增映射后发出的任务数。
* [提交计时](gpu/desktop_submit.rs)在排空窗口内截取近期提交线程各阶段完成的区间。每类最多八段，包含准备、PM4、锁、缓存和 IB、内核调用、后处理。工作线程并行，不能与主线程条件等待相加。[唤醒记录](gpu/HesCaWake.h)给出主线程在两次更新之间首末次查询与有效期限，缺失不能推断线程没有被唤醒。`--clicks` 可按抬手对齐。每条 [NOTE](gpu/desktop_note.inc) 仍为 128 字节，兼容上一版记录。
* [主机测试](../private/boot-log.m2ur4o2g/pool41.log#L269)覆盖三组 Rust 测试共 127 项。单独运行纹理淘汰、PM4、提交依赖、时序和解码检查。

## Sjmv2a 实测

2026-12-30 19:58（UTC+8）仅写 boot_a。启动后 80.33 秒见 [Finder](../private/boot-log.m2ur4o2g/boot/live.txt#L679)。[主屏](../private/boot-log.m2ur4o2g/boot/live.txt#L191)和 [CA](../private/boot-log.m2ur4o2g/boot/live.txt#L497) 都是 165 Hz。用户确认更顺、画面正常，开机一段时间后感觉非常流畅。20:24 再次 fetch，Baldur、NativeMetal 和 UniXNU 参考树均无新提交。

用 `hes/scripts/panel-cadence.py` 分别读 `private/boot-log.m2ur4o2g/{boot,meter,recent}`，同一次开机，采集有间断。下表仅计算同次单指移动附近可配对的换帧，动作和场景不同，不能当作同场景对照。

| 记录 | 有效移动 | 确认换帧 | 帧/秒 | ≤10 ms | ≥20 ms | 最长 ms |
|---|---:|---:|---:|---:|---:|---:|
| [boot](../private/boot-log.m2ur4o2g/boot/live.txt#L2032) | 5.425 s | 588 | 108.38 | 324 | 6 | 35.34 |
| [meter](../private/boot-log.m2ur4o2g/meter/live.txt#L311) | 5.509 s | 537 | 97.47 | 256 | 19 | 68.17 |
| [recent](../private/boot-log.m2ur4o2g/recent/live.txt#L1483) | 3.118 s | 247 | 79.22 | 51 | 12 | 36.61 |

* 最快的 489 ms 移动约 124.74 帧/秒。首段 1.792 秒移动约 118.85 帧/秒，同一 4.003 秒窗口含停留约 114.16 帧/秒。`boot` 的 51 次点击首帧中位 13.33 ms，后八帧加权约 70.39 帧/秒。
* 用户确认反复开关应用列表。抬手时间约 [302.304](../private/boot-log.m2ur4o2g/boot/live.txt#L3275)、[305.086](../private/boot-log.m2ur4o2g/boot/live.txt#L3355)、[311.810](../private/boot-log.m2ur4o2g/boot/live.txt#L3551)、[329.901](../private/boot-log.m2ur4o2g/boot/live.txt#L3778) 秒。第一帧 11.85–14.36 ms，第二帧 102.56–108.04 ms。第二帧进入显示校验前 80.03–85.50 ms 没有 GPU 任务，同期 CA 更新间隔 78–81.75 ms，合成主线程运行约 4.25 ms。更新内的纹理分配另占 3–14 ms。CA 按时段关联，无法把空档全部归到某个线程、API 或设备。四次均无温控热档，但降温策略在生效。
* 持续合成另有瓶颈。[1322.582–1326.585 秒](../private/boot-log.m2ur4o2g/recent/live.txt#L13) 300 帧中 358 个桌面任务平均执行 7.91 ms，285 个在已确认的 902 MHz 下平均执行 7.32 ms。[1393.017–1397.020 秒](../private/boot-log.m2ur4o2g/recent/live.txt#L1148) 260 帧中 259 帧直显，平均等画面就绪 8.48 ms，准备 0.27 ms。两段不可相加。[实际使用过 826 MHz](../private/boot-log.m2ur4o2g/boot/live.txt#L4223)，但首段收到的 15 个 `WK31` 的 `l` 尾部均为零，不能把改善归到新列表直写。
* [首轮结尾](../private/boot-log.m2ur4o2g/boot/live.txt#L4248)锁存 10880，丢失 0。[HID](../private/boot-log.m2ur4o2g/boot/live.txt#L4200) 错误 0。未改画质、分辨率、临时 Data 和温控。

## CCHGRs 实测

2026-12-30 18:06（UTC+8）只刷 boot_a，约 81.6 秒见 [Finder](../private/boot-log.w1kj3b7b/boot/live.txt#L972)。[面板](../private/boot-log.w1kj3b7b/boot/live.txt#L199)与 [WindowServer](../private/boot-log.w1kj3b7b/boot/live.txt#L506) 均读到 165 Hz。用户反馈画面正常，仍有掉帧。[结尾](../private/boot-log.w1kj3b7b/boot/live.txt#L3711)下发与锁存各 2568 次，软件同步和丢失计数均为零。完整锁存可以与低帧率同时出现。

* `panel-cadence.py --drag` 只保留[两段](../private/boot-log.w1kj3b7b/boot/live.txt#L1726)共 594.454 ms 的单指移动。55 次换帧约 92.52 帧/秒，26 次超过 10 ms，其中 19 次下发已超过 6.06 ms。4 次至少 20 ms，最慢 42.354 ms。上版 108.37 帧/秒来自 2.159 秒，操作也不完全相同。
* `--frames` 合并相邻两段且不重复计数，8.148 秒共 549 帧约 67.38 帧/秒，包含操作间停顿。`--pacing` 只收到前段完整的 [FLOW](../private/boot-log.w1kj3b7b/boot/live.txt#L2010)，266 帧中 258 帧直显，37 帧至少 20 ms，最长 461.742 ms。不能将停留时长算成连续拖动掉帧。
* `--clicks` 记录 9 次混合点击，第一帧中位 16.28 ms，随后八帧加权 90.77 帧/秒，43/72 超过 10 ms。[163.939 秒](../private/boot-log.w1kj3b7b/boot/live.txt#L1506)第一帧 41.27 ms，校验前 28.46 ms。其中 CA 等提交 8.25 ms，同期内核桌面提交累计 7.55 ms，进锁约 1 µs。两段可以重叠，无法从这次记录细分成缓存、固件和调度各自的用时。
* [176.725 秒](../private/boot-log.w1kj3b7b/boot/live.txt#L1699)抬手后第六次换帧中，GPU 排队约 1 µs，合成任务运行 10.06 ms。[178.104–182.129 秒](../private/boot-log.w1kj3b7b/boot/live.txt#L2132)337 次已校准合成任务平均排队 0.50 ms，运行 5.61 ms，尾部 0.012 ms。任务数与换帧数不同，646 MHz 档完成 252 次，902 MHz 档仅 8 次。

## 按合成耗时选档和列表绘制

2026-12-30 19:29（UTC+8）再次抓取参考树。Baldur `1e6e12ea9`、NativeMetal `2ff51c48d9` 和 UniXNU `bd69c18` 与对应远端一致。

* [策略](display/canoe_perf.inc)保留 902 MHz 原有门槛。参考 Baldur 的 826 MHz 档，使用本机 .117 OPP 13 和 BW9。只有近期连续显示、有代价较高的合成任务、硬件忙、CPU 峰值低于 70 °C、GPU 与 DDR 传感器最高低于 62 °C 且温控允许时才补中间档。固件确认拒绝后本次启动停用，超时不重发。`MARK GMU STEP` 记录命中次数及在已确认档位完成的任务数。
* [Metal v31 的 v6 改动](scripts/hes_metal_desktop.py)让 9–64 次绘制的单色 LOAD/STORE 在裁剪框逐次与之前所有绘制的包围盒分离、无屏障、布局及描述符检查通过时也可走 SYSMEM。超过 4 块的较大表面最多分别计算 16 块范围。面板原生 2304×1440 FP16 测试只用 2 块。`WK31` 可选尾部 `l` 是大于 8 次绘制的直写批次与跳过的空块数，仍每 128 次提交汇报。
* [命令回放](../private/boot-log.w1kj3b7b/pass40.log)可用 `python3.14 -B hes/scripts/test-baldur-gmem.py --display-lists` 复算，覆盖横竖屏、线性、TILED_6_3、UBWC_4、边界、重叠、整屏与禁用开关。单写后单读的已有延迟同步得以保留。[原始策略](gpu/HesPassCost.h)与回放都不依赖窗口名称或特定分辨率。

## 合成时钟与纹理复用

2026-12-30 18:00（UTC+8），重新获取 Baldur `1e6e12ea`、NativeMetal `2ff51c4`、UniXNU `bd69c18`，均无新提交。v31 桌面插件的 `a840-ws-private-lifetime-v5` 包含以下变更。

* 参考 [Baldur 的每屏提前唤醒](../UniXNU-baldur/patches/native-metal/baldur-sync-fastpath.patch)，由[主屏计时器](display/fast_present.py)在安装成功后通过[只读接口](patches/xnu/hes-d101.patch)发布生效频率。`MARK DPU CAHZ a5` 表示有调用方读到了 165 Hz。这个值表示桌面节拍，实际换帧继续看 `DRAG` 和 `FLOW`。不使用旧的 60 Hz 启动参数或静置 55 Hz 的链路频率。
* [合成时钟](gpu/HesCaCadence.h)首次读到有效值后缓存，失败时至多每秒重试一次，多屏或未知档位沿用各屏估计。165 Hz 漏一拍导致两次唤醒相隔 12.12 ms 时，仍用 6.06 ms 周期。仅在下一次计划唤醒超过 1.5 周期且频率至少 120 Hz 时把提前量调到 1/5 周期。一次更新最多立即唤醒一次，超过三个周期未更新则继续使用系统计划。[模拟用例](tests/ca-cadence.cpp)中的 240 Hz 只测计算，不代表这台面板支持该模式。
* [移植层](scripts/hes_metal_desktop.py)将上游的私有纹理免 CPU 映射扩展到限定格式的线性和 TILE6_3 颜色目标，仅允许合成进程独占的非导入单采样 2D 纹理。CPU 可访问的调用仍须有有效映射。[缓存](gpu/HesTextureChoice.h)在现有 192 MiB 限额内优先保留最多四个 GPU 专用目标和两个 CPU 视图。
* [GPU 生产者通知](gpu/producer_wake.inc)将硬件完成和驱动完成清理分开，防止两者之间登记等待的显示请求漏收完成通知。冷启动时在开启计时器时读取 TE 基线，仍由后续真实边沿确认。保留亮屏触控、滑停防抖、原始特效和温控。
* [点击等待](patches/xnu/hes-click-wait.patch)在 waitq 清除线程阻塞原因前保留它。`panel-cadence.py --clicks` 对齐同一次抬手的时间戳，给出最长主线程等待与校验前时间段的重叠。不同线程的等待不可相加，IPC 等待也可能是正常休眠。`no_job_us` 为区间内累计无在途任务的时间，不代表连续空闲。

## orMBZA 实测

只刷 boot_a。用户确认画面正常，仍掉帧。[面板 165 Hz](../private/boot-log.gg_s038_/boot/live.txt#L175)，[Finder 启动](../private/boot-log.gg_s038_/boot/live.txt#L680)。[记录结束前](../private/boot-log.gg_s038_/boot/live.txt#L3781)，临时 Data、写页、刷盘与 I/O 错误计数符合预期。系统卷[三组首读](ufs/CANOE-MCQ.md#ormbza-实测)达到 501 / 682 / 713 MB/s。

* `python3.14 -B hes/scripts/panel-cadence.py private/boot-log.gg_s038_/boot --drag` 共 10 个窗口，2.159 秒有效移动，234 次换帧，108.37 帧/秒。95 次超过 10 ms，其中 49 次下发已晚于一个周期，另 46 次下发早但确认晚。6 次至少 20 ms。背景负载和手势不同于上版的长滑动，不据此判定回退。
* `--clicks` 涵盖 22 次抬起，含不同操作。第一帧中位数 13.72 ms，后八帧加权 67.27 帧/秒。[187.333 秒的点击](../private/boot-log.gg_s038_/boot/live.txt#L1760)第二帧 116.90 ms。同期[桌面合成](../private/boot-log.gg_s038_/boot/live.txt#L1784)间隔 80 ms，合成线程 CPU 4.25 ms。编码 33.25 ms，其中分配约 99 MiB 新纹理用 28 ms，含 BO 分配 13.5、GPU 映射 6.5 和 CPU 映射 7.5 ms。复用和新分配字段分别计 GPU 专用复用、各类新纹理，不能推断全是 GPU 专用纹理。
* [197.344 秒的点击](../private/boot-log.gg_s038_/boot/live.txt#L1985)第二帧 97.16 ms，校验前 86.49 ms，GPU 无任务累计 78.28 ms，UFS 命令和页均为零。该次 [WAITS](../private/boot-log.gg_s038_/boot/live.txt#L2007) 未见所跟踪主线程就绪后等待调度超过 2 ms。Dock 最长一次阻塞 57.75 ms，WindowServer 为 14 ms。记录包括正常等消息，不能仅凭最长等待确定依赖关系。

## CebX6e 实测

2026-12-30 16:17（UTC+8）实机从 Fastboot 写入，只更新 boot_a。用户确认画面正常、操作更顺，运行了一次[系统文件读测试](ufs/CANOE-MCQ.md#cebx6e-实测)。[面板 165 Hz](../private/boot-log.w_g5t69u/boot/live.txt#L154)，[Finder 启动](../private/boot-log.w_g5t69u/boot/live.txt#L682)。临时 Data 保持启用。

| 记录 | 滑动时长与实际锁存 | 加权帧率 | 超过 10 ms | 至少 20 ms | 点击首帧中位数 | 点击后八帧加权帧率 |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| [开机及测速](../private/boot-log.w_g5t69u/boot/live.txt) | 1.212 秒，104 帧 | 85.84 | 66 | 6 | 13.30 ms | 97.57 |
| [后续使用](../private/boot-log.w_g5t69u/current/live.txt) | 5.954 秒，796 帧 | 133.70 | 165 | 5 | 13.30 ms | 81.38 |
| [第三段](../private/boot-log.w_g5t69u/power/live.txt) | 3.709 秒，497 帧 | 134.00 | 106 | 0 | 19.48 ms | 86.96 |

只累计两端都有近期移动、属于同一手势的锁存间隔。第三段峰值窗口中有 0.339 秒有效滑动，50 帧，约 147.38 帧/秒。每个窗口都可能含停顿和数次移动，场景与负载不同。165 Hz 屏幕每次刷新间隔 6.06 ms。后两段合计 271 个超过 10 ms 的间隔，其中 148 个在下发时已经超出一周期。

用户确认展开或关闭应用列表时有停顿。[1587.513 秒](../private/boot-log.w_g5t69u/current/live.txt#L355) 的点击后第二帧间隔 113.673 ms，显示校验前 102.010 ms，GPU 没有任务 91.093 ms，系统卷读命令、读页均为零。同期桌面合成更新间隔约 77.5 ms，计时线程 CPU 时间约 4.25 ms。线程没有运行的原因尚不能仅凭这一点确定。用 `panel-cadence.py 采集目录 --clicks` 和 `--drag` 分开复算。

## dQNKRk 实测

2026-12-30 15:06（UTC+8）从安卓 .117 启动 [dQNKRk](../HANDOFF.md#接手先看这里)。[面板](../private/boot-log.kp3j4zk8/boot/live.txt#L96) 165 Hz，临时 Data，[Finder](../private/boot-log.kp3j4zk8/boot/live.txt#L680) 在设备时钟 74.852 秒启动，z3oL13 为 83.060 秒。两次不是同负载，无法归因给单项补丁。用户反馈画面正常，仍掉帧。手势记录不含应用身份。2026-12-30 15:17 复查参考仓库，UniXNU 更新到 `bd69c18a67`，仅设备资料有变动，Baldur 仍为 `1e6e12ea9a`，NativeMetal 仍为 `2ff51c48d9`。

* `python3.14 -B hes/scripts/panel-cadence.py private/boot-log.kp3j4zk8/boot --drag` 的 11 段有效滑动共 3.667245 秒、427 次实际换帧，116.44 帧/秒，4 次达到 20 ms，最慢 36.473 ms。验证前、等 GPU、准备和显示确认的均值分别为 1.166、2.911、0.451、4.059 ms。145 次超过 10 ms 的间隔中，83 次在编程前已经超过一个周期。显示确认含等待物理刷新边界。
* 同命令换成 `--clicks`，39 个窗口首帧中位 13.734 ms，后八次加权 72.36 帧/秒，192/312 次超过 10 ms，最慢间隔中位 18.259 ms。37 个窗口首帧有温控标志。10 个超过 50 ms 的最慢间隔全部在第二帧，合计 914.865 ms，其中验证前无 GPU 任务 760.826 ms。其余 29 个窗口后八次约 100.98 帧/秒。
* [485444 ms 抬手](../private/boot-log.kp3j4zk8/boot/live.txt#L4890)后首次确认 10.760 ms，第二次 114.862 ms。验证前无 GPU 任务 92.922 ms，温控未锁住。附近的合成更新前有 78.25 ms 空档，编码 28.25 ms，纹理分配占 23 ms，其中 BO 分配 9.75 ms、GPU 映射 5 ms，清零 0。显示区间和合成记录没有共同帧号，时间有重叠。不能把无任务都归为 CPU 计算，也不能把一次操作当作全部掉帧原因。
* `MARK DPU SLIP` 五个十六进制字段为毫秒时间、有效样本数、延迟的指数移动平均微秒、提前调整数和超过 2 ms 的延迟次数。最后一条样本的平滑延迟 153 微秒。只缩短已确认 165 Hz 下一次 TE 前的定时器，仍由硬件状态决定释放。

## JAiJ4P 实测

2026-12-30 13:57（UTC+8）只刷 [boot_a](../private/boot-log.5fsy40y0/flash.log)。[首启记录](../private/boot-log.5fsy40y0/boot/live.txt) 中用户确认展开和滑动更顺，画面正常。二次启动失败，暂停使用这版，详见 [Data](ufs/CANOE-DATA.md)。以下是同一记录工具测得的有效窗口，场景与样本时长不同，不能把差值归给单项补丁。

| 版本 | 轻点样本 | 首次换帧中位 | 后 8 帧总计帧率 | 每次最慢间隔中位 | 连续滑动 |
| --- | ---: | ---: | ---: | ---: | ---: |
| z3oL13 | 34 | 16.36 ms | 73.68 | 24.17 ms | 570 次 / 6.632 秒 |
| JAiJ4P | 18 | 21.18 ms | 77.04 | 18.27 ms | 279 次 / 2.486 秒 |

4 段连续滑动加权 112.23 帧/秒。确认间隔超过 10 ms 的 105 次中，55 次在写入显示寄存器之前已经用尽 165 Hz 的 6.06 ms。后续确认中含等刷新边界的时间，不能全部作为软件开销扣除。后八帧有一次间隔 79.943 ms，GPU 空档 70.889 ms，UFS 命令与页数均为零。115 条合成记录中，复用约 820 MiB，新申请约 290 MiB，清零合计 4.75 ms，分配合计约 272.5 ms。标记器只有采样，不能据此断定空档全部由分配引起。

## z3oL13 实测

[12 月 30 日的采集](../private/boot-log.5gw8i333/boot/live.txt)含 165 Hz、Dock、Finder，用户反馈第二次展开更顺，画面正常。记录结束前编程和锁存均为 7,807，未见 DPU 丢失。用 [panel-cadence.py](scripts/panel-cadence.py) 的 `--clicks`、`--drag` 统计，轻点由一帧加随后八帧构成。样本含不同应用，面板扫描次数不计作新画面。

| 指标 | xMDYUq | z3oL13 |
| --- | ---: | ---: |
| 轻点窗口数 | 42 | 34 |
| 后续八次锁存折算帧/秒 | 67.81 | 73.68 |
| 每组最慢间隔中位数 | 30.235 ms | 24.169 ms |
| 持续滑动区间帧/秒 | 95.19 | 85.95 |

首帧中位 16.365 ms。272 段后续间隔中 189 段超过 10 ms，9 个窗口至少一段超过 33.33 ms，只有 5 个窗口达到每秒 100 帧。19 个滑动区间共 6.632 秒、570 帧，24 段至少 20 ms。对照次序、负载和场景没有固定，不能推断所有场景都改善。轻点最长帧中，检查前无任务间隔中位数 11.53 ms，桌面 GPU 工作中位约 9.26 ms，流水线阶段有重叠。

423 条帧记录完整。234 个长更新样本的纹理分配调用累计 1,763 ms，同批前台清零累计 290.75 ms。82 次重置中 58 次用了提前清好的内存。轻点窗口内 31 条长更新，24 次重置命中 17 次，分配累计 255.75 ms，清零 103 ms。分配调用耗时含抢占和等待。不能全部归于 GPU 执行。

## v31 桌面渲染和 UFS

2026-12-30 13:39（UTC+8）复查 Baldur `1e6e12ea9a`、NativeMetal `2ff51c48d9`、UniXNU `58fd80fd6f`。保留原有 14 项补丁和 HES 的 A840 分块、UBWC、FP16、调度、触摸与显示时序。新增 [资源释放](gpu/hes-a840-retire.patch)、[桌面纹理池及呈现](scripts/hes_metal_desktop.py) 和 [工作量记录](gpu/update_costs.inc)。在途 GPU 命令继续持有资源和地址，批量回收由完成事件驱动。仅符合条件的 WindowServer 私有渲染目标可免 CPU 映射，导入、共享、截屏仍走原映射。纹理缓存最多 192 MiB、128 项、空闲 8 秒。唤醒点受每块显示器实际节拍限制。维持原分辨率、默认透明和 165 Hz。HES 的 .117 GPU 固件、A840 寄存器和面板参数按本机保留。

[主机复现](scripts/test-desktop-pool.py)沿用构建的 `--os-root`。后端 26、规划 51、接口 47 项通过。[存储实现及边界](ufs/CANOE-DATA.md)。

## xMDYUq 实测

2026-12-30 12:39（UTC+8）刷入 [xMDYUq](../HANDOFF.md#xmdyuq-构建记录)。[WCM](../private/boot-log.zdwh1r69/boot/live.txt#L439) 和 [Finder](../private/boot-log.zdwh1r69/boot/live.txt#L902) 已启动。用户反馈展开明显更顺，画面正常。[采样末尾](../private/boot-log.zdwh1r69/boot/live.txt#L3994)记到 14149 次桌面提交、12462 次显示生效，dpu_lost=0。

* [42 个轻点窗口](../private/boot-log.zdwh1r69/boot/live.txt#L982)首次换帧中位 17.80 ms，之后八次中最慢间隔的中位数由 AQTC7l 的 54.42 ms 缩至 30.24 ms。后八次加权 67.81 帧/秒，238/336 个间隔超过 10 ms，7 个窗口达到 100 帧/秒。18/42 个窗口的最慢间隔超过 33 ms，5 个超过 50 ms。包含不同应用和动作，仅统计 250 ms 内完成九次换帧的轻点。[15 个连续滑动窗口](../private/boot-log.zdwh1r69/boot/live.txt#L950)共 9192.418 ms、875 次换帧，95.19 帧/秒。386 个间隔在 10 ms 内，33 个达到 20 ms，最长 65.856 ms。
* 746 条帧记录中间缺 328 个序号。514 条 CA 详细更新里有 53 条结束在轻点窗口内，53 条均允许调度回调异步提交。其中 20 条重置压缩纹理，WC 路径累计处理 901 MiB，普通路径 0。主线程重置共 222.25 ms，填零占 221.75 ms。[一次处理 79 MiB](../private/boot-log.zdwh1r69/boot/live.txt#L1004) 光是填零就用 40 ms。慢更新为选择性记录，不能外推到所有帧。
* [295478 ms 抬手](../private/boot-log.zdwh1r69/boot/live.txt#L3380)后的首次换帧 18.901 ms，下一次 115.658 ms，其中显示检查前无 GPU 任务 94.587 ms。对应的两次 CA 更新之间有 70.75 ms 空档，本次编排 41.25 ms，包含资源管理 28.50 ms、清零 8.50 ms。这些视角相互重叠。检查前无任务时长中位 14.98 ms（匹配 38 次），桌面 GPU 执行中位 8.97 ms（37 次）。

## v30 提前清零

[驱动适配](scripts/hes_metal_ready.py) 的开关是 `--ready-textures`。沿用 v29 的 WC 协商和提交顺序。桌面稳定后，[后台任务](gpu/ready_texture.inc)从原纹理池取出已退休至少 48 ms、4 到 48 MiB 的单采样 UBWC 纹理。一次保留一块，仍计入原有数量和字节预算。验证所有者、代数、租约、地址、容量及映射后才清零。后台拿不到锁就保留原来的前台清零。内存回收、故障、关闭和过期均取消复用。可用 `HES_DISABLE_READY_TEXTURES` 关闭。

[复用检查](gpu/HesReadyTexture.h)要求整块已清零，前台仍写压缩标志并处理可见性。CA 后缀 t 在 v29 基础上增加成功复用已清零的容量和前台新分配耗时，分别以 0.5 MiB 和 250 µs 为单位。记录是主线程抽样。工作计数解析同时补齐 WK28、WK29、WK30。

## AQTC7l 实测

2026-12-30 12:08（UTC+8）只写入一次 boot_a。首次启动有 [165 Hz 时序](../private/boot-log.tfssh1_0/boot/live.txt#L92)，[最后一段](../private/boot-log.tfssh1_0/boot/live.txt#L4006)停在 40 次换帧，WindowServer 43 次提交，未见 Dock。USB 中断约 37 秒后重新枚举，设备计时重新开始。主机在这段期间没有发出第二次重启命令，记录不足以确定原因。第二次启动 [HID 队列就绪](../private/boot-log.tfssh1_0/retry/live.txt#L240)，[末次计数](../private/boot-log.tfssh1_0/retry/live.txt#L3560)为 4340 次成功提交，4302 次显示生效，未报丢失。用户确认进入桌面、画面正常，随后更正为仍掉帧。

* [22 个轻点窗口](../private/boot-log.tfssh1_0/retry/live.txt#L671)按抬手后 250 ms 内有九次换帧统计。首次换帧中位 11.60 ms，随后八次最慢间隔中位 54.42 ms。130/176 个间隔超过 10 ms，加权 56.88 帧/秒。点击包含不同操作，缺少九次换帧的停顿未计入。7 个[连续滑动窗口](../private/boot-log.tfssh1_0/retry/live.txt#L1138)共 3857.644 ms，376 次换帧，97.47 帧/秒。163/376 个间隔在 10 ms 以内，5 个达到 20 ms。
* 480 个帧记录序号连续。363 个 CA 更新有详细分项，均为选择性慢更新采样。35 个结束在上述九次换帧的窗口内，其中 20 个曾复用压缩纹理。一次更新可有多次提交，35 个都曾拒绝异步，4 个同时有异步提交。CA 依设备时间与点击关联，没有逐帧唯一标识。
* [150319 ms 抬手](../private/boot-log.tfssh1_0/retry/live.txt#L1387)后最慢间隔 85.782 ms。对应时段一次更新在桌面主线程花 70.5 ms CPU，三张压缩纹理重置共 67.5 ms。虽已少写约 75.5 MiB，仍须清零和同步。另一次[164784 ms 抬手](../private/boot-log.tfssh1_0/retry/live.txt#L1806)后最慢 71.834 ms，显示验证前 57.104 ms 无在途任务，桌面 GPU 耗时 9.489 ms。邻近更新没有命中压缩纹理复用，创建资源 27.0 ms，提交 32.5 ms。不可把重叠的 CPU 和 GPU 时间相加。

复核可运行 `python3.14 -B hes/scripts/panel-cadence.py private/boot-log.tfssh1_0/retry --clicks`，滑动使用 `--drag`。前一段启动记录放在同级的 `boot` 目录。

## v29 大纹理缓存维护和提交

参考 [Baldur owned-cache Layer 2](../UniXNU-baldur/patches/native-metal/baldur-owned-cache.patch) 和 [NativeMetal 提交队列](../reference/NativeMetal-main/objc/NativeAdrenoMetalV2/NativeAdrenoMetalV2.mm#L31538)。[内核](gpu/owned_wc.py)为 WindowServer 提供可选 BO_MAP 请求，在 CPU 映射后确认私有分配、写合并、逐页不可缓存以及 GPU 的 NC、Outer Shareable 属性。[Metal](scripts/hes_metal_wc.py)仅对已确认的至少 1 MiB 的自有二维纹理以 dsb sy 代替逐行缓存维护。保留所有权、可见性标记、像素清零和 UBWC 标志。映射拒绝后沿用旧方式，导入画面、指令缓冲及其他进程没有加入。门槛按字节计算，未限定屏幕尺寸。

[桌面阶段](scripts/hes_metal_parallel.py)在第 128 次提交后才启用并行填零和合成计时。仅含已注册调度回调的提交可交给现有实时队列，显示、截图、事件等待或信号、分段、影子同步及错误继续执行原有约束。原来的完成通知和显示前排空保留。单独禁用的运行开关为 `HES_DISABLE_CHECKED_WC`、`HES_DISABLE_WS_SCHEDULED`、`HES_DISABLE_PARALLEL_RESET`。

用 [后端回放](scripts/test-wc-texture.py)验证新旧内核、拒绝回退、失败不重试、可见性和纹理内容。27 项通过。[帧记录回放](scripts/test-frame-flow.py)覆盖新旧记录、分段丢失和全部 256 种提交条件。WCM 是申请映射的里程碑，CA 后缀的 WC/regular 是该次更新桌面主线程在大纹理重置或发布时用屏障或普通维护处理的字节量，每项在 255.5 MiB 饱和。重复处理同一块内存会重复计数，工作队列不计入主线程。reset_fill 为 reset 子集。

## sBsDtj 实测

12 月 30 日 11:41（UTC+8）只写入 boot_a 后重启，[两轮面板同步 165 Hz](../private/boot-log.4ns7lksg/boot/live.txt#L104)，[WindowServer](../private/boot-log.4ns7lksg/boot/live.txt#L378) 和 [Dock](../private/boot-log.4ns7lksg/boot/live.txt#L910) 启动。[最后一次采样](../private/boot-log.4ns7lksg/boot/live.txt#L3921)桌面提交成功 3236 次，错误 0 次。USB 正常枚举，未见两个重试标记，尚不能判定偶发故障消失。用户反馈点击展开仍掉帧，滑动顺。

* [12 次轻点](../private/boot-log.4ns7lksg/boot/live.txt#L1295)在抬手后 250 ms 内均有至少九次换帧。较长、间隔稀疏或中途被下一次触摸打断的窗口未计入。首帧中位 23.000 ms，之后八次换帧的最慢间隔中位 50.741 ms，65/96 个间隔超过 10 ms，加权 60.25 帧/秒。与 nltM5o 的 60.42 帧/秒接近。日志没有应用标签，后续轻点包含其他操作，不能逐次归为应用列表。[持续移动](../private/boot-log.4ns7lksg/boot/live.txt#L1539)仅两个窗口共 903.539 ms、78 帧、86.33 帧/秒，样本较短。
* [128.184 秒抬手](../private/boot-log.4ns7lksg/boot/live.txt#L1291)，触摸期间结束过一次 78.0 ms 的桌面更新。抬手后第三个间隔 46.976 ms，同期未见 UFS 命令，显示验证前有 24.132 ms 无在途 GPU 任务。同期 CA 更新到提交收尾前为 33.50 ms，排空不足 0.25 ms。[137.905 秒抬手](../private/boot-log.4ns7lksg/boot/live.txt#L1426)的第六个间隔 54.506 ms，验证前无在途任务 41.515 ms，桌面 GPU 执行 6.477 ms，硬件排队约 1 µs。
* [237.361 秒抬手](../private/boot-log.4ns7lksg/boot/live.txt#L2701)后第二个间隔 97.400 ms，验证前无任务 80.002 ms，同时 CA 更新中段 84.75 ms，GPU 执行 14.354 ms。各计时有交集。CA 中段包含等待和抢占，不能等同 CPU 绘制耗时。GPU 也有独立慢帧，如 [138.526 秒](../private/boot-log.4ns7lksg/boot/live.txt#L1475)的第三个间隔，验证前仅 2.928 ms，而 GPU 执行 12.252 ms。
* 录制期间关键记录序号间有 872 个空缺。缺少点击、路径或任务记录的窗口无法完整归因。v28 给 CA、CLICK、PATH、TASK、DRAG [单独留出一个环形队列](patches/xnu/hes-frame-events.patch)，同一连接每四次至少留一次给其他待取事件。

## v28 纹理复用和桌面计时

[单次初始化](scripts/hes_metal_reset.py)只对已退休并从自有池取出的 A840 UBWC 纹理生效。原前端已在设备锁外清空整块内存，后端持锁时再次清空像素。新路径核对根对象、地址、像素布局、总长度和标记区大小，继续初始化压缩标记、维护缓存并登记 CPU 写入。核对失败沿用丢弃旧缓冲并重新分配的处理。原接口及清除后恢复路径仍走完整重置，HES_DISABLE_SINGLE_RESET=1 可关闭省略步骤。[内存后端对照](scripts/test-single-reset.py)覆盖四个尺寸、非对齐边长和四种错误元数据。横屏全尺寸 FP16 每次命中少写 26,542,080 字节。实际命中率要由实机数据确认。

[计时](gpu/HesCaCost.h)按硬件桌面更新收集主线程时钟和独占区间。[报告](scripts/panel-cadence.py)中 main_cpu 与各分项重叠，off_cpu_est 含等待及被抢占，不能据此区分两者。encode 分项仅包括已覆盖的绘制、编码器和结束接口。other_wall_max 包含系统合成、未覆盖的 Metal 调用和量化误差。时长向下取整到 250 µs，省下的写入向下取整到 0.5 MiB。caw/async/blocked/rejected 分别表示调用、已排入后台、等待提交、候选筛选未通过，均为这一轮有无发生。contact 仅标记手指接触期间结束的更新。报告异步发送且有限流，窗口内的事件不一定属于同一帧。

## v27 点击路径

保留 165 Hz、原生分辨率、透明效果、横屏、静置降频和温控。构建参数在 nltM5o 基础上将 `--fetch-runs` 换为 `--ordered-prefix`。Metal 同名开关先构建 v27。

* [A840](scripts/hes_metal_runs.py) 只在片上整段有序、先普通写入一次后连续读取颜色、有至少两次自动依赖的桌面通道复用排序。保留载入依赖、混合读写的首次切换和显式栅栏。两种布局的[分块验证](tests/tiles-a840.inc)中同步从 4 次降为 2 次，完整等待指令仍有 8 条。WK27 的 prefix_edges 计实际分块中额外省去的依赖，替代 WK26 的 mixed_edges。
* 统计消息在后台发送，慢更新最短报告间隔 50 ms。CA 的 gap、encode、drain、finish 依次覆盖前次完成后至本次开始、进入完成回调前、排空提交、原始完成调用。单位 250 µs，超过范围时带 +。按同一开机时间轴关联，没有一一对应的帧号。迟到、丢失或相邻慢更新被合并时，无法用记录缺失证明流畅。
* [调度](display/canoe_perf.inc)在有效轻点后 180 ms 内，只有最近 12 ms 仍有合成负载证据才对 Prime 叠加额外限速。沿用原有温控和滚动上限。降温状态允许抬手时先读 TSENS5，无权单凭这次采样升频或提高总线档位。
* [USB](usb/cb3_243.h) 在首次静默重置后，或收到尚未发布 EP0 的断开及复位事件后，空队列可多等 300000 ms 的轮询预算。已发起控制传输及已有地址、配置的会话沿用原时限。[注册表检查](display/joint.inc)仅在遍历被打断时重新获取完整快照，冲突仍立即拒绝。恢复标记为 USB LATE ATTACH、USB REGISTRY RETRY。首次启动无日志，尚未确认命中路径。

运行 `python3.14 -B hes/scripts/panel-cadence.py <采集目录> --clicks`。按抬手时刻关联同一窗口内的首帧与随后最慢帧，0 表示首帧，1–8 表示后续间隔。PATH 统计硬件队列提交到驱动收回的重叠区间并集，no_job_us 为提交前和整段中没有在途任务的时间，涵盖桌面与应用。硬件执行与排队按该区间内收回的完整任务汇总，跨边界时标明，时钟未经校准则不换算。TASK 的读页数和命令数是全局增量，锁等待在提交时间内，温度和策略为最近一次采样。各项不可相加，无从用同时发生推断是某个应用的读盘。

## nltM5o 实测

* 普通重启后恢复 [165 Hz](../private/boot-log.qtilgx7f/boot/live.txt#L109)。用户反馈点击展开与上版无明显区别。对 [click](../private/boot-log.qtilgx7f/click/live.txt#L75) 运行 `--clicks`，11 次抬手的首帧中位为 13.389 ms，随后八个间隔最慢值的中位为 50.687 ms，64/88 个间隔超过 10 ms，加权 60.42 帧/秒。9 次最慢间隔的验证前空档为 25.440–62.362 ms。采集含其他轻点，无法标出具体应用。
* [161621–165634 ms](../private/boot-log.qtilgx7f/click/live.txt#L328) 262 次锁存全部直显，65.29 帧/秒，302 次桌面任务平均排队 1.049 ms、执行 6.349 ms。紧接的窗口为 101.55 帧/秒，执行平均 4.047 ms。[更早的 135255–139269 ms](../private/boot-log.qtilgx7f/boot/live.txt#L1575) 为 32.88 帧/秒，132 个任务均在低档，平均排队 9 µs、执行 15.651 ms。不能把这些均值逐一套到某次抬手。

## nltM5o 点击展开

保留 pD9P8K 的 165 Hz、原始分辨率、透明效果和 v26。构建命令为 `bash hes/build-daily.sh --baldur-desktop --edge-input --fetch-runs --ui-memlat --blank-pace --hd224-165 --baldur-srgb --reuse-m6 --usb-fastboot --baldur-c4 --landscape`。用户已确认能进入桌面使用。

* [单指按下与抬手](package/HesInput.cpp)通过配对和 HID 发送成功后才送给[调频线程](display/canoe_perf.inc)。移动或第二根手指会取消轻点判定。独立按下及 260 ms 内无移动的抬手可让已排队的采样提前，目标延迟 25 µs。抬手后最多 32 ms 复用首帧带宽申请，受原有输入截止时间、温度、屏幕和存储状态约束。此路径不直接发出硬件命令。
* [GPU 提交](gpu/deferred.py)在前一次调频因锁忙未生效时，允许下一笔桌面任务在队列空闲且没有回收工作时取走仍有效的 646 MHz 请求。保留原来 902 MHz 请求的交接。请求保留时间小于 5 ms，过期、退档、屏幕熄灭与存储错误均撤销。DDR 里的 ui 只计实际取走的 646 MHz 请求，不等同于固件已应答。
* [桌面 GPU 计时](gpu/HesGpuTimes.h)在实测 165 Hz 下把普通档和高档的负载门槛按帧预算折算为 3.273 和 2.364 ms。仍需校时通过且最近三次有两次达标。120/60 回退沿用旧阈值，不改热保护。
* 运行 `python3.14 -B hes/scripts/panel-cadence.py <目录> --pipeline`。CLICK 在抬起后 250 ms 内记录首笔新验证的提交和随后八帧，按提交可用、等待、准备、确认四段统计首帧及随后最慢帧。抬手前已验证、没有连续动画、出现新接触时可能没有记录。CLICK 与 TAP 都不能直接证明画面对应的应用。

## pD9P8K 实测

2026-12-30 10:57（UTC+8）复查主线。Baldur 仍为 R177p `1e6e12ea`，NativeMetal 为 `2ff51c4`。[UniXNU 参考树](../reference/UniXNU-main)更新到 `58fd80f`，四个新提交只涉及文档和 NativeMetal 引用。实机使用的 HES 补丁保留。

* 与 E0gZok 相比，增加 `--hd224-165`。[呈现计时](display/HesDpu.cpp)在当前提交后看到一个合法 TE 周期、计数仍未跟上时，只允许两次 180 µs 快速复查，共享原有六次预算。仍要检查真实硬件计数、CTL 刷新、映射和缓冲所有权。用户确认显示正常，明显更顺，但点击展开时仍掉帧。
* [HD224](../private/boot-log._gyg9lot/boot/live.txt#L74) 从 60 Hz 切到 165 Hz。13 条指令完整，RATECHECK 两次均为 165。12 个同步周期内 AC/A4 两路计数从 6/6 变为 12/12，第二轮也是 12/12。[空闲后恢复](../private/boot-log._gyg9lot/boot/live.txt#L1464)是 55 → 165 Hz 传输分频切换。检查命令为 `python3.14 -B hes/scripts/check-panel-rate.py private/boot-log._gyg9lot/boot/live.txt`。
* [单指滑动](../private/boot-log._gyg9lot/boot/live.txt#L2288)合计 5 个有效窗口，639/5.741053 秒 = 111.30 帧/秒。[最长有效窗口](../private/boot-log._gyg9lot/boot/live.txt#L2761)中移动 2.784 秒，117.82 帧/秒。356 个间隔 ≤10 ms，2 个 ≥20 ms，最长 36.531 ms。[完整 4.032 秒](../private/boot-log._gyg9lot/boot/live.txt#L2744)换帧 440 次，109.13 帧/秒。七个含启动、动画、停顿的混合窗口 2056/28.142 秒 = 73.06 帧/秒。最后一次观测 ws_ok=4291，ws_error=0。
* `panel-cadence.py private/boot-log._gyg9lot/boot --drag` 中验证前、排队、准备、确认四段均值分别为 1.910、2.948、0.209、3.915 ms。283 个超过 10 ms 的间隔中，229 个在写显示寄存器前已用完 6.061 ms。慢帧四段均值 4.028、3.797、0.261、4.429 ms。上一帧的确认时间只用作参考起点，不等于 TE 时间。两次手滑内容、停留和温度不同，不能把均值之差全部归给某一个改动。
* [两次按下](../private/boot-log._gyg9lot/boot/live.txt#L2871)到下一次换帧分别用 26.046、40.188 ms，其中验证前 18.508、23.424 ms，等待 5.040、10.311 ms。按下后第一次提交可能早于实际点击，不能等同于展开用时。后续改用单指无移动抬起后新验证的首帧与连续八个间隔，配合硬件执行时间判断。

## E0gZok 实测

* 120 Hz，用户确认画面正常，体感与上版接近。应用列表[第一段](../private/boot-log.lzrf6ecw/boot/live.txt#L1884)、[第二段](../private/boot-log.lzrf6ecw/boot/live.txt#L1929)、[第三段](../private/boot-log.lzrf6ecw/boot/live.txt#L1996)的单指运动共 5.738053 秒，614 个锁存间隔，107.00 帧/秒。505 个间隔 ≤10 ms，3 个 ≥20 ms，最长 41.32 ms。按帧数加权，等待验证、排队、准备与硬件确认分别约 0.474、0.970、0.189、7.710 ms。硬件确认包括等待下一次刷新。
* 与运动窗口重叠的[完整前 4 秒](../private/boot-log.lzrf6ecw/boot/live.txt#L1868) 360 次换帧全部直显。随后 [447 次换帧](../private/boot-log.lzrf6ecw/boot/live.txt#L1920)区间的 489 个有效桌面任务平均执行 3.240 ms。连续滑动的 [WK26](../private/boot-log.lzrf6ecw/boot/live.txt#L1835) 多次没有混合读回优化命中。后面的[另一段操作](../private/boot-log.lzrf6ecw/boot/live.txt#L2463)为 43.15 帧/秒，任务执行平均 6.941 ms。低频和高频任务的工作量可能不同。
* 对 `private/boot-log.lzrf6ecw/boot` 运行 `python3.14 -B hes/scripts/panel-cadence.py <目录> --frames`，9 个窗口合计 36.415 秒，2650 次锁存，72.77 帧/秒。含非滑动与启动，勿与 `--drag` 混用。最后一次观测 ws_ok=7364，ws_error=0。

## v26 降低出帧开销

* 保持 qQ1TO5 的 120 Hz、横屏、默认透明、亮屏触控和停指过滤。日用参数把 `--tile-order` 换成 `--fetch-runs`。Metal 插件由 [hes_metal.py](scripts/hes_metal.py) 的同名选项构建。WK26 的 `mixed_edges` 是 `tiled_edges` 的子集，均按实际发出的分块计数。WK25 的同一位置为 `large_fb_auto`，不能跨版相减。
* [YLP 连续读回](gpu/HesFetchRuns.h) 按执行的绘制判定。只给已验证的 A840 桌面单颜色 FP16 分块任务排序。普通写入后首次读取保留实际同步，连续读取可省略规划器自动插入的依赖。显式屏障、存储写、多重采样、间接绘制仍走原路径。[两个分块的命令流](tests/tiles-a840.inc)在两种布局的样例中，10 次片内同步降为 4 次，不能将这项计数直接折算成帧率。
* [直显页表](gpu/HesScanoutGuard.h) 每份增加 4 KiB 位图，仅用于排除无交集的 512 KiB 段。地址折叠命中仍逐页比较。重建任意一边就撤销两者的关系。提交未完成时延后执行导入隔离检查，直显前仍要核对完成序号、真实页表和显示租约。
* [呈现](display/fast_present.py) 在首次直显失败时先尝试安装 GPU 完成通知和超时。只有两者都成功才暂缓 A2D 回退。任务已经完成或计时器申请失败时仍可立即走原路径。[换帧定时器](display/HesDpuCadence.h) 允许在同一个已确认时序内合并轮询。预测仅决定回调时间，双计数器、CTL、两条 VIG 和 SMMU 条件不变。
* 运行 `python3.14 -B hes/scripts/panel-cadence.py <采集目录> --drag`。同一次单指接触中，间隔两端各自前 40 ms 内都要有移动上报。每个窗口至少八个有效间隔，按实际用时加权，冲突与重叠的记录剔除。四项阶段是均值，最长间隔单独报告。与同窗口的 `--pipeline` 配合看桌面 GPU 工作量。两个时间轴有重叠。
* [165 Hz 构建 VCAP4b](../private/ufs-active.VCAP4b/linked.txt#L30) 使用 v25 和原厂 timing@5。已验证 ARM64 切换和回退分支，未上机。后续 60、120、165、240 Hz 多档需同时核对系统时序和面板行为。

## qQ1TO5 实测

* [114531–118538 ms](../private/boot-log.0gu2u12u/boot/live.txt#L1279) 186 次锁存，46.42 帧/秒，180 次直显。每帧验证前、等待、准备和确认依次 4.551、8.767、1.071、7.154 ms。[GPU 同窗口](../private/boot-log.0gu2u12u/boot/live.txt#L1285) 190 个桌面任务，执行均值 11.426 ms，低档应答 123 个。跨越这段的 [10 秒传感器峰值](../private/boot-log.0gu2u12u/boot/live.txt#L1321) 76.0 ℃，无法由峰值还原每一帧的温度或具体限频原因。
* [CAD](../private/boot-log.0gu2u12u/boot/live.txt#L3530) 累计 7688 次锁存，[PACE](../private/boot-log.0gu2u12u/boot/live.txt#L3541) 累计 13264 次短间隔、39871 次 1 ms、0 次长间隔。计时器次数只供分析唤醒开销。

2026-12-30 09:31（UTC+8）[从原厂安卓进入 Fastboot 并刷入](../HANDOFF.md#qq1to5-分块纹理和滑停)。用户确认滑停不抖、滑动更顺。[一次单指接触](../private/boot-log.0gu2u12u/boot/live.txt#L1829)共 12.975 秒、1813 次采样、270 次移动发布，抬起前 1.745 秒没有新的移动发布。记录无法精确确定手指物理停下的时刻。

* [两路计数和面板](../private/boot-log.0gu2u12u/boot/live.txt#L104)通过 120 Hz 复核。对 `private/boot-log.0gu2u12u/boot` 运行 `python3.14 -B hes/scripts/panel-cadence.py`，分别追加 `--frames`、`--pacing`、`--paired` 或 `--pipeline`。16 个无冲突窗口共 5183 次换帧、64.267 秒，混合平均 80.65 帧/秒，其中两段超过 100。[最快一段](../private/boot-log.0gu2u12u/boot/live.txt#L2115)为 4.002 秒 461 帧，115.19 帧/秒。窗口可含短暂停顿。
* [200358–204360 ms](../private/boot-log.0gu2u12u/boot/live.txt#L2219) 为 102.20 帧/秒，407/409 直显。紧接的 [204360–208365 ms](../private/boot-log.0gu2u12u/boot/live.txt#L2291) 为 81.15 帧/秒，323/325 直显。两段大于等于 20 ms 的间隔分别 5 和 21 次。上一帧确认到下一帧有效请求间的平均空档由 468 增至 2933 µs，确认阶段为 7741 和 7710 µs。不能从这些均值区分手势停顿、应用节奏和系统调度，也不能把 GPU 时间再加一遍。
* 34 条 WK25 的保守下界为 42478 次省略的分块内隐式依赖、1 次额外分块裁剪，2377 次大尺寸带屏障的读回任务与全自动屏障任务的下界相等。末次桌面采样 ws_ok=8118、ws_error=0。09:35 重新 fetch，Baldur 和 NativeMetal 参考树分别仍为 `1e6e12ea`、`2ff51c4`。
* [Baldur R166](../UniXNU-baldur/records/2026-12-26-r166.md#L36) 的 164.96 FPS 对应 `panel-rate` 的 `two-moving` 模式。单指拖窗的 99.6% 指新坐标占比。两项都不能替代 HES 的桌面滑动实测。HD224 的 [原厂 timing@5](../private/hes-android/panel.dts#L370) 与 timing@1 的 PHY、DSC、拓扑、时钟一致，区别是切换指令、频率和索引。

## v25 分块纹理与滑停

* [渲染改动](scripts/hes_metal_tiles.py)沿用 YLP 0006 的连续读回排序和 0008 的分块裁剪。仅处理 WindowServer 的单采样 FP16、单颜色、LOAD 和 STORE、TILED_6_3 或 UBWC_4。用 [HesTiledPass.h](gpu/HesTiledPass.h)识别一串读取当前颜色的绘制。第一笔可以是普通写入，这时保留从写入到读回的第一道屏障。后续只省略由驱动为重叠图元自动生成、且片上排序已生效的依赖。显式屏障、其他写操作、读回后又切回普通写入、SYSMEM、布局不明均走原路径。裁剪要求压缩块与原有传输对齐兼容。
* [指令回放](../private/boot-log.vi_lbyg9/order.SqE5bj)可用 `python3.14 -B hes/scripts/test-baldur-gmem.py --tile-order` 复现。两种布局的连续读回样例均为双块，每块少 6 条 SUBPASS_SLICE_FENCE，保留每块入口。WK25 的 tiled_edges 统计实际回放的分块内省略的自动屏障，tiled_clips 记录缩小的分块，large_fb_auto 统计只有自动读回屏障的单通道大尺寸 FP16 任务。WK25 计数按 128 次提交取样，不能折算成帧。
* [单指处理](package/HesTouchFilter.h)保留按下后第一笔斜向移动。滑动停下后逐轴退出跟随，连续越过静止范围或方向一致的缓慢移动可以重新起滑。大幅移动和抬手不等确认。HOLD 末尾 t 给出最后一次发布到抬手的毫秒数，便于把手指静止时间和滑动时间分开。不采集坐标。
* 构建命令为 `bash hes/build-daily.sh --baldur-desktop --edge-input --tile-order --ui-memlat --blank-pace --baldur-srgb --reuse-m6 --usb-fastboot --baldur-c4 --landscape`。

## FzZERV 实测

* [桌面启动](../private/boot-log.vi_lbyg9/boot/live.txt#L537)。用户确认滑动后手指仍贴着屏幕时会抖，松手即消失。[同一段单指接触](../private/boot-log.vi_lbyg9/boot/live.txt#L1086)到[后一次取样](../private/boot-log.vi_lbyg9/boot/live.txt#L1147)增加 697 个接触帧和 92 次非空报告，抬手次数维持 17，没有 HID 错误。[7.739 秒单指记录](../private/boot-log.vi_lbyg9/boot/live.txt#L1569)中有 1072 次连续采样，872 次未移动，发布了 168 次移动。整段包含拖动，不能把全部移动都算成噪声。
* 16 个不重叠的换帧窗口中仅有 [128245–132249 ms](../private/boot-log.vi_lbyg9/boot/live.txt#L1559) 达到 105.39 帧/秒，时间与停住时的抖动重叠。[241614–245617 ms](../private/boot-log.vi_lbyg9/boot/live.txt#L2842) 实测 95.93 帧/秒，有 11 个间隔 ≥20 ms，382/384 次直显。251676–255714 ms 为 84.45 帧/秒。部分样本包括停手、点按或动画，不能代表一种应用的持续滑动速度。
* 40 组 WK24 合计提前选择普通直写至少 2951 次、带读回直写至少 8845 次。[大尺寸 FP16 读回](../private/boot-log.vi_lbyg9/boot/live.txt#L2877)中非线性与总量的压缩计数下限同为 5897，带读回屏障的至少 4392，单绘制为零。仍需区分自动和显式屏障。
* [156087 ms 的按下](../private/boot-log.vi_lbyg9/boot/live.txt#L1795)到换帧 269.419 ms，其中 261.876 ms 在第一个显示请求通过验证前。该记录只覆盖到下一次画面确认，不能确定手势意图或区分应用、WindowServer 和程序主动延迟。

## v24 桌面读写与单指防抖

* 对照 YLP `expanded/TurnipMetal/mesa/0007-tu-autotune-Tune-a-compositor-s-passes.patch` 和本机 Mesa `tu_autotune.cc`，在 [HesPassCost.h](gpu/HesPassCost.h) 按这次任务的裁剪框估算带宽。单颜色、单采样、有内存支持的 LOAD/STORE 通道最多统计 8 次绘制。按每个像素可能先读后写计费，覆盖面积之和的 9 倍不超过包围框面积的 11 倍时才考虑提前写目标。没有查询历史采样数。多重采样、清屏、解析、深度、查询、有副作用的着色器、间接绘制、通道中间屏障或未知格式均保留既有判断。
* [生成器](scripts/hes_metal_tiles.py)先核对原始通道、布局、大小和读回描述符。提前选中 SYSMEM 后直接复用本通道内验证过的描述符，不再录制未使用的 GMEM 指令。显式栅栏、首次读取前的刷新和分块写回结束等待继续有效。参考 YLP `RenderPass::onlyLoads`，允许在确认载入内容可丢弃的线性目标上缩小写回范围。保留可见清屏。
* WK24 的 early_color、early_fetch 记录提前决策数。原有路径最后也可能选择直写，这两个计数不能直接当成节省的 GPU 工作量。discard_clip 记录缩小了写回范围的通道。对保留在 GMEM 的大尺寸 FP16 读回，large_fb_one、large_fb_tiled 和 large_fb_barrier 分别记录一次绘制、非线性布局、含读回屏障。三种分类可以重叠。
* [A840 指令回放](../private/boot-log.y1zeur27/cost.LPMshE)中半屏上下两次无重叠的颜色读回，线性、UBWC 和 TILE6_3 均从 2 块变为直写，WAIT_FOR_IDLE 从 8 条降至 5 条。同一范围重叠两次、显式屏障和额外写操作保持原有分块。可用 `python3.14 -B hes/scripts/test-baldur-gmem.py --pass-cost` 复现。
* [触控](package/HesTouchFilter.h)参考 Sheng 的逐轴速度滤波，按 HES 每像素 16 单位和实测间隔用整数计算。单指静止时相对已发布位置消抖，明确移动时放行。首触、抬起、ID 变化、重试、暗屏和多指分开处理。确认单指移动的最小间隔由 7.5 ms 改为 6.25 ms，重试和多指保留原间隔。松手后 MARK THP HOLD 依次给出按住时间（ms）、连续采样、稳定未移动采样和后续发布数，排除首触和抬手。无坐标、ID 或原始矩阵。[发布回放](tests/touch_publish.py)覆盖静止、慢拖、反向、7.25 ms 移动和 500 Hz 限速。
* 构建命令为 `bash hes/build-daily.sh --baldur-desktop --edge-input --pass-cost --ui-memlat --blank-pace --baldur-srgb --reuse-m6 --usb-fastboot --baldur-c4 --landscape`。

## EYTBix 实测

滑动卡顿的基线见[连续换帧](../private/boot-log.y1zeur27/hold/live.txt#L247)和[GPU 计时](../private/boot-log.y1zeur27/hold/live.txt#L254)。436092–440094 ms 有 254 次换帧，253 次直显，实际 63.47 帧/秒。最长间隔 30.43 ms，29 次 ≥20 ms，仅 16 次 ≤10 ms。每个显示间隔平均用在等待验证、取得画面、提交和确认的时间分别为 0.160、9.016、0.230 和 6.349 ms。260 个桌面任务平均排队 0.096 ms、执行 13.848 ms，其中 147 个在 902 MHz 请求获确认时平均执行 12.077 ms。按 254 次换帧折算，每次约对应 14.176 ms 的桌面 GPU 工作，和前四项并行，不能相加。[附近的 WK23](../private/boot-log.y1zeur27/hold/live.txt#L189)中 128 次提交有 1120–1127 个渲染面积至少 300 万像素的 FP16 读回分块通道。计数没有实际读写字节和具体应用名。

主机运行 `python3.14 -B hes/scripts/panel-cadence.py private/boot-log.y1zeur27/hold --pacing`。按相同的设备起止时间和换帧数匹配 FLOW 与 RUN。仅统计尾部完整的 FLOW，排除重叠和冲突。任务不全、计时不可信或缺 RUN 时保留换帧信息，GPU 成本显示 unknown。换帧间隔包含用户停顿，长按不动不能算滑动掉帧。缺 FLOW 时可用 `--frames` 单独看换帧覆盖。

用户反馈应用列表展开更顺，画面正常，仍有卡顿。随后长按时手指未动，列表或光标小幅来回抖动。

* [应用列表操作附近](../private/boot-log.y1zeur27/boot/live.txt#L1454)六段连续采样 121813–145939 ms 共 1588 帧，折合 65.82 帧/秒，含展开、关闭与短暂停顿。[两次](../private/boot-log.y1zeur27/boot/live.txt#L1612)[按下](../private/boot-log.y1zeur27/boot/live.txt#L1710)到下一次确认分别为 26.810、26.729 ms。36 段混合活动记录没有一段稳定达到 100 帧/秒。
* [316812–320818 ms](../private/boot-log.y1zeur27/boot/live.txt#L3794)共 263 帧，262 次直显，25 个间隔 ≥20 ms。263 个桌面任务平均排队、执行与回收分别为 0.023、9.129、0.011 ms。[另一段](../private/boot-log.y1zeur27/boot/live.txt#L4116)平均执行 11.223 ms。[更轻的任务](../private/boot-log.y1zeur27/hold/live.txt#L1858)平均执行仅 1.688 ms，仍只有 76.03 帧/秒。交互节奏和应用出帧也会影响统计。
* [启动采集](../private/boot-log.y1zeur27/boot/live.txt#L1487)中收到 46 组 WK23，大尺寸 FP16 读回分块至少 14341 次。unused_colors、empty_tiles、ordered_fetch_edges 全为零，不能将体感改善归因于 v23 的三个分支。USB 会丢失部分采样。
* [00:59:21.35](../private/boot-log.y1zeur27/hold/live.txt#L293)至 [00:59:29.81](../private/boot-log.y1zeur27/hold/live.txt#L412)的三个采样点均为单指，接触帧增加 1166，HID 非空报告增加 707，无抬起、错误或未确认。此前移动阈值为 3 个单位，任一方向抖动四分之一面板像素即触发上报。没有原始坐标，不能由这些计数推算实际位移幅度。

## v23 借鉴 YLP 的桌面渲染

2026-12-30 00:46（UTC+8）重新拉取，Baldur 仍为 R177p `1e6e12ea`，NativeMetal 为 `46e522a`。本轮参考用户提供的 YLP-W00-TurnipMetal-A840 `e5a5983` 源码包。包内 `overlay/docs/turnipmetal-display.md` 明确未测实机帧率。两台设备有相近的 A840 和 18 MiB GMEM。YLP 以 3200 × 2136 双 DSI、XR24、16 KiB 系统页为目标，HES 沿用 2304 × 1440 横屏、单 DSI、RGBA16F、4 KiB 页和现有驱动。保留默认透明效果、手动亮度、温控和触控修复。

* [移植入口](scripts/hes_metal_tiles.py)对暂存的 NativeMetal 生效，仅在 A840 WindowServer 满足条件的 GMEM 任务启用。参考 TurnipMetal 的 `driver/RenderPass.mm`、`Pipeline.mm` 和 `Draws.mm`。[颜色附件判定](gpu/HesTurnipPass.h)依据本次绑定的写掩码、混合和读回，去掉末尾无使用者的颜色缓冲。保留可见清屏、解析、双源及不确定布局。保留着色器输出序号。
* 参考 Mesa 0008，按每个分块与所有绘制裁剪框的交集跳过空块。要求既有裁剪结果有效，排除合并通道、硬件可见性流、查询、额外写操作等情况。
* 参考 Mesa 0006，只有连续读取同一颜色目标的线性 FP16 绘制才使用硬件重叠排序。Rust 命令规划器单独标记自动生成的重叠依赖。每块保留入口同步，显式屏障和 SYSMEM 刷新保持原样。混合通道走已有路径。
* [主机命令回放](../private/boot-log.1fjh8iul/turnip-test.log)中，未用第二个颜色目标的算例由 4 块降到 2 块，使用第二个目标时仍为 4 块。局部刷新跳过 2 块。双块连续读回用例的分块同步指令由 14 条降至 2 条，WAIT_FOR_IDLE 均为 8 条。回放只验证指令流。WK23 每 128 次桌面提交报告 unused_colors、empty_tiles、ordered_fetch_edges，最后一项统计满足条件的依赖，实际少发的指令可能更少。
* Mesa 0007 按临时纹理形状与绘制读写成本择路，依赖 Turnip 的带宽估算和历史样本。当前版未引入其自动调优器。需要结合 HES 任务分布判断收益。
* 构建命令为 `bash hes/build-daily.sh --baldur-desktop --edge-input --turnip-passes --ui-memlat --blank-pace --baldur-srgb --reuse-m6 --usb-fastboot --baldur-c4 --landscape`。可用 `python3.14 -B hes/scripts/test-baldur-gmem.py --turnip-passes` 复核命令流。

## BiCloz 实测

用户确认亮屏后能滑动，应用列表每次展开仍顿一下，随后滑动顺。[熄屏记录](../private/boot-log.1fjh8iul/boot/live.txt#L1051)与[后续恢复](../private/boot-log.1fjh8iul/boot/live.txt#L3208)可核对触控门控。保留这一版的恢复逻辑。

* [112455–116538 ms](../private/boot-log.1fjh8iul/boot/live.txt#L1298)有 299 次确认换帧，其中 291 次直显，约 73.23 帧/秒，28 个间隔 ≥20 ms，最长 119.357 ms。附近两次按下到显示验证前约 31 和 29 ms。日志没有应用名，不能把最长间隔精确对应到某次展开。
* [120193–124204 ms](../private/boot-log.1fjh8iul/boot/live.txt#L1409)确认 142 帧，188 个桌面任务平均排队 0.009 ms，执行 7.900 ms，回收 0.013 ms。107 个任务在 ≤422 MHz 档，81 个在 646 MHz 档。期间包含打开、关闭与手指停顿，不能当成持续滑动帧率。
* 37 组 WK22 中大尺寸 FP16 分块至少 11619 次，带颜色读回的至少 10496 次。计数有分段压缩和饱和。wide_direct 为零，只记录 9 次跨任务布局复用。优先减少片上合成时的分块与重复同步。

## UMgbyw 实测

用户反馈横屏显示正常，应用列表滑动更顺，但每次展开时都会顿一下。23:51（UTC+8）重新拉取后 Baldur 仍为 R177p `1e6e12ea`，NativeMetal 主线为 `46e522a`。

* [应用列表附近的两个窗口](../private/boot-log.4nnrnhsr/boot/live.txt#L1678)合计 796 次确认换帧，8.009 秒约 99.39 帧/秒。分段 92.11 和 106.67 帧/秒，桌面 GPU 任务平均耗时 3.634 和 3.436 ms。首段有 10 个间隔至少 20 ms，最长 150.514 ms。这个最长间隔无法单独定位到展开动作。
* [另一次操作](../private/boot-log.4nnrnhsr/open/live.txt#L608)有四次从按下到提交耗时 76.027、93.790、55.253 和 87.372 ms，提交后等待显示分别为 8.100、5.639、5.776 和 7.340 ms。日志不含应用名，也不能保证下一帧就是本次输入的响应。
* 用户确认 23:22:18–43 在滑动菜单栏。232083–244113 ms 的 599 次确认换帧折合 49.79 帧/秒。[其中 240104–244113 ms](../private/boot-log.4nnrnhsr/boot/live.txt#L2818) 共 236 帧，234 帧直显，35 个间隔至少 20 ms。到验证、验证后等待、准备与等待显示依次为 0.535、9.460、0.336 和 6.654 ms。同期 270 个桌面任务的 GPU 平均排队 0.588 ms、执行 13.856 ms、回收 0.011 ms。GPU 和显示可重叠。124 个任务在低档，146 个在 646 MHz 对应档。相邻 WK21 样本有 224 次大尺寸 FP16 分块，应用列表附近为 0。45 个 WK21 样本均未记录到布局复用。
* [亮屏失去触摸](../private/boot-log.4nnrnhsr/wake/live.txt#L271)时两次 TOUCHGATE=0，DBV 恢复为 0x113d。处理帧数由 185484 增至 216886，自电容有局部变化，SPI 和解码失败为零。quiet_evaluated 停在 174198，HID 发送次数停在 13346。可定位到校准后、识别前的过滤阶段。旧版没有记录原始矩阵，具体偏移量无法追溯。

## v22 唤醒触控与首帧

[旧镜像回放](../private/boot-log.4nnrnhsr/um-touch-comparison.log)在 0x1058c 与 0x10474 两种布局中都能在偏移前识别按下。向互电容矩阵整体加 1500 后，连送 34 帧，包含 8 帧按下，正常识别增量和上报次数均为 0。[BiCloz 同类回放](../private/boot-log.4nnrnhsr/BiCloz-linked22.log)在 24 帧空载后确认了按下和抬手。两份回放都执行各自 ARM64 内核中的驱动，输入为合成数据。

* [Goodix](package/HesGoodix.cpp) 继续校验熄屏数据包，冻结亮屏校准。亮屏后等待连续四张无接触矩阵。模拟整体偏移 +1500 时，旧的手掌阈值 1200 会持续触发，漂移重建阈值 2400 却未达到。新路径要求同一矩阵类型连续 16 次出现偏移、自电容安静且校正后无相邻接触点，才将行列中位偏移加回参考值。保留噪声带。[回归用例](tests/afe_pair.cpp)覆盖按住唤醒、丢包、真实手掌和单点噪声。
* [首帧调频](display/canoe_perf.inc)允许在独立按下后前 32 ms 提前检查温度。通过后只提高带宽，902 MHz 和 MEMLAT 仍需独立的负载证据。持续合成受限且进入散热限制时降低 CPU 频率下限。保留显示、存储和温度保护。
* [桌面合成](gpu/HesWidePass.inc)将符合布局、范围及反馈条件的少量大尺寸 FP16 绘制直接送到线性缓冲区，减少分块载入与写回。复杂通道保留 GMEM。WK22 额外区分大尺寸反馈、全部大尺寸分块和新路径命中。保留原生透明、分辨率、横屏和 C4。
* [首帧计时](display/HesFrameFlow.h)只记 25–1500 ms 内实际确认的下一帧。MARK DPU TAP 六个十六进制字段分别为按下时间（ms）、到验证、等待、准备、等待显示（四段均为 µs）和标志。位 0 表示验证早于输入，位 1 表示等过生产者。
* 构建命令为 `bash hes/build-daily.sh --baldur-desktop --edge-input --wide-passes --ui-memlat --blank-pace --baldur-srgb --reuse-m6 --usb-fastboot --baldur-c4 --landscape`。

## yMdxjF 实测

用户反馈画面正常，与 lM7m0i 差不多。记录中 WindowServer 始终为 PID 113，未见退出，换帧丢失计数为零。去重后有 46 个换帧窗口，合计 185.290 秒和 8817 帧，仅一段达到 100 帧/秒。显示器未丢失已编程帧仍可能出现明显卡顿。

* 应用列表滑动附近的独立计数在 134028–146039 ms 增加 900 帧，约 74.93 帧/秒。[内部两段](../private/boot-log.hSnKuMnG/boot/live.txt#L1606) 135523–143547 ms 合计 687 帧，85.62 帧/秒。分段 80.24 和 [91.00 帧/秒](../private/boot-log.hSnKuMnG/boot/live.txt#L1690)。655 帧直显，17 个间隔至少 20 ms，最长 100.757 ms。两段没有收到 RUN，不能推算 GPU 时间。每 128 个桌面任务至少 2296 次 GMEM 渲染，局部同步已命中。
* [260590–264623 ms](../private/boot-log.hSnKuMnG/boot/live.txt#L3211) 只换了 173 帧，其中直显 172 帧。[218 个桌面任务](../private/boot-log.hSnKuMnG/boot/live.txt#L3225) GPU 平均执行 11.228 ms，77 个在低档，141 个在 646 MHz 对应档。CPU 峰值记录覆盖更长区间，无法单独判定热降频。[MEMLAT 初始化](../private/boot-log.hSnKuMnG/boot/live.txt#L1761) 11 项有效，未读到实际内存频率。
* 用户确认约 22:58:45–22:58:50 一直在滑网页或其他应用。FE/FF 独立计数在 472136–477266 ms 增加 604 帧，117.74 帧/秒。[LOAD](../private/boot-log.hSnKuMnG/boot/live.txt#L6106) 在 473444–477451 ms 同步记录 468 帧，116.80 帧/秒。期间结束的两组 [WK20](../private/boot-log.hSnKuMnG/boot/live.txt#L6085) 每 128 次提交分别有 97 和 39 次 GMEM 渲染。各组的起止点不完全对齐。两套计数相互印证，不能相加，也不能代表持续性能。
* 临时 Data 上的 [mediaanalysisd](../private/boot-log.hSnKuMnG/boot/live.txt#L6115) 逻辑写量至少 640 MiB，UFS 读取至少 320 MiB。[之前的登录日志](../private/boot-log.F6djbWJi/boot/live.txt#L1169) 两个服务 bootout 均返回 150。本机 `launchctl error 150` 显示受系统完整性保护限制。当前仅有用户启动项配置，不能视为服务已停。保留系统完整性保护。

## NativeMetal v21 保留相邻任务的 GMEM 布局

* [渲染移植](scripts/hes_metal_tiles.py)用 NativeMetal 的 `emit_gmem_inter_pass_sync` 保留原有缓存写回、等待和失效。只在 A840 的单采样、单颜色桌面绘制间复用布局。通用屏障、着色器额外写入、硬件分箱、查询、显式同步、分段、回退和提交结尾均有完整恢复路径。WK21 的 `ccu_reuse` 只累计下一任务确实进入 GMEM 的次数。`HES_DISABLE_A840_PASS_CHAIN=1` 保留 v20 的逐次切换。
* [回放](../private/boot-log.hSnKuMnG/chain.log)中 24 个两块 FP16 任务拆成两段，切入 GMEM 的次数从 24 降到 2。两次相邻任务的全局等待指令由 14 降为 12，保留 8 个分块同步。另移植了 [NativeMetal 的 UBO 特化元数据和串行计算依赖修复](scripts/hes_metal_submit.py)。
* [显示线程](display/HesFlipTimer.inc)仅在前一帧仍受保护且有写入请求时，短暂让出工作循环，允许第三块缓冲区送显。每次回调重查硬件、映射和写入需求。8 次后恢复同步处理，取消和定时器失败时同样回退。保留实际输入超过 50 ms 的记录，并降低短按与重复统计的记录频率。
* 日用构建使用 `bash hes/build-daily.sh --baldur-desktop --edge-input --pass-chain --ui-memlat --blank-pace --baldur-srgb --reuse-m6 --usb-fastboot --baldur-c4 --landscape`。

## lM7m0i 实测

[Finder](../private/boot-log.F6djbWJi/boot/live.txt#L729) 在 75.534 秒执行。用户反馈画面正常、更顺。日志有缺口，24 个去重窗口合计 96.558 秒、5482 次锁存，最高 93.45 帧/秒。触摸附近的独立计数在 130899–136696 ms 增加 511 次，约 88.2 帧/秒。

* 129920–137942 ms 两个连续窗口合计 679 帧，84.64 帧/秒。[前一段 335 帧](../private/boot-log.F6djbWJi/boot/live.txt#L1471)有 326 帧直显，7 个间隔至少 20 ms，最长 33.454 ms。验证前、等待、准备、编程后等锁存平均为 1.305、2.282、0.423、7.975 ms。[358 个桌面 GPU 任务](../private/boot-log.F6djbWJi/boot/live.txt#L1478)平均执行 3.821 ms。后一段只收到 ASYNC，不能推断它的具体耗时。
* [276222–280229 ms](../private/boot-log.F6djbWJi/boot/live.txt#L3345) 有 256/258 帧直显，64.39 帧/秒。305 个桌面任务平均执行 10.006 ms。下一段 65.40 帧/秒，[297 个任务](../private/boot-log.F6djbWJi/boot/live.txt#L3403)平均 11.702 ms。这两段操作不明。GPU 执行和显示阶段重叠，不能叠加。
* FE/FF 在 432744–450032 ms 的连续四段约 40.75、53.26、34.25、33.30 帧/秒。每段附近均有大量触摸包，未收到对应 FLOW 和 RUN，具体操作与慢帧归因未知。FB 比换帧采样晚 22 个包。
* [MEMLAT](../private/boot-log.F6djbWJi/boot/live.txt#L1894) 见到 120 ms 配置和 seq=110 的自适应模式成功回复。早期记录不完整，不能据此断言提速时的内存频率。

## NativeMetal v20 分块同步

* A840 的 [GPU 事件](https://github.com/chaotic-cx/mesa-mirror/blob/main/src/freedreno/common/freedreno_gpu_event.h#L154-L158)和[分块依赖写法](https://github.com/chaotic-cx/mesa-mirror/blob/main/src/freedreno/vulkan/tu_cmd_buffer.cc#L427-L481)参照 Mesa Turnip。[HES 移植](scripts/hes_metal_tiles.py)限制在桌面单色附件、无深度、单采样的 GMEM 回读。用[两个标签夹一次局部同步](gpu/HesSliceFence.inc)，保留通用屏障、系统内存、跨任务完成、呈现与释放检查。可用 `HES_DISABLE_A840_SLICE_FENCE=1` 关闭。
* [命令回放](../private/boot-log.F6djbWJi/fence20.log)覆盖横竖屏、间接命令重放、含额外写入的任务和禁用选项。合成的两块 FP16 样本中，等待全局空闲的指令从 14 次降到 8 次。仅凭指令数不能预测实机收益。WK20 的 `slice_tiles` 记录实际发出的块开头同步，`slice_body_sites` 记录可重用绘制体里的同步位置，一段绘制体重复执行时不重复计数。每组覆盖 128 次桌面提交。降低重复提交和中断恢复提示的记录频率，保留原始计时、故障和调试采样。
* 沿用 v19 的构建参数，用 `--slice-fence` 替换 `--ui-passes`。本次 22:44 再次 fetch，Baldur 本地和远端均为 R177p。

## CcEvsE 实测

用相同的 `--pacing` 复核[连续两段](../private/boot-log.51GTAALp/boot/live.txt#L4327)。406491–414502 ms 共 927 次确认换帧，115.72 帧/秒，866 个间隔 ≤10 ms，1 个间隔 ≥20 ms。前段 463 次确认中有 462 次直显，464 个桌面 GPU 任务折合约 2.05 ms/帧，后段缺少完整计时。这组记录说明 120 Hz 显示通路能持续给出 100 帧/秒以上，场景与 EYTBix 重负载窗口不同，不能据此判断版本优劣。

[只刷 boot_a 并重启](../HANDOFF.md#ccevse-局部读写与负载调频)。[Dock、Finder](../private/boot-log.51GTAALp/boot/live.txt#L853) 分别在启动后 78.990 和 79.046 秒执行。用户反馈和上一版差不多，仍有掉帧。

* [面板记录](../private/boot-log.51GTAALp/boot/live.txt)中有 40 个可去重的换帧窗口，合计 10,772 次锁存，覆盖 161.337 秒。日志有缺口。前段触摸窗口分别为 54.01 和 50.05 帧/秒。402480–414502 ms 连续三段共 1,382 次换帧，平均 114.96 帧/秒，未见对应触摸，不能作为滑动达标证据。
* 用户确认 21:45:52–21:46:00 在滑应用列表或切换窗口。[第一段](../private/boot-log.51GTAALp/boot/live.txt#L3421) 102 次换帧，用时 4.011 秒，25.43 帧/秒。直显 45，A2D 拷贝 57，60 个间隔 ≥20 ms，35 个 ≥50 ms。每帧平均验证前 7.307 ms、等待 22.087 ms、准备 2.901 ms、锁存 7.027 ms。[同窗 GPU 计时](../private/boot-log.51GTAALp/boot/live.txt#L3429) 覆盖 120 个桌面任务，平均排队 0.007 ms、执行 19.644 ms、执行完成到 GMU 回报 0.012 ms。提交数和显示帧数不同，GPU 时间和等待重叠，不能相加。第二段 159 次换帧，39.62 帧/秒，直显 89、拷贝 70，等待平均 12.612 ms。
* 59 份 WORK 中 post_direct、tiles_narrowed 和 fb_SYSMEM 都为 0。个别计数到达 511 的上限。WORK 按 128 次桌面提交汇总，缺少和掉帧窗口严格对齐的记录。尚不能把停顿全部归因于渲染或温控。

## NativeMetal v19 与交互内存调频

* [WindowServer 分支](scripts/hes_metal_tiles.py)沿用 Baldur 的 A840 检查，增加 RGBA16F。对满足条件的单次绘制或不超过 384 KiB 的小目标 2–6 次绘制，允许直接读取并写回系统内存。保留大面积多次叠加、同步屏障、深度模板、描述符失败等回退条件。保持系统透明效果。WK19 分开统计普通和读取当前颜色的绘制，256 起按每组 8 项给出下界。命令回放通过只说明分支可达。
* [显示页检查](gpu/HesScanoutAudit.h)允许同一环上无关的桌面提交保留之前的直显候选。每次提交先按完整写入清单淘汰重叠页面，再查剩余缓冲区的所有物理页，最多两张 FP16 帧的页数。申请直显仍复验页表、导入别名、顺序、代际和 GPU 完成状态。
* [Baldur MEMLAT](display/baldur_memlat.py) 核对 .117 固件的 11 组监控与 41 对频率。保留原均衡 CPU 策略。连续触摸中保留不足 45 ms 的桌面任务计时，要求最近一对锁存、独立 XO0 负载和温度条件。由[独立线程](display/baldur_memlat.inc)通过 CPUCP 请求短时下限，最后一次满足条件后最长 120 ms。熄屏、失去连续性、过热或存储错误撤销请求。启动时核对全部 11 项读回，错误后停止提速。回放覆盖丢回复和回退。实机要观察 `MARK MEMLAT` 的 rc、valid、bad 和模式切换，频率请求不能当成实际频率。
* 构建使用 `bash hes/build-daily.sh --baldur-desktop --edge-input --ui-passes --ui-memlat --blank-pace --baldur-srgb --reuse-m6 --usb-fastboot --baldur-c4 --landscape`。启动后用 `panel-cadence.py <目录> --frames` 查看去重锁存，用 `--pipeline` 对照 FLOW、RUN、WK19。只比较相同操作的区间。

## S9cygq 桌面任务计时与调频

2026-12-29 20:42（UTC+8）[只刷 boot_a 并重启](../HANDOFF.md#s9cygq-桌面任务计时与调频)。[Finder](../private/boot-log.w56dVH7O/boot/live.txt#L686)在设备时间 74.074 秒执行。保留原生透明、模糊、手动缩放、横屏、C4、均衡 CPU 和 902 MHz 上限。

* [提交前](gpu/deferred.py)在桌面合成任务获准进入、队列已空、没有回收且没有错误时，可以领取一次调频线程刚刚未能送达的高档请求。请求在 5 ms 内有效，熄屏、错误和新决定均撤销。仍通过原有的提交锁与 HFI 接口处理，调频线程复核结果并恢复目标。回收回调和中断都不发送请求。
* [惯性滑动](display/canoe_perf.inc)在触摸后 260 至 780 ms 内需要最近两个锁存采样相距不超过 45 ms、合成压力未过期、无冷却限制、CPU 和 12 路 TSENS5 均低于 65°C。XO0 仍使用原来的负载门槛和 32 ms 保持。MOTION 的 tail_high 和 WS_vote_attempts 统计惯性阶段的高档采样与桌面提交时领取请求的次数，成功与否另看固件回执。
* [固件计时](gpu/HesGpuTimes.h)只观察 WindowServer 已匹配的 Gen8 F2H 133 消息。[解码](scripts/panel-cadence.py)用 `--pipeline` 的 RUN 行分别给出入环至开始、开始至结束、结束至固件回收的每任务平均值。只在独立时钟间隔吻合时换算微秒。按提交时的固件回执分档，数值格式为任务数 @ 平均执行时间。任务数、显示确认数和中断数分母不同，区间可能重叠。数据缺失或时钟不符时不得据此推算帧率。

### S9cygq 实测

用 `panel-cadence.py <记录目录> --frames` 从 FLOW、LOAD、ASYNC、RUN、YIELD、PRESSURE 的共同头部去重，即使只剩一条仍能读取已确认的换帧数。不同帧数或区间相交的样本全部排除。S9cygq 的 follow、active、motion 三次采集共保留 31 个窗口（含 5 个 FLOW 和 RUN 均未送达的窗口），125.007 秒，7932 帧，0 个窗口达到 100 帧/秒。只能用这些数据计算各完整窗口的帧率。细分耗时沿用 `--paired` 的相邻记录检查。XNU 的高优先队列最多容纳 256 条，观察到编号跳跃和 USB 按序送达同时发生。主机的可选 `watch190.py --d9 --drain-events` 在读到事件后缩短剩余批次的间隔，保留空闲退避，无法恢复已覆盖的记录。

用户在原生效果下反馈「更顺，仍有掉帧」。各段按面板确认的帧数和设备时钟计算，选取的窗口有滑动、打开应用和停顿，不能当成同一动画的跑分。FLOW 与 RUN 在 USB 中会分别丢失，只有时间和确认帧数都吻合的记录可配对。下表的等待指前帧确认和本帧校验二者中较晚者至开始取源，GPU 时间则按 WindowServer 任务统计。

| 开机秒区间 | 实际帧/秒 | 直接显示 | 连续 ≤10 ms 最长 | ≥20 ms | 等取源 ms | GPU 排队 / 执行 ms |
|---|---:|---:|---:|---:|---:|---:|
| [1659.451–1663.451](../private/boot-log.w56dVH7O/follow/live.txt#L7340) | 93.00 | — | — | — | — | 0.060 / 4.059 |
| [1752.563–1756.579](../private/boot-log.w56dVH7O/follow/live.txt#L8291) | 78.44 | 312/315 | 28 | 26 | 2.425 | 0.003 / 4.792 |
| [1964.420–1968.422](../private/boot-log.w56dVH7O/motion/live.txt#L894) | 60.22 | — | — | — | — | 0.902 / 8.407 |
| [1990.313–1994.327](../private/boot-log.w56dVH7O/motion/live.txt#L1066) | 42.85 | 171/172 | 12 | 82 | 12.941 | — |
| [2030.273–2034.281](../private/boot-log.w56dVH7O/motion/live.txt#L1536) | 87.33 | 271/350 | 47 | 22 | 2.405 | 0.034 / 6.586 |

* 93 帧/秒这段结束后约 0.59 秒出现[系统设置执行记录](../private/boot-log.w56dVH7O/follow/live.txt#L7355)。这四秒无法代表持续帧率。87.33 帧/秒的窗口中，最长有 47 个连续换帧间隔 ≤10 ms，仍有 22 个间隔 ≥20 ms。
* [follow](../private/boot-log.w56dVH7O/follow/live.txt)、[active](../private/boot-log.w56dVH7O/active/live.txt) 和 [motion](../private/boot-log.w56dVH7O/motion/live.txt) 的有效计时合计 4835 份有分档的桌面任务，提交时上次回执 ≤422、646、902 MHz 各 1683、1237、1915 份，执行均值约 7.11、5.44、3.96 ms。1964.420 秒起的一段分别为 14.41、7.78、5.10 ms。任务内容和并行负载不受控，回执也无法证明实际频率或相同工作的加速比。
* 后台 [coresymbolicationd](../private/boot-log.w56dVH7O/follow/live.txt#L1790) 的累计逻辑延迟写达到 4098 MiB。[临时卷采样](../private/boot-log.w56dVH7O/follow/live.txt#L991)从 6208.2 MiB 回落到 [4786.1 MiB](../private/boot-log.w56dVH7O/follow/live.txt#L2052)，无法把驻留内存全部归到某个进程。后续记录超过 40 分钟，WindowServer PID 112，采样中无退出或锁存丢失。第 2185 秒附近[熄屏](../private/boot-log.w56dVH7O/motion/live.txt#L3508)后 33.2°C 的快照不能当成亮屏温度。

## NativeMetal v18 局部读写与任务耗时

构建插件时使用 `hes/scripts/hes_metal.py --tile-bounds --os-root <26C5035r 系统文件目录>`，日用包将 `--queued-scanout` 换成 `--tile-bounds`，其余参数和 S9cygq 一致。旧的 v17 插件和入口保留。

* [分块读写](gpu/HesTileBounds.h)只缩小既有裁剪校验通过、线性单附件、单采样 LOAD/STORE 的读写范围。每块保留与裁剪有交集的全部 16×4 对齐区，读写使用同一矩形。不跳过任何绘制、同步、空块或旧的显示确认。清屏、MSAA、多视口、融合、UAV、额外深度或模板、VSC 以及 CP_BLIT 等情况保留原处理。
* [生成器](scripts/hes_metal_tiles.py)在允许 SYSMEM 的原检查内，为不读取帧缓冲的少量小绘制、单次线性丢弃输入的多块后处理选直接渲染。沿用尺寸与对齐检查。环境开关 `HES_DISABLE_A840_TILE_BOUNDS=1` 可在插件初始化前禁用两项优化。
* [实发命令回放](tests/tiles-a840.inc)在两种屏幕方向各放置两个相隔很远的裁剪矩形，生成 17 次绘制，按实际包中的 LOAD/STORE 范围计算，原 53,084,160 字节变为 371,712 字节。这里只计算该构造样本的矩形覆盖，不代表 DDR 实测带宽或桌面平均收益。原生全屏、裁剪不确定、清屏、边界条件和禁用路径单独覆盖。
* 每 128 次桌面提交通过[已有进度接口](gpu/tile_observer.inc)汇报命令生成统计。用 `panel-cadence.py <记录目录> --pipeline` 读 WORK，依次为实际生成的 GMEM/SYSMEM 段数、小目标与单绘制改道数、缩小的块数和理论减少的 MiB、读取帧缓冲的两类段数、首个色彩附件为 FP16 且 ≥300 万像素的两类段数。511+ 表示饱和。它与面板窗口有不同的分母。
* [GPU 计时](gpu/HesGpuTimes.h)在时钟校准后检查最近三项合成任务。两项达到 4.5 ms（902 MHz 回执时 3.25 ms）才发布信号。[调频线程](display/canoe_perf.inc)仍要求近期触摸、有效锁存、温控余量和独立 XO0 负载。连续滑动下允许使用 8 ms 以上窗口内超过 35% 的忙碌度补充判断，保留 32 ms 保持上限、780 ms 输入限制及原空闲档。没有修改透明度、动画、分辨率或亮度设置。

## D6NPt5 处理送显前的等待

沿用 zGM51g 的构建参数、手动缩放、横屏、均衡调频、C4、合成格式协商、外置 M6 和原温控。2026-12-29 20:06（UTC+8）[只刷 boot_a 并重启](../HANDOFF.md#d6npt5-滑动负载和-gpu-唤醒)。

* [显示端](display/fast_present.py)在直显尝试前读出已完成的 GPU 栅栏号。[登记唤醒](gpu/producer_wake.inc)时若发现进度已改变，立即通知显示队列复查。仍校验同一请求、写者、物理页和硬件锁存。通知和超时都不会单独完成换帧。
* [负载反馈](display/HesFrameFlow.h)覆盖前次显示确认时已通过校验，但取源前实际因 GPU 忙而重试的请求。额外要求取源至少延迟 4 ms，保留连续三帧及 GPU 等待条件。只有一个以上任务完成时才允许重叠的执行时间超过一帧。此路径最多在惯性滚动时延续 646 MHz 请求。902 MHz 仍受近期输入、忙时、CPU 和 TSENS5 门槛限制。
* [CPU 请求](ufs/canoe_perf.h)在连续换帧并有近期触摸时限制六核簇的加速请求，冷却期间也收紧 Prime 请求。保留启动、应用执行和 UFS 突发的独立加速。没有改频率表。
* [解码器](scripts/panel-cadence.py)的 `--pipeline` 输出 `le10ms` 和 `longest_le10ms_run`。分别表示一个 FLOW 窗口内不超过 10 ms 的确认间隔占比和最长连续次数。跨窗口重新计数，丢失后缀时报未知。整段是否达标仍用真实时间和总确认数计算。

### D6NPt5 实测

2026-12-29 20:06（UTC+8）启动。[Finder](../private/boot-log.5afx4alv/boot/live.txt#L686)约 74 秒执行，[横屏](../private/boot-log.5afx4alv/boot/live.txt#L985)回读 270°、2304×1440。[设置](../private/boot-log.5afx4alv/boot/live.txt#L1254)约 131.5 秒执行。用户反馈明显更顺，仍有掉帧。下面各行取独立的完整显示窗口，时间相对开机，遗漏窗口不插值。

| 起点（秒） | 实际帧/秒 | 直显/总数 | ≤10 ms | 最长连续 ≤10 ms | ≥20 ms |
|---|---:|---:|---:|---:|---:|
| [132.979](../private/boot-log.5afx4alv/boot/live.txt#L1304) | 60.98 | 217/244 | 107 | 11 | 34 |
| [154.529](../private/boot-log.5afx4alv/boot/live.txt#L1583) | 68.11 | 253/274 | 61 | 8 | 30 |
| [166.606](../private/boot-log.5afx4alv/boot/live.txt#L1856) | 73.25 | 246/293 | 83 | 16 | 30 |
| [174.678](../private/boot-log.5afx4alv/boot/live.txt#L2067) | 62.02 | 249/249 | 51 | 4 | 37 |
| [282.549 应用列表](../private/boot-log.5afx4alv/boot/live.txt#L2881) | 40.89 | 164/164 | 4 | 1 | 103 |
| [287.831 应用列表](../private/boot-log.5afx4alv/boot/live.txt#L2997) | 29.49 | 116/118 | 1 | 1 | 102 |

前四段 1060 次确认共 16.039 秒。最快一段从前次显示确认到校验、等取源、准备、再确认分别用 2.59、2.46、1.24、7.37 ms。应用列表慢段分别为 7.32、19.37、0.47、6.75 ms。后者有 144 次桌面异步提交和 1 次客户端异步提交。硬件通知从布置等待到收到中断平均 20.41 ms，中断至验证 0.32 ms。这些任务时长可重叠，不能和显示四段相加。两段应用列表里 280/282 帧直显，205 个间隔达到 20 ms。

应用列表附近 294.171 秒的十秒统计为 CPU 峰值 69.9°C，符合采样条件的 GPU/DDR 最高 54.8°C，283 次有效采样有 226 次申请高档，77 个任务在 902 MHz 档回执下完成。计数口径不同，回执不能证明实际频率。此前 204.408 至 226.076 秒的三个静置窗口两簇回到 384/768 MHz，CPU 采样 38.6 至 39.7°C。温度均为芯片读数。

用户临时开启“减少透明度”后表示似乎更顺。[前段](../private/boot-log.5afx4alv/boot/live.txt#L5807)两个相邻窗口约 49.58 和 50.50 帧/秒，[补录](../private/boot-log.5afx4alv/follow/live.txt#L375)约 44.32 和 47.23 帧/秒。系统偏好切换时刻、手势及热状态没有精确配对，不推断因果。**按用户要求保留原生透明、模糊、缩放及动画，不向镜像写入减少透明度偏好。**

## zGM51g 按 GPU 忙时提频

2026-12-29 19:44（UTC+8）通过[配对 USB](../private/boot-log.h71tzzvv/fastboot.log)进入 Fastboot，[仅写入 boot_a](../private/boot-log.h71tzzvv/flash.log)并[重启](../private/boot-log.h71tzzvv/reboot.log)。镜像与参数见[交接](../HANDOFF.md#zgm51g-滑动时的-gpu-调频)。保留横屏和 A2L6jG 的 C4、CPU 均衡调频、静置 OPP、桌面 120 Hz 时序及安全锁存。保持临时 Data 的相同种子，增加仅针对两个已禁用分析服务的[用户域卸载](scripts/hes-landscape.h)。

`--motion-gpu` 在[原调频线程](display/canoe_perf.inc)中使用 [Baldur 的 UI 档和忙时窗口](../UniXNU-baldur/package/BaldurA840/BaldurA840Core.c#L6229)。[XO0 计数](ufs/canoe_perf.h)每秒 1920 万，样本忙时占比至少 60% 或连续 16 ms 达到 45% 时请求最多 32 ms，可由新负载续期。要求已有 646 MHz 交互档、近期输入、连续锁存、三次完整 TSENS5 采样且 CPU、GPU 和 DDR 读数均低于 65°C。失去资格即撤销请求，固件确认仍需等待提交和退休锁空闲。按 [.117 原厂表](gpu/prepare.py)选择档位 14、带宽 9。[首次拒绝](gpu/ui_vote.inc)后禁用选项，只在已消费明确拒绝消息时回到原交互档。温控、所有权、熄屏和存储错误检查继续生效。

`panel-cadence.py 目录 --pipeline` 中 MOTION 的 high_samples 统计符合条件的采样，retired_902_BW9 统计最近固件回报该档位时完成的任务，eligible_TSENS5_max_C 只覆盖有资格的采样。FLOW 是相邻显示确认的分段时间。不要用任务数充当帧数，或将窗口中的 CPU、GPU 等待与 FLOW 相加。

### zGM51g 实测

用户反馈“更顺了，仍有掉帧”。[Finder 启动](../private/boot-log.h71tzzvv/boot/live.txt#L683)后，[系统设置](../private/boot-log.h71tzzvv/boot/live.txt#L1377)在开机 135.226 秒执行。下表选取完整 FLOW 窗口。操作和停顿不同，USB 有缺行，各行独立解读。校验、等取源、准备和等显示确认是相邻换帧间的四段均值，单位为毫秒。

| 设备时间（秒） | 实际帧/秒 | 直显/总数 | 已校验 | ≥20 ms | 等校验 | 等取源 | 准备 | 等确认 |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| [141.404–145.408](../private/boot-log.h71tzzvv/boot/live.txt#L1575) | 67.43 | 242/270 | 107 | 37 | 3.26 | 3.25 | 1.03 | 7.29 |
| [202.304–206.338](../private/boot-log.h71tzzvv/boot/live.txt#L2210) | 62.47 | 251/252 | 182 | 35 | 4.58 | 3.55 | 0.33 | 7.55 |
| [242.572–246.581](../private/boot-log.h71tzzvv/boot/live.txt#L2512) | 60.61 | 238/243 | 141 | 26 | 4.70 | 3.80 | 0.37 | 7.64 |
| [474.639–478.644](../private/boot-log.h71tzzvv/boot/live.txt#L4971) | 45.44 | 181/182 | 147 | 71 | 2.42 | 12.49 | 0.40 | 6.71 |
| [629.838–633.841](../private/boot-log.h71tzzvv/boot/live.txt#L6571) | 39.47 | 157/158 | 120 | 103 | 3.79 | 14.13 | 0.38 | 7.03 |

最后一段[两个接口计数](../private/boot-log.h71tzzvv/boot/live.txt#L6445)分别约 120.16 和 119.91 次/秒。189 次 WindowServer 提交，183 个匹配的 GPU 中断从登记到中断平均 17.263 ms，中断到验证 0.306 ms。这些值与 FLOW 重叠。[覆盖该段的 CPU 传感器峰值](../private/boot-log.h71tzzvv/boot/live.txt#L6625)为 58.7°C。帧间隔过长也出现在较低温度。较早窗口[峰值 75.3°C](../private/boot-log.h71tzzvv/boot/live.txt#L1664)。[固件接受过 902 MHz/BW9](../private/boot-log.h71tzzvv/boot/live.txt#L2018)，不能据此推断持续频率或高档收益。

[413.426–456.371 秒](../private/boot-log.h71tzzvv/boot/live.txt#L3867)六段相邻静置样本 CPU 384/768 MHz，芯片快照 39.0–40.1°C。[768.083–803.191 秒](../private/boot-log.h71tzzvv/boot/live.txt#L7059)五段相邻样本同档，35.9–39.3°C。屏幕状态未经用户确认。[C4 副核成功掩码 fe](../private/boot-log.h71tzzvv/boot/live.txt#L6866)，无报错。两次 [bootout 均返回 150](../private/boot-log.h71tzzvv/boot/live.txt#L1061)，本机 `launchctl error 150` 对应系统完整性保护拒绝。平板上 [mediaanalysisd](../private/boot-log.h71tzzvv/boot/live.txt#L5570) 仍累计读取至少 256 MiB，临时 RAM Data 逻辑写入至少 576 MiB。不能把服务标为已停，也不能由此认定它导致了全部长帧。

## A2L6jG 实机

2026-12-29 18:28（UTC+8）[写入 A2L6jG](../private/boot-log.1o2xulj3/flash.log) 后，用户确认横屏和触摸正常。[首次横屏](../private/boot-log.1o2xulj3/boot/live.txt#L1137)为 270°、2304×1440，底层保留 1440×2304 时序。四个完整配对窗口合计 601 帧、16.041 秒，平均 37.47 帧/秒，580 帧直显。另有 [200 帧窗口](../private/boot-log.1o2xulj3/boot/live.txt#L2251)只直显 35 帧，不能将四个窗口的比例外推到全程。

用户手动进入 Fastboot。19:19 普通重启后又回到 Fastboot，A 槽剩余 0 次。单独获准后[只重新激活当前 A 槽](../private/boot-log.1o2xulj3/idle/slot-resume.log)，回读 7 次，再启动原镜像。复测分 [idle](../private/boot-log.1o2xulj3/idle/live.txt) 和 [rest](../private/boot-log.1o2xulj3/rest/live.txt) 两段，USB 编号一致，采集中断处不拼接取差。

* 用户确认亮屏，感觉变凉。第 [483.681](../private/boot-log.1o2xulj3/rest/live.txt#L787)–[540.362](../private/boot-log.1o2xulj3/rest/live.txt#L1255) 秒连续八个静置窗口，UFS 命令共增加 111，各窗口末次 CPU 频率 384/768 MHz，末次芯片传感器快照 35.5–37.0°C。最后一段发生过 4 次调档。稍早 470.343–477.440 秒的静置快照为 45.1°C。[C4](../private/boot-log.1o2xulj3/rest/live.txt#L1649) 成功返回掩码 fe，错误 0。后台负载、滑动量和冷机起点有差异，无法从这两轮单独推算 C4 的降温幅度。
* [系统设置](../private/boot-log.1o2xulj3/rest/live.txt#L416)在 415.673 秒执行。该段六个完整 FLOW 合计 24.170 秒、1488 帧，平均 61.56 帧/秒，666 帧提前就绪，1351 帧直显，137 帧 A2D，214 次间隔至少 20 ms。包含停手间隔，窗口可能跨应用。只在同一采集段内用 `panel-cadence.py --pipeline` 统计，配对 GPU 数据另用 `--paired`。
* [用户域 disable](../private/boot-log.1o2xulj3/idle/live.txt#L1338) 两项都返回 0，但媒体分析 PID 729 随后仍达到 [128 MiB 读](../private/boot-log.1o2xulj3/rest/live.txt#L152)及 [320 MiB 临时卷逻辑延迟写](../private/boot-log.1o2xulj3/rest/live.txt#L1109)。因此新候选在已获准禁用后，分别向用户域已加载的两个服务发送一次 bootout，独立记录返回值。保留图库和系统服务。

| 开机秒数 | 实测帧/秒 | 前帧确认至校验 | 至开始取源 | 至编程 | 至确认 | ≥20 ms |
|---|---:|---:|---:|---:|---:|---:|
| [416.79–420.91](../private/boot-log.1o2xulj3/rest/live.txt#L699) | 63.67 | 5.60 ms | 2.23 ms | 0.41 ms | 7.46 ms | 30 |
| [422.95–426.96](../private/boot-log.1o2xulj3/rest/live.txt#L899) | 52.55 | 5.81 ms | 5.77 ms | 0.21 ms | 7.24 ms | 48 |
| [575.87–579.88](../private/boot-log.1o2xulj3/rest/live.txt#L1868) | 74.19 | 2.91 ms | 2.29 ms | 0.74 ms | 7.54 ms | 25 |
| [581.89–585.92](../private/boot-log.1o2xulj3/rest/live.txt#L1998) | 66.05 | 5.64 ms | 1.74 ms | 0.35 ms | 7.41 ms | 28 |
| [593.89–597.89](../private/boot-log.1o2xulj3/rest/live.txt#L2311) | 54.93 | 8.17 ms | 2.30 ms | 0.86 ms | 6.87 ms | 66 |
| [599.42–603.42](../private/boot-log.1o2xulj3/rest/live.txt#L2467) | 57.93 | 7.89 ms | 1.07 ms | 1.22 ms | 7.09 ms | 17 |

## AFyX4D 亮屏静置

2026-12-29 17:51（UTC+8）仅刷入 [AFyX4D](../private/boot-log.kNnx8WTn/flash.log) 的 boot_a，用户反馈机身仍热。沿用 ar50kV 参数并启用 `--idle-power`。[实机记录](../private/boot-log.kNnx8WTn/boot/live.txt#L1621)确认两簇 CPU 报告的档位能降到 384/768 MHz，操作时可恢复到 2899/3129 MHz。频率是固件回读，温度是芯片传感器，无法由此得到外壳温度或整机瓦数。

* [亮屏](../private/boot-log.kNnx8WTn/boot/live.txt#L3761)至[熄屏](../private/boot-log.kNnx8WTn/boot/live.txt#L7152)之间，开机第 459.374–494.676 秒的五个 USB 采样周期无触摸、无换帧、无客户 GPU 提交，CPU 保持低档，存储命令增加 2891，温度快照 47.5–49.0°C。583.876–627.336 秒的六个周期也保持低档，命令增加 2672，快照 46.7–47.1°C。[操作期间](../private/boot-log.kNnx8WTn/boot/live.txt#L4200)有一段峰值 80.3°C。`--idle` 的 CPU 和存储槽与换帧槽错开，快照有缓存，`MARK DVFS` 的 pk 则覆盖上一条记录后的采样峰值。不要将两者合成一条温度曲线。
* [媒体分析](../private/boot-log.kNnx8WTn/boot/live.txt#L2766)仍报告累计读 64 MiB，逻辑延迟写达到 256 MiB。修改登录前的用户策略还不足以证明服务已暂停。临时 Data 上的逻辑写入不能计作 UFS 写入量。
* [系统设置启动附近](../private/boot-log.kNnx8WTn/boot/live.txt#L2062)的三个换帧窗口分别为 51.12、27.73 和 36.96 帧/秒。[最快完整配对窗口](../private/boot-log.kNnx8WTn/boot/live.txt#L8365)在 4.06 秒内确认 313 帧，平均 77.09 帧/秒，165 帧直显，148 帧走 A2D。[另一段](../private/boot-log.kNnx8WTn/boot/live.txt#L10148)只有 17.19 帧/秒，平均在开始校验前就用了 40.075 ms。尚未达到连续滑动 100 帧/秒。

## 单核 C4 和横屏

`--baldur-c4` 包含 `--idle-power`。参考 [Baldur 的 SGI 1](../UniXNU-baldur/package/BaldurArmCpu/ArmCpu.cpp#L231) 和 [C4](../UniXNU-baldur/package/BaldurArmCpu/ArmCpu.cpp#L1298)，移除该配置的 SPI IPI 参数，保持设备中断路由和 UFS LPI。原厂 [live.dtb](../private/live.dtb) 的 /soc/psci 使用 smc，两簇 C4 均为状态 4，最小驻留分别 560 和 686 微秒。仅在两簇都已降档、七个副核都收到 SGI 1 后允许 [CPU 1–7 进入 C4](package/HesC4Arm.inc)。CPU 0 继续 WFI。固件拒绝后本次启动停用。实机看 `MARK C4` 的 sgi、mask、in、out 和 err。调用与成功返回不能推算驻留时长。

`--landscape` 保留 HD224 原生 1440×2304 时序、缩放范围和 EDID。参考 [UniXNU 主线](../reference/UniXNU-main/drivers/GopFramebuffer/NativeLegacyDisplay.cpp#L5994)，只向 WindowServer 声明硬件不代转和翻转。[临时 Aqua 登录任务](scripts/hes-landscape.h)请求 270°，按 USB 口在右侧放置。检查 `GPU PROBE HES` 的 seed、landscape、fallback、agents 和实际四角触摸。配对内屏沿用系统 HID 映射。独立核对合成后的直显占比、换帧与温度。

## ar50kV 静置与设置

用户反馈系统设置滑动仍卡，桌面无操作时发热。优先处理静置发热。驱动使用 `--queued-scanout` 和 HD224 实测时序，保留均衡调频。面板的 120 Hz 时序与每秒成功显示的新帧数要分开看。

* [166.413–170.427 秒](../private/boot-log.OzBRuTwa/boot/live.txt#L1863) 显示控制器确认了 126 帧，平均 31.39 帧/秒，86 次间隔至少 20 ms。四段均值为上帧确认到校验 18.15 ms、等取源 5.71 ms、准备 1.37 ms、提交到确认 6.64 ms。107 次直显，19 次 A2D。同期 194 次 WindowServer 提交，106 次客户端异步提交，380 次完成时的 GPU 档位回执均为 422 MHz。邻近两个 10 秒采样窗 CPU 传感器峰值均为 79.5°C。
* [285.271–289.488 秒](../private/boot-log.OzBRuTwa/boot/live.txt#L3443) 的 185 帧里有 180 次直显，5 次 A2D，实测 43.87 帧/秒。[历史写入核对](../private/boot-log.OzBRuTwa/boot/live.txt#L3342) 命中。两段操作不同。
* 开机约 231–279 秒，连续 9 个 USB 窗口约 48 秒，相邻采样的换帧、触摸、应用 GPU 提交增量均为零，UFS 命令增加 18,756。两组 [CPU 档位回读](../private/boot-log.OzBRuTwa/boot/live.txt#L2395) 为 1670.4 和 1747.2 MHz，读到的温度范围 64.8–66.8°C。读数来自最近一次调频采样，静置时会重复。不能推算机壳温度或各部件功耗。[媒体分析](../private/boot-log.OzBRuTwa/boot/live.txt#L3922) 在 RAM Data 上的累计逻辑写入跨过了 320 MiB。

保留 M6 原文件，`--idle-power` 只在首次用户登录前给临时 Data 补上原本限于系统域的两项分析策略。26C5035r 的 mediaanalysisd 和 photoanalysisd 位于 LaunchAgents。参考 [Baldur R171](../UniXNU-baldur/scripts/baldur-powerd.mm#L78)，仅抑制这两项后台分析。保留图库进程和图标、搜索服务。照片识别和媒体分析功能可能缺失。

参照 [Baldur 的亮屏低频策略](../UniXNU-baldur/package/BaldurPlatformIpc/BaldurScmiCpufreqProto.c#L465)，在[双计数器](display/HesIdleRefresh.h)确认降速后，通过[单一 CPUCP 写入线程](display/canoe_perf.inc)请求固件允许的低档。撤回时恢复本机原档或直接进入交互档。温控、地址和通道权限、固件干预及错误处理仍优先。只有两组均已读回低档时，才合并 80 ms 内由存储单独触发的检查，不合并读请求本身。触摸和显示变化仍直接唤醒。

## j8pyXq 合成和直显

v17 [桌面合成](../private/boot-log.JAbGcnNY/boot/live.txt#L431)和[保留表面](../private/boot-log.JAbGcnNY/boot/live.txt#L839)两条路径均已命中。面板测得 120 Hz，`--m5-pace` 仍将桌面时序设为 60 Hz。刷新通知只在有订阅时发送。两个采集段之间有缺口，以下只统计 [continued](../private/boot-log.JAbGcnNY/continued/live.txt) 段内的完整窗口。

39 个有触摸的窗口共 117.159 秒、3977 次换帧，均值 33.95 帧/秒，含抬手和间歇。23 个完整 FLOW 窗口共 3264 帧、35.01 帧/秒，2907 帧直显、357 帧 A2D，730 帧在上一帧确认前已通过校验。592 个间隔超过 33.3 ms。两套采样覆盖时间不同，不能相加。耗时以显示控制器连续两次确认之间的区间划分，GPU 及 WindowServer 线程耗时与其重叠。

| 窗口 | 帧/秒 | 上次确认到校验 | 校验到取源 | 准备到提交 | 提交到确认 |
|---|---:|---:|---:|---:|---:|
| 23 段加权均值 | 35.01 | 13.97 ms | 6.94 ms | 0.83 ms | 6.82 ms |
| [1028.516–1032.800 秒](../private/boot-log.JAbGcnNY/continued/live.txt#L4726) | 45.28 | 9.30 ms | 5.48 ms | 0.50 ms | 6.80 ms |
| [1375.732–1379.736 秒](../private/boot-log.JAbGcnNY/continued/live.txt#L8756) | 40.21 | 10.45 ms | 6.72 ms | 0.98 ms | 6.72 ms |

下一项用 `--queued-scanout` 取消 `--m5-pace`。桌面时序、EDID、通知间隔取自 HD224 实测值，保留 60 Hz 回退。显存写入历史只接受同队列、同一代、清单完整且后续写页与待显示页不相交的任务。取得租约时仍逐页核对。检查 `DPU TAIL queued`、FLOW、LOAD 和 ASYNC，比较同场景换帧与长帧数。

## fNF0vH 换帧

实机 [v16](../private/boot-log.LdrRexiF/boot/live.txt#L939) 触发了无冲突尾任务的直显保护。[桌面提交](../private/boot-log.LdrRexiF/boot/live.txt#L1555)命中过一次后台队列里程碑。日志中未看到 `DPU DRAWABLE`，无法确认应用提前通知的次数。用户观察到画面正常且变顺。15 个有触摸的约 3 秒窗口合计 45.064 秒，换帧 1364 次，平均 30.27 帧/秒。触摸窗口含松手停顿。下表是独立的显示窗口，两组采样不能相加。

| 开机后时间 | 实际帧/秒 | 直显 / 总帧 | 超过 33.3 ms | 上帧确认到校验 | 准备 | 提交到确认 |
|---|---:|---:|---:|---:|---:|---:|
| [201–205 秒](../private/boot-log.LdrRexiF/boot/live.txt#L2284) | 36.35 | 143 / 146 | 22 | 20.68 ms | 0.28 ms | 6.52 ms |
| [402–407 秒](../private/boot-log.LdrRexiF/boot/live.txt#L4743) | 44.08 | 177 / 177 | 14 | 15.80 ms | 0.13 ms | 6.75 ms |
| [489–493 秒](../private/boot-log.LdrRexiF/boot/live.txt#L5670) | 21.44 | 87 / 87 | 43 | 39.81 ms | 0.20 ms | 6.60 ms |

9 个完整 FLOW 窗口共 1152 帧，1143 帧直显，9 帧同格式 A2D 复制，全部为 RGBA16F。仅 8 次在上帧确认时下帧已通过校验。长间隔主要发生在收到下一次有效请求前，其中包含应用工作、WindowServer 合成、等待和用户停顿。各线程的等候时间可能重叠。

v17 将 [NativeMetal 主线](../reference/NativeMetal-main/objc/NativeAdrenoMetalV2/NativeAdrenoMetalV2.mm#L15105)的桌面合成判断接入[插件生成器](scripts/hes_metal_present.py)。通过硬件更新边界检查或已被合成器持有的线性表面不再触发截屏专用等待。保留一次性 IPC 截屏、replayd、阴影表面和真实完成围栏的原有处理。桌面提交仍在 finish 处排空。用 [GMU 通知](gpu/producer_wake.inc)唤醒同一显示工作循环，用序号、队首和写页验证决定能否送显。最多四次通知重查，6.2 ms 定时器及垂直刷新兜底。取消、超时和停止时注销通知。用 `--pipeline` 查看 WS_FENCE、PRODUCER_WAKE 和 FLOW，前两者仅用于确认分支被执行。

## Qu3fgp 与应用呈现

两项 sRGB 属性来自 [Baldur 的产品节点](../UniXNU-baldur/board.toml#L294)。本次 [WindowServer 直接导入全屏 BGRA8 纹理](../private/boot-log.ssjvPylR/boot/live.txt#L679)，后续 [DPU 第 2048 次换帧使用 FP16](../private/boot-log.ssjvPylR/boot/live.txt#L2661)。两条记录分别代表纹理创建和屏幕锁存，无法据此断定同一张画面发生了转换。

| 设备时间（秒） | 换帧/秒 | 直显 | A2D | 提前就绪 | ≥50 ms | 等下一次校验 | 准备 | 等确认 |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| [144.595–148.616](../private/boot-log.ssjvPylR/boot/live.txt#L1540) | 28.10 | 54 | 59 | 2 | 15 | 24.05 ms | 3.37 ms | 6.94 ms |
| [191.327–195.328](../private/boot-log.ssjvPylR/boot/live.txt#L1968) | 18.50 | 66 | 8 | 0 | 27 | 46.11 ms | 0.92 ms | 6.95 ms |
| [214.826–219.126](../private/boot-log.ssjvPylR/boot/live.txt#L2208) | 35.58 | 153 | 0 | 0 | 11 | 21.25 ms | 0.22 ms | 6.61 ms |
| [231.249–235.270](../private/boot-log.ssjvPylR/boot/live.txt#L2502) | 26.61 | 105 | 2 | 0 | 17 | 30.40 ms | 0.35 ms | 6.81 ms |
| [235.270–239.284](../private/boot-log.ssjvPylR/boot/live.txt#L2600) | 38.61 | 155 | 0 | 0 | 8 | 19.01 ms | 0.17 ms | 6.69 ms |

首段紧随多个 [Wallpaper 扩展启动](../private/boot-log.ssjvPylR/boot/live.txt#L1458)。后四段在 [Safari 启动](../private/boot-log.ssjvPylR/boot/live.txt#L1799)之后。各窗口操作可能不同，也可能包含静止，换帧指标不可直接视为持续滚动的 FPS。上一版 GZYgJA 在 [550.024](../private/boot-log.QWS792Aq/boot/live.txt#L5724) 到 [566.389 秒](../private/boot-log.QWS792Aq/boot/live.txt#L6116)的四次 CAD 增量分别是 173、131、113、86 帧，对应 PASS 确认数相同，均无转存。换帧从 43.1 降到 20.5 次/秒。单独消除拷贝不足以稳定 60。

[Baldur 的天气试验](../UniXNU-baldur/records/2026-12-26-r167.md#L43)同时改变呈现时机和内存下限，无法分离二者的收益。HES 的 [v16 生成器](scripts/hes_metal_present.py)针对单上下文 A840，沿用 NativeMetal 的应用呈现 FIFO、三个在途令牌上限及冲突回退。要求只读状态页确认精确栅栏还在队列中，禁止跨环、预占、异常、捕获、阴影同步、分段、事件等待或定时呈现。屏幕仍以锁存为准，绝不提前回收资源。用 `--pipeline` 查看 CLIENT_PRESENT，计数为该进程曾通过此分支的下限。用 `--paired` 查看实际换帧、新增的 BGRA8 和 RGBA16F 锁存计数。

v16 的直显保护仍要求完整的逐页匹配。若全局索引检测到局部别名，只有经 [作业独立检查](gpu/HesImportScope.h) 且物理写页与桌面目标无交集的应用任务才可以延续原始写入记录。[检查](gpu/HesScanoutGuard.h) 限同代、同环、连续、最多八份尾部提交。最终不确定计数必须与通过审计的尾部完全相符，原始写入必须已完成。全局记录保留不确定标记。首次实际命中记录 `MARK DPU TAIL audit`。

## GZYgJA 实测

GZYgJA 的 [WindowServer 全屏纹理](../private/boot-log.QWS792Aq/boot/live.txt#L485) 仍为 RGhA、RGBA16Float。主屏以原格式直显，无法获得安全租约时由 [A2D](display/fast_present.py) 保持格式拷贝到独立槽。[启动时的 A2D](../private/boot-log.QWS792Aq/boot/live.txt#L1418) 已确认累计 256 帧。直显失败重试也会计入 MISS，不能用 MISS 推算拷贝次数。上版 zS8kJL 在设置启动后的 [549.976](../private/boot-log.174DeKPQ/steady/live.txt#L257) 到 [570.150 秒](../private/boot-log.174DeKPQ/steady/live.txt#L694)内，尝试、取得租约、确认直显都增加 548，未增加任何拒绝或转存。该窗口仍有长间隔。

GZYgJA 在 [194.539 秒启动系统设置](../private/boot-log.QWS792Aq/boot/live.txt#L2191)。[204.751–208.798 秒](../private/boot-log.QWS792Aq/boot/live.txt#L2490)有触摸和抬手。84 次换帧，平均 20.76 次/秒，84 次间隔达到 20 ms，24 次达到 50 ms。上一帧确认时提前就绪 0 次。平均等下一次校验 40.496 ms，排队 0.086 ms，准备 0.994 ms，等确认 6.600 ms。71 对相邻帧均为直显。WS 等待按帧均摊 20.131 ms，和上面的区间重叠。

固件已接受 [646 MHz 对应的 BW7](../private/boot-log.QWS792Aq/boot/live.txt#L846) 和 [422 MHz 对应的 BW5](../private/boot-log.QWS792Aq/boot/live.txt#L860)。设置采样期间 205 个完成任务的请求档位都是 422 MHz。期间的 [CPU 温控窗口峰值](../private/boot-log.QWS792Aq/boot/live.txt#L2440) 为 80.3°C。不能由此推断外壳温度或整段处于热保护。[背光关闭](../private/boot-log.QWS792Aq/boot/live.txt#L2600)之后，[245.953 秒](../private/boot-log.QWS792Aq/boot/live.txt#L2977)到 [425.971 秒](../private/boot-log.QWS792Aq/boot/live.txt#L4542)间共换帧三次，INTF1 两个计数器均约 60 次/秒。

下一步的 `--baldur-srgb` 取自 [Baldur 的产品节点](../UniXNU-baldur/board.toml#L294)。只把两个色彩属性一起切到 sRGB，不使用 wBHebw 的强制格式补丁。以 `TEX`、`DPU METAL8` 或 `DPU RGBA16` 判断实际选色。新版 FLOW 的可选后缀 d 为同窗已确认的直显数，`panel-cadence.py --paired` 同时显示直显与同格式 A2D，旧包或路径不完整时留空。

## zS8kJL 的设置卡顿与熄屏

已进入[桌面](../private/boot-log.174DeKPQ/boot/live.txt#L693)。用户反馈「差不多，仍然卡」。[6900](../private/boot-log.174DeKPQ/boot/live.txt#L3082)证明 WindowServer 至少一次把提交移到工作线程。日志存在丢行，不能据此估算命中率。[系统设置](../private/boot-log.174DeKPQ/steady/live.txt#L253)在设备时间 536.700 秒执行。下表按设备时钟配对 FLOW、LOAD、ASYNC。窗口有触摸也有抬手，未覆盖一段连续匀速滚动。

| 设备时间（秒） | 实际换帧/秒 | 前帧确认时已校验 | ≥20 ms | ≥50 ms | 等下一帧校验 | 排队 | 准备 | 等显示确认 | WS 等 GPU，按帧均摊 |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| [544.759–548.775](../private/boot-log.174DeKPQ/steady/live.txt#L236) | 24.65 | 1/99 | 94 | 7 | 33.37 ms | 0.079 ms | 0.505 ms | 6.61 ms | 14.34 ms |
| [548.775–552.868](../private/boot-log.174DeKPQ/steady/live.txt#L321) | 28.59 | 0/117 | 102 | 6 | 27.99 ms | 0.012 ms | 0.139 ms | 6.84 ms | 13.21 ms |
| [552.868–556.875](../private/boot-log.174DeKPQ/steady/live.txt#L449) | 36.19 | 0/145 | 54 | 20 | 20.64 ms | 0.010 ms | 0.107 ms | 6.88 ms | 9.39 ms |

第二段的 178 份异步任务含 177 份桌面合成、1 份应用提交。提交到中断平均 8.54 ms，中断到确认 0.17 ms。WS 等待与四段显示时间重叠。等待可以发生在完成线程，无法直接算成主线程的阻塞时间。[Wi-Fi 扫描](../private/boot-log.174DeKPQ/steady/live.txt#L826)和[接口响应](../private/boot-log.174DeKPQ/steady/live.txt#L584)已经出现，仍缺设置列表的目视确认。

[背光归零](../private/boot-log.174DeKPQ/steady/live.txt#L3793)后，设备时间 [921.922](../private/boot-log.174DeKPQ/steady/live.txt#L4388) 至 [946.269 秒](../private/boot-log.174DeKPQ/steady/live.txt#L4784)间继续换帧 251 次，INTF1 计数增加 2923，约 120 次/秒。[同段窗口](../private/boot-log.174DeKPQ/steady/live.txt#L4638)记录到 102 份 WS 提交、0 份普通应用提交，片上传感器峰值 56.0°C。温度数据没有区分各部件的耗电，也没有测量外壳或电池。

新选项 `--frame-bandwidth` 在连续换帧和最近输入同时存在时使用 .117 固件里 422/646 MHz 各自的内存带宽上限。连续三帧检测到 GPU 完成和合成等待后，允许惯性滚动沿用最高 646 MHz。每次反馈 96 ms 内有效，最后一次输入后 780 ms 到期。CPU 和 TSENS5 的 GPU、DDR 都有温度门限。用 `MARK DPU PRESSURE`、`MARK GMU DDR` 与实际换帧交叉检查。`--blank-pace` 仅在背光归零成功后限制后台换帧，保留真实确认和电源键唤醒。

## OKOYm2 实机与 v15 改动

OKOYm2 用户反馈「差不多，仍然卡」。[60 Hz 合成、120 Hz 面板](../private/boot-log.LeWq2tb2/boot/live.txt#L94)已生效。[累计 7168 次应用提交](../private/boot-log.LeWq2tb2/boot/live.txt#L2190)中 5858 次异步，5065 次存在全局重叠，其中 3786 次通过逐任务检查。[队列深度](../private/boot-log.LeWq2tb2/boot/live.txt#L1563)曾达到应用 3 份、桌面 2 份。

| 设备时间（秒） | DPU 换帧/秒 | 前帧确认时已校验 | ≥20 ms | ≥50 ms | 最长间隔 |
| --- | ---: | ---: | ---: | ---: | ---: |
| [129.996–134.255](../private/boot-log.LeWq2tb2/boot/live.txt#L1373) | 23.48 | 3/100 | 78 | 19 | 438.1 ms |
| [138.126–142.142](../private/boot-log.LeWq2tb2/boot/live.txt#L1551) | 25.40 | 1/102 | 84 | 26 | 208.1 ms |

两段都早于[系统设置进程启动](../private/boot-log.LeWq2tb2/boot/live.txt#L1259)的 147.712 秒。首段前次确认到校验平均 34.55 ms，排队 0.032 ms，准备 1.21 ms，编程到确认 6.80 ms。期间 GPU 的 866 份任务全部按完成时的 422 MHz 请求档位计。应用异步放开后，仍需缩短桌面生成下一帧的等待。设备时间 157.279 秒的[片上传感器窗口峰值](../private/boot-log.LeWq2tb2/boot/live.txt#L1842)为 79.1°C。续采有缺口，后段[已经熄屏](../private/boot-log.LeWq2tb2/dwell/live.txt#L620)。

- [v15 提交适配](scripts/hes_metal_submit.py)只允许 WindowServer 主线程在硬件更新区间把普通合成命令交给提交线程。显示更新结束前等待提交线程完成。显式事件、直接呈现、分段、回调和影子拷贝仍走原路径。用 `MARK WS METAL` 的 `6900/6906/6909/690b` 判断是否实际进入，计数对应 1、64、512、2048。
- [入队规则](gpu/HesAdmission.h)优先显示，连续两次显示后轮到等待中的前台应用，后台和工具任务最多让行四次。[CPU 提示](display/canoe_perf.inc)忽略它们的轻载加速，并参考 Baldur R177i，在空闲后同一帧的第二次孤立提交仅加速 32 ms。下一次连续提交、跨帧或已有交互仍按原策略。
- Sheng 的 Ath12kWifi `247804b` 提供扫描是否成功及缓存变化的回调。[HES 适配](daily/HesWifiScan.inc)对真实扫描完成发送事件 10，成功且缓存更新时补发事件 15，保留断开、取消及熄屏保护。外置固件继续使用 M6，实际热点列表仍需在平板验证。

## pYpvlI 实机与三份队列

2026-12-29 13:31（UTC+8）刷入，第一次启动用户确认能进桌面。14:19 [普通重启](../private/boot-log.1g8VmRa7/resume-start.log)，未再写分区。[面板实测 120 Hz](../private/boot-log.1g8VmRa7/resume/live.txt#L97)，[异步完成已启动](../private/boot-log.1g8VmRa7/resume/live.txt#L227)，[Finder](../private/boot-log.1g8VmRa7/desktop/live.txt#L244) 在设备时间 75.8 秒启动。用户反馈更顺，仍掉帧。

| 设备时间（秒） | DPU 换帧/秒 | 前帧确认时已校验 | ≥20 ms | ≥50 ms | 最长间隔 |
| --- | ---: | ---: | ---: | ---: | ---: |
| [167.440–171.456](../private/boot-log.1g8VmRa7/desktop/live.txt#L1355) | 68.48 | 152/275 | 45 | 5 | 200.0 ms |
| [171.456–175.461](../private/boot-log.1g8VmRa7/desktop/live.txt#L1414) | 30.21 | 0/121 | 96 | 10 | 80.1 ms |
| [178.788–182.809](../private/boot-log.1g8VmRa7/desktop/live.txt#L1573) | 23.13 | 0/93 | 80 | 12 | 408.3 ms |
| [182.809–186.815](../private/boot-log.1g8VmRa7/desktop/live.txt#L1663) | 32.95 | 0/132 | 105 | 7 | 256.3 ms |
| [529.278–533.279 亮度变化附近](../private/boot-log.1g8VmRa7/desktop/live.txt#L5061) | 50.49 | 4/202 | 33 | 8 | 435.2 ms |

[系统设置](../private/boot-log.1g8VmRa7/desktop/live.txt#L1368)于 167.540 秒启动。第二行窗口内，前一次换帧确认到下一次校验平均 24.59 ms，排队 0.021 ms，准备 1.64 ms，编程到确认 6.845 ms。147 份 WindowServer 提交均异步，应用异步计数为零。按 GPU 完成时的档位，310 份在 422 MHz，53 份在 646 MHz。GPU 通知和完成线程计时可与其他工作重叠。没有证据能把 24.59 ms 全部归给主线程。附近 [175.788 秒采样](../private/boot-log.1g8VmRa7/desktop/live.txt#L1424)中 WindowServer 在 P 核提交 288/291，CPU 簇峰值 75.7°C。早前 [145.785 秒](../private/boot-log.1g8VmRa7/desktop/live.txt#L1054) 达 80.3°C。后期已熄屏，不能将其温度作为亮屏静置对照。

[第一次收到深度 3](../private/boot-log.1g8VmRa7/desktop/live.txt#L2847) 来自普通应用。[较晚的累计计数](../private/boot-log.1g8VmRa7/desktop/live.txt#L5118)显示应用进入深度 2 和 3 各 19 次、1 次，WindowServer 各 1 次、0 次。[2560 次合成提交中仅 38 次到达时有前序在途](../private/boot-log.1g8VmRa7/desktop/live.txt#L5128)。增加队列上限的收益受制于实际提交时间。GPU 作业和呈现图片分别计数。USB 记录会延后或丢失，PIPE 计数无法归属到某个滑动窗口。

连续 USB 采样在 181.5–188.7 秒仍有触摸，换帧 25.5 次/秒，物理读取约 6.3 MiB。启动后 [mediaanalysisd](../private/boot-log.1g8VmRa7/desktop/live.txt#L2102)、[Siri_AI](../private/boot-log.1g8VmRa7/desktop/live.txt#L2266)、[corespotlightd](../private/boot-log.1g8VmRa7/desktop/live.txt#L2774) 均达到逻辑读取记录门槛。读盘减少后仍掉帧。

## 60 Hz 合成试验

`--m5-pace` 只在 EDGE 和 Baldur 日用包启用。按[本机呈现记录](#cylhbs-实机与-m5-呈现流程)把 EDID、IOMFB 时序、刷新属性和通知周期统一为 60 Hz。保留实测的面板、传输切换、直显条件和独立的 DPU 确认。帧率必须从换帧记录读取。去掉此参数即可恢复以面板频率合成。

[提交检查](gpu/HesImportScope.h)在全局存在局部重叠时，按解析后的清单检查逐页索引。只在提交锁内使用，最多两张整屏 RGhA 的页数，超限、索引退化、混合页、跨进程不同范围与不明确清单都保留原有等待。无导入的应用 VM 必须提交有效且为空的清单，才可异步完成单份任务。未放宽共享写入检查和直显保护。`panel-cadence.py --pipeline` 的 CLIENT 统计为应用提交累计值，local_clear、private_only 是新增的两类准入，deferred 表示实际进入异步路径。

## Cylhbs 实机与 M5 呈现流程

2026-12-29 12:46（UTC+8）只写入 boot_a。用户反馈更顺，仍掉帧。[桌面启动](../private/boot-log.scNqMiNr/boot/live.txt#L839)约 80 秒。[尾段](../private/boot-log.scNqMiNr/late/live.txt#L7329)到设备时间约 1448 秒。已收到的三段日志没有 APPFAULT、PANIC 或 GPU HANG，段间有采样空档。静置时有完整样本的 CPU 簇峰值约 49–50°C，和表面温度口径不同。

| 设备时间（秒） | DPU 换帧/秒 | 前帧确认时已校验 | ≥50 ms | 确认到校验 | 排队 | 准备 | 等待显示确认 |
|---|---:|---:|---:|---:|---:|---:|---:|
| [167.678–171.681](../private/boot-log.scNqMiNr/boot/live.txt#L1701) | 56.71 | 7/227 | 2 | 9.10 ms | 0.015 ms | 1.50 ms | 7.02 ms |
| [236.554–240.572](../private/boot-log.scNqMiNr/boot/live.txt#L2476) | 27.63 | 0/111 | 9 | 27.68 ms | 0.021 ms | 1.39 ms | 7.09 ms |
| [241.379–245.388](../private/boot-log.scNqMiNr/boot/live.txt#L2554) | 25.69 | 0/103 | 9 | 30.56 ms | 0.019 ms | 1.40 ms | 6.95 ms |
| [245.388–249.393](../private/boot-log.scNqMiNr/boot/live.txt#L2602) | 28.71 | 7/115 | 9 | 26.65 ms | 0.022 ms | 1.28 ms | 6.88 ms |
| [372.604–376.608](../private/boot-log.scNqMiNr/boot/live.txt#L3915) | 49.95 | 2/200 | 1 | 12.86 ms | 0.088 ms | 0.21 ms | 6.87 ms |

[系统设置启动](../private/boot-log.scNqMiNr/boot/live.txt#L2346)后最早的完整窗口里，190 份 WindowServer 提交对应 111 次换帧。按换帧数均摊，WindowServer 等待 16.48 ms，和上表各阶段会重叠。355 次完成观察到的 GPU 档位为 422 MHz。这个窗口附近峰值 78.4°C，调频遵循 74°C 温控区间。校验之前还包含应用绘制、调度和系统合成，不能把整段归给 GPU。没有新增 InFlight 拒绝时仍有 NoWriter 回退。滑动期[10 秒采样](../private/boot-log.scNqMiNr/boot/live.txt#L2471)内 WindowServer 提交位置为 E 3 次、P 286 次，另一次[全部 382 次在 P](../private/boot-log.scNqMiNr/boot/live.txt#L4205)，仍有长间隔。

### M5 实测与三份在途

[本机计时程序](scripts/mac-present.mm)用 CAMetalDisplayLink 驱动一个小窗口。每次清空并存储一张 1440×2304 RGBA16Float 私有纹理，同时呈现一个 56×28 的可见目标。用 Metal 完成回调确定资源可复用，用 drawable.presentedTime 统计呈现。[默认和低延迟请求](../private/boot-log.scNqMiNr/mac-latency.txt)各提交并呈现 192 帧。每组舍去前 12 帧，实际间隔中位数和 P95 都为 16.667 ms，180/180 在前帧显示前提交。已提交未显示的峰值为 3，GPU 未完成峰值为 1。提交到显示的中位时间约 49.7 ms，和每帧间隔是两个指标。这只代表本机轻负载 Metal 程序，无法推断 WindowServer 的私有队列深度、触摸总延迟或平板能达到的帧率。

按 [Apple 三缓冲](https://developer.apple.com/library/archive/documentation/3DDrawing/Conceptual/MTLBestPracticesGuide/TripleBuffering.html)和[命令缓冲提交](https://developer.apple.com/library/archive/documentation/3DDrawing/Conceptual/MTLBestPracticesGuide/CommandBuffers.html)分开 CPU 准备、GPU 执行和显示确认。参考 [Baldur 队列准入](../UniXNU-baldur/package/BaldurA840/BaldurA840Core.c#L4699)保留显示优先和公平性。HES 走原厂 GMU 固件，深度上限按用户要求为 3，不强制填满。

- [提交准入](gpu/pipeline.py)逐一比较两份在途作业，要求同一进程、角色、队列、VM、映射代数、上下文、页表和完整的别名扩展。任一共享写入、显式依赖或全局缓存维护都重新走原来的等待。单份最多 82 个内联 IB，三份至多 768 个字，队列有 1012 个字。
- [硬件队列](gpu/hwsched_render.h)和[完成记录](gpu/HesDeferred.h)分别校验消费位置、按序到达的 GMU 事件和 EOP。逐份发布原生 fence，独立确认屏幕换帧。故障和超时不发布未完成 fence。切换页表前排空。用 [单独测试](gpu/hwsched-pipeline-test.inc)覆盖全部 253 个对齐起点、回绕、三次合并通知和逐份归还。
- [直显保护](gpu/HesScanoutGuard.h)只允许忽略已经逐页证实不写目标的队尾。对应写入本身仍须完成。温控和 P 核上限保留，六个 E 核没有实测负载时减少跟随触摸的强制提频。桌面空闲时减少无效预读，不降低正常按需读取上限。
- 用 `python3.14 -B hes/scripts/panel-cadence.py <采集目录> --pipeline` 区分实际换帧、前帧显示时已就绪比例、GPU 深度和回退。PIPE 的两个数字分别是进入深度 2 和 3 的累计次数，ROOM 是抽样的提交尝试总计。它们没有与 FLOW 对齐的时间戳。没有 PIPE 证据就不能断言在实机用上了三份。

[启动日志](../private/boot-log.scNqMiNr/boot/live.txt)主机采集第 421–479 秒无触摸，设备读入约 238 MiB，其中预读约 103 MiB。空闲预读线程读取约 65 MiB，命中约 5 MiB，丢弃约 42 MiB。各计数可能跨窗口。后段也有每分钟只读 0.2–0.4 MiB 的区间。临时 Data 在内存中，WRITE 计数无法指认 UFS 读盘来源。新 UFS READ 每累计 64 MiB 记一次提交进程的逻辑读量，分页线程可代应用请求，哈希槽冲突时少计。

## S8FVuY 实机

2026-12-29 12:13（UTC+8）仅更新 boot_a。用户确认画面正常，滑动仍卡。[低频及恢复](../private/boot-log.oWdEirXT/boot/live.txt#L979)都有回执。[324–384 秒](../private/boot-log.oWdEirXT/boot/live.txt#L3607)只有一次新画面，INTF1 两个计数器每秒约 61.6 次，上一版相同低更新条件下约 120.1 次。这里只能确认控制器传输减少。启动期 [CPU 传感器分段峰值](../private/boot-log.oWdEirXT/boot/live.txt#L1445)最高一段达 80.3°C，约 15–24 分钟内几个低更新段的完整温度窗口峰值为 45.9–52.1°C。采样疏密不一，不能从这些数字推算机壳温度或功耗。

| 设备时间（秒） | 换帧/秒 | ≥50 ms | 前帧确认至校验 | 准备至编程 | 编程至确认 | WS 等待 |
|---|---:|---:|---:|---:|---:|---:|
| [574.36–578.36](../private/boot-log.oWdEirXT/boot/live.txt#L6069) | 33.21 | 10 | 23.59 ms | 0.13 ms | 6.37 ms | 13.88 ms |
| [1091.15–1095.19](../private/boot-log.oWdEirXT/late/live.txt#L1688) | 20.32 | 23 | 41.87 ms | 0.27 ms | 7.04 ms | 17.47 ms |
| [1099.65–1103.66](../private/boot-log.oWdEirXT/late/live.txt#L1874) | 55.61 | 9 | 10.71 ms | 0.13 ms | 7.13 ms | 4.46 ms |

[Safari](../private/boot-log.oWdEirXT/late/live.txt#L1472) 于 1086.523 秒 exec，[WebKit.GPU](../private/boot-log.oWdEirXT/late/live.txt#L1587) 在 1090.684 秒 exec。没有应用首帧时间戳。统计段可能包含停手，WS 等待和显示阶段有重叠，不能直接相加。准备至编程仅需零点几毫秒，较慢的两段主要耗时在校验之前。

## M5 调度参考

[本机 M5](../private/boot-log.oWdEirXT/mac-scheduler.txt) 的 `kern.sched` 为 `edge`，6 个能效核、4 个高性能核。[两轮短任务采样](../private/boot-log.oWdEirXT/mac-qos-nodonate.txt)中，background 的 480 个样本都在能效核，userInitiated 有 209 个在高性能核，userInteractive 有 55 个。短任务不在运行中 join，降低优先级传递的干扰。这些采样不能反推苹果的私有调度参数。[另一段约 6 秒的 IOReport](../private/boot-log.oWdEirXT/mac-power.txt) 中 PCPU IDLE 92.2%，GPUPH OFF 74.65%。

HES 通过 `--edge-input` 启用 [6+2 拓扑](dts/hes-edge.dts)和 [EDGE](patches/xnu/hes-edge.patch)，按 [Baldur 的策略](patches/xnu/hes-edge-input.patch)适配线程组和可迁移条件。系统、存储、内存与节能任务保留能效核偏好。来自触摸或已确认前台启动的默认优先级界面任务最多获得 96 ms 的额外性能核偏好。性能核饱和、过热、熄屏时撤销额外偏好。均衡调频和 80°C 保护保留。

[显示已静置且队列清空](display/canoe_perf.inc)后允许 [GPU 从 222 MHz 请求降到 160 MHz](gpu/ui_vote.inc)。拒绝时停用此档，输入或提交后退出。单次孤立后台读盘触发的后续采样时间缩短至 220 ms。用 `panel-cadence.py <记录目录> --edge` 查看两类提交时的 E/P 核计数及完全落在该段内的换帧记录。计数反映采样点，无法推断任务驻留时间。用 `--paired` 看 WS 和 GPU 等待，`--idle` 看低更新窗口。

## rrgZXB 实机

2026-12-29 11:46（UTC+8）重启。[WindowServer](../private/boot-log.fwFyCBLI/boot/live.txt#L374) 在 41.441 秒启动，[Dock](../private/boot-log.fwFyCBLI/boot/live.txt#L814) 和 [Finder](../private/boot-log.fwFyCBLI/boot/live.txt#L690) 在 79.925 和 79.986 秒启动。用户反馈可用，滑动仍不如安卓和 M5 流畅，桌面静置也有约 50°C。

| 设备时间（秒） | 实际换帧/秒 | ≥50 ms | WS 提交 | 应用异步提交 | 总异步完成 | 前帧确认至校验 | 准备至编程 | 编程至确认 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| [176.002–180.027](../private/boot-log.fwFyCBLI/boot/live.txt#L1801) | 33.54 | 15 | 173 | 103 | 276 | 22.265 ms | 0.511 ms | 6.726 ms |
| [180.027–184.048](../private/boot-log.fwFyCBLI/boot/live.txt#L1919) | 31.83 | 14 | 147 | 92 | 239 | 24.003 ms | 0.231 ms | 6.846 ms |
| [196.801–200.802](../private/boot-log.fwFyCBLI/boot/live.txt#L2243) | 73.23 | 0 | 185 | 0 | 185 | 4.801 ms | 2.324 ms | 6.487 ms |
| [486.142–490.154](../private/boot-log.fwFyCBLI/boot/live.txt#L5136) | 29.66 | 7 | 138 | 0 | 138 | 25.106 ms | 2.365 ms | 6.219 ms |

头两段共 195 次应用异步提交，合成器等待每次换帧平均 9.41 和 10.73 ms。第三段换帧多于合成器提交，没有证据证明内容每秒更新了 73 次。最后一段[设置在输入后 68 ms 完成 exec，4 ms 后获得 CPU 加速](../private/boot-log.fwFyCBLI/boot/live.txt#L5066)，没有可交互首窗时间。早期 [115.027–119.044 秒](../private/boot-log.fwFyCBLI/boot/live.txt#L1175)和[随后四秒](../private/boot-log.fwFyCBLI/boot/live.txt#L1233)的画面准备分别为 6.225 和 5.989 ms。直显拒绝的主要原因是[缺少可验证的写入者](../private/boot-log.fwFyCBLI/boot/live.txt#L1242)，具体触发条件仍需实机比较。

**静置**　从[273.480](../private/boot-log.fwFyCBLI/boot/live.txt#L3237)到[333.469 秒](../private/boot-log.fwFyCBLI/boot/live.txt#L3688)仅换了一帧，两个 INTF1 计数器各增加 7206，平均 120.12 次/秒。之后多个约一分钟的区间相同。[静置采集](../private/boot-log.fwFyCBLI/still/live.txt#L908)里设备时间 733 秒后有 45.9–52.1°C 的分段芯片峰值，采样次数随活动变化，不能当成温度均值。开机时[符号服务和快捷指令](../private/boot-log.fwFyCBLI/boot/live.txt#L3275)分别累计 2688 和 704 MiB 逻辑延迟写，不能据此推断存储净占用或哪一项耗电最多。设备时间 [451 秒](../private/boot-log.fwFyCBLI/boot/live.txt#L4494)的低活动峰值为 49.8°C，[设置启动](../private/boot-log.fwFyCBLI/boot/live.txt#L4558)后的[分段峰值为 73.3°C](../private/boot-log.fwFyCBLI/boot/live.txt#L4652)。这次启动在符号服务写入高峰之后。

### rrgZXB 之后的改动

- [空闲刷新](display/HesIdleRefresh.h)沿用已经在本机验证的 INTF1 两种配置。无触摸、提交及换帧满 1.5 秒后，在现有显示工作循环里降为每两个 TE 传一次。250 ms 后核对两组计数，有新输入、提交或准备翻页时恢复。保持面板、系统通知和电源键唤醒策略不变。用 `panel-cadence.py` 看 IDLERATE 以及相邻 CAD 的两组计数。
- [逐页检查](gpu/HesScanoutAudit.h)用于设备存在局部重叠映射时的合成器全帧写入。提交及显示前都调用原生页表索引，保留完整清单、全页匹配、冲突互斥、完成栅栏和恢复代际检查。页索引退化、存在重叠、不能确认所有权时回退。
- [应用加速](display/canoe_perf.inc)在芯片达到 65°C 或进入降温状态时只保留最初 400 ms，降温不会续上旧的请求。保留均衡调频和 80°C 热保护。[帧记录](display/HesFrameFlow.h)增加 ≥20 ms、超过两个 60 Hz 帧周期的计数和最长间隔，仍按原规则分段，超过 500 ms 的空档不纳入连续窗口。

## 3QRG5S 实机和笔记本参考

2026-12-29 11:14（UTC+8），HES-W00 从 A 槽启动。[HWCG 设置成功](../private/boot-log.SEwR3DwF/boot/live.txt#L216)，[WindowServer](../private/boot-log.SEwR3DwF/boot/live.txt#L370)、[Dock](../private/boot-log.SEwR3DwF/boot/live.txt#L839)、[Finder](../private/boot-log.SEwR3DwF/boot/live.txt#L856) 分别在设备时间 41.330、84.113、84.167 秒完成 exec。用户确认可操作，仍会发热、启动慢和卡顿。三段 USB 记录来自同一次开机，采集间有空档。

以下为 `panel-cadence.py --paired` 的实际换帧，每行的 FLOW、LOAD、ASYNC 有相同的设备时钟边界和换帧数。前三个时间为连续阶段，WS 等待可能与之重叠，不能叠加。

| 设备时间（秒） | 换帧数 | 每秒换帧 | 前帧确认至校验 | 准备至编程 | 编程至确认 | WS 等待 | ≥50 ms |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| [424.212–428.215](../private/boot-log.SEwR3DwF/desktop/live.txt#L434) | 183 | 45.72 | 13.871 ms | 0.932 ms | 7.053 ms | 8.934 ms | 5 |
| [500.740–504.801](../private/boot-log.SEwR3DwF/next/live.txt#L86) | 46 | 11.33 | 75.830 ms | 5.642 ms | 6.807 ms | 24.471 ms | 28 |
| [设置启动 719.442–723.470](../private/boot-log.SEwR3DwF/next/live.txt#L2071) | 110 | 27.31 | 25.931 ms | 4.126 ms | 6.533 ms | 13.064 ms | 19 |
| [747.437–751.444](../private/boot-log.SEwR3DwF/next/live.txt#L2471) | 192 | 47.92 | 13.591 ms | 0.129 ms | 7.136 ms | 7.431 ms | 5 |
| [网页进程启动后 1234.599–1239.078](../private/boot-log.SEwR3DwF/next/live.txt#L7827) | 91 | 20.32 | 41.653 ms | 0.907 ms | 6.636 ms | 16.129 ms | 15 |
| [1390.226–1394.227](../private/boot-log.SEwR3DwF/next/live.txt#L9643) | 134 | 33.49 | 22.560 ms | 0.126 ms | 7.159 ms | 13.582 ms | 9 |

同一次启动中 DVFS 分段芯片峰值由 [47.5°C](../private/boot-log.SEwR3DwF/next/live.txt#L7425) 升到 [71.0°C](../private/boot-log.SEwR3DwF/next/live.txt#L7671)，低活动时见 [47.1°C](../private/boot-log.SEwR3DwF/next/live.txt#L11420)。分段长度和样本数各异，不能由此推断电池、外壳温度或功耗。未观察到旧版在约 23 分钟时的 WindowServer 重启。

### 稳定 60 帧的参考

本机 M5，32 GiB，内屏 2560×1664。NSScreen 报告固定 60 Hz，[显示回调](../private/boot-log.SEwR3DwF/mac-reference.txt)在 4.017 秒内有 241 个间隔，均小于 50 ms。这只测了回调节奏。HES 的目标是实际连续换帧接近 16.67 ms 一帧，并检查长间隔。保留 HD224 的 120 Hz 面板模式。

同样的三张 1440×2304 RGBA16Float 私有纹理，在 M5 上以 clear/store 做[离屏对照](../private/boot-log.SEwR3DwF/mac-queue.txt)。每批 96 次，逐条等待两轮分别为 529 和 232 µs/次，允许同时在途三条为 72 和 77 µs/次。该对照只说明 CPU 等待的位置会影响吞吐，不能折算为平板帧率。参考 Apple [Metal 三缓冲](https://developer.apple.com/library/archive/documentation/3DDrawing/Conceptual/MTLBestPracticesGuide/TripleBuffering.html)，在复用资源前才等待。HES 已有三张显示缓冲，GPU 提交描述符仍为单份，不能并发覆盖。

同机原厂 Android 可在设置列表连续滑动时运行 `python3.14 -B hes/scripts/android-cadence.py --live 10`。按 [SurfaceFlinger](https://android.googlesource.com/platform/frameworks/native/+/refs/heads/main/services/surfaceflinger/SurfaceFlinger.cpp) 和 [FrameTracker](https://android.googlesource.com/platform/frameworks/native/+/refs/heads/main/services/surfaceflinger/FrameTracker.cpp) 读取单个设置图层的实际呈现时间，首份环形记录只做去重基准，跨刷新率、丢记录和长停顿不拼接。当前没有同操作的安卓基准。

### 3QRG5S 之后的改动

- [716.763 秒的读盘加速](../private/boot-log.SEwR3DwF/next/live.txt#L1922)占用了真正应用的冷却时间。[设置 exec](../private/boot-log.SEwR3DwF/next/live.txt#L1996)在 719.657 秒，[加速](../private/boot-log.SEwR3DwF/next/live.txt#L2003)到 719.968 秒才生效。均衡桌面现单独限制推测性读盘加速，最长 260 ms，芯片达 65°C 即撤销，不占用 1.6 秒应用加速窗口。增加邮件等已有分类的前台应用。沿用温控、存储异常保护和短触控响应。
- [应用异步提交](gpu/HesAsyncClient.h)要求提交者明确、内存清单完整，拒绝部分别名及局部导入。继续串行复用描述符，保留合成器优先权和原生 fence 校验。满足条件的等待者可以睡眠至中断，超时和异常回到原检查。缩短高频 HFI 应答首轮检查间隔。
- 新记录的 `async_client_submits` 是全部异步提交中的应用子集，ASYNC 的发出、完成和耗时包含应用及合成器。WS 计数仍只统计合成器。先看实机应用子集是否非零，再评价收益。

## QxiaAZ 实机换帧与温控

2026-12-29 10:30 从 A 槽启动。用户确认手动亮度稳定，仍有卡顿。[系统设置执行](../private/boot-log.QDXukTrc/desktop/live.txt#L711)发生在设备时间 300.856 秒。以下采用同次启动、起止时钟和换帧数均匹配的 FLOW、LOAD、ASYNC。WS 等待是多线程累计时间除以换帧数，可能与显示阶段重叠。

| 时间（秒） | 换帧数和每秒次数 | WS 提交 | 前帧确认至校验 | 准备至编程 | 编程至确认 | WS 等待 | ≥50 ms |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| [亮度调整附近 137.380–141.446](../private/boot-log.QDXukTrc/boot/live.txt#L1714) | 95，23.36 | 93 | 34.297 ms | 1.703 ms | 6.774 ms | 17.124 ms | 18 |
| [294.644–298.649](../private/boot-log.QDXukTrc/desktop/live.txt#L866) | 166，41.45 | 187 | 17.015 ms | 0.142 ms | 6.937 ms | 6.698 ms | 15 |
| [310.220–314.227](../private/boot-log.QDXukTrc/desktop/live.txt#L1167) | 118，29.45 | 73 | 22.906 ms | 4.883 ms | 6.133 ms | 10.500 ms | 18 |
| [316.450–320.513](../private/boot-log.QDXukTrc/desktop/live.txt#L1358) | 162，39.87 | 189 | 17.433 ms | 0.177 ms | 7.432 ms | 7.963 ms | 13 |

第二段相邻两次 PASS 增加 166 次直显，第三段相邻两次 [MISS](../private/boot-log.QDXukTrc/desktop/live.txt#L1100) 的第一项从 0x1f3 增至 [0x273](../private/boot-log.QDXukTrc/desktop/live.txt#L1221)。这 128 次检查均缺少符合要求的写入证明，直显确认数未增加。该计数窗口和 FLOW 边界相近，有少量偏移。匹配中断前的任务时间从 5.759 ms 增到 16.754 ms，中断至驱动确认仅 0.241 和 0.256 ms。两次 [DVFS](../private/boot-log.QDXukTrc/desktop/live.txt#L1122) 统计的芯片峰值均达 80.3°C，触及保护线。负载和温度都在变化，无法分离各自贡献。没有测得持续 100 FPS。

静置时 [DVFS](../private/boot-log.QDXukTrc/quiet/live.txt#L1327) 的分段峰值曾为 49.4、49.0、49.4°C。USB 的 UFS PDP 读取上次调频采样，空闲时可能反复返回同一个值。[电量计](../private/boot-log.QDXukTrc/desktop/live.txt#L1182)仍返回占位数据，不能据此报告电池温度或设备功耗。

QxiaAZ 的调频完成回调已链接，显示编译单元没有启用统计后缀，因此日志无法还原各档位任务数。后续版本由[显示生成器](display/fast_present.py)明确启用，分别检查目标文件引用、内核格式串和最终包。

静置后段出现过两批后台调频采样。[370 次中 340 次压低请求，峰值 52.5°C](../private/boot-log.QDXukTrc/quiet/live.txt#L2038)，[539 次中 498 次压低请求，峰值 53.6°C](../private/boot-log.QDXukTrc/quiet/live.txt#L3956)。[最后两次采样](../private/boot-log.QDXukTrc/quiet/live.txt#L4485)峰值 48.2°C。采样次数随任务变化，不能当作负载百分比或连续测温值。

## 与同机安卓比较

HES-W00 [安卓采样](../private/hes-android/runtime.txt)显示 Adreno 840v2，硬件时钟门控、帧间断电、抢占均开启，频率快照为 422 MHz。文件末尾列出的面板模式只表示支持的刷新率。现有安卓记录没有逐帧呈现时间或相同操作的启动耗时，不能给出与安卓的帧率差值。后续在同一台机器、同一亮度与供电条件下，分开比较静置、设置列表连续滑动和启动过程。区分应用图层新帧、系统合成提交、显示控制器锁存和面板刷新。

### QxiaAZ 之后的改动

- [A840 启动门控](gpu/HesClockGating.h)只在启动队列完全退休后执行一次。[原厂模块检查](scripts/audit-stock-gen8.py)固定 HES .117 的 AO 参数。保留原有 GPU_SET、均衡调频和温控，不开启帧间断电。
- [换帧](display/HesGuardedDpu.inc)允许同格式的借用页和私有 GPU 缓冲区交替进入三缓冲。前帧及在用页仍受保护。缺写入证明时保持回退。LOAD 的 g 字段依次记录上次固件已确认档位 3、7、11、其他档对应的任务数和延期唤醒次数。档位计数不能换算成瞬时频率。
- [启动加速](display/canoe_perf.inc)在桌面偏热时停止根据读盘突增猜测启动，保留有明确执行事件的请求和触摸响应。手动亮度下移除后台环境光链路；[触摸](package/HesTouchBoard.cpp)按长包线速安排首次检查，仍等待收发两路完成。

## 112E3Y 实机帧间隔与启动

12 月 29 日 09:49 从 Fastboot 启动同一份 112E3Y。按设备单调时钟对齐，USB 文本送达时间可能比事件晚。用 `python3.14 -B hes/scripts/panel-cadence.py 日志目录 --paired` 复核。以下均为显示控制器确认的换帧。应用的首个可交互窗口、不同画面数和每次换帧的次数不能直接互换。

| 设备时间（秒） | 确认换帧 | WindowServer 提交 | 上次换帧至下次校验 | WS 等 GPU（每次换帧） | 至少 50 ms |
| --- | ---: | ---: | ---: | ---: | ---: |
| [Safari 附近 650.589 至 654.593](../private/boot-log.xe7m2g89/stability/live.txt#L632) | 90 次，22.48 FPS | 112 | 35.400 ms | 22.311 ms | 20 次 |
| [654.593 至 658.595](../private/boot-log.xe7m2g89/stability/live.txt#L750) | 124 次，30.98 FPS | 124 | 25.644 ms | 16.343 ms | 7 次 |
| [847.435 至 851.437](../private/boot-log.xe7m2g89/stability/live.txt#L2409) | 470 次，117.44 FPS | 41 | 0.083 ms | 0.067 ms | 0 次 |
| [亮度变化时的一段](../private/boot-log.xe7m2g89/stability/live.txt#L9529) | 480 次，约 120 FPS | 0 | 0 ms | 0 ms | 0 次 |

第二段里，校验后排队 0.021 ms、准备 0.144 ms、编程到确认 6.461 ms。124 次匹配的任务从登记中断到收到通知平均 16.203 ms，通知至驱动确认 0.229 ms。前一段包含固件调度与执行等待。以上 GPU 和呈现时间重叠。相邻的[另三个窗口](../private/boot-log.xe7m2g89/desktop/live.txt#L3505)合计 498 次换帧，12.019 秒均值 41.43 FPS。亮度变化时甚至有零次新 WS 提交的高换帧窗口，不能据此宣布应用稳定到 100 FPS。

[Safari 执行](../private/boot-log.xe7m2g89/stability/live.txt#L376)前最近一次输入相隔 49 ms。其后 2.109 秒记录首个 WebContent，3.920 秒记录 WebKit.GPU，9.355 秒记录该 GPU 进程的[首次连接提交](../private/boot-log.xe7m2g89/stability/live.txt#L668)。[备忘录](../private/boot-log.xe7m2g89/desktop/live.txt#L3072)到[首次连接提交](../private/boot-log.xe7m2g89/desktop/live.txt#L3296)为 10.716 秒。两种计时都没有首窗可交互标记。Safari 启动后的 [2 次读盘加速](../private/boot-log.xe7m2g89/stability/live.txt#L501)均处于 warm，两个温度采样窗口峰值 74.1 和 74.9°C，来自芯片传感器。

### QxiaAZ 已部署改动

* 均衡调频保留原来的 3、7、11 档和冷却逻辑。提交锁忙或任务未完成时，用[完成回调](gpu/gmu_async.inc)安排一次 25 微秒后的[调频重试](display/canoe_perf.inc)，重新判断当前温度、需求及存储状态。回调不等固件。原 5 ms 采样仍可重试。实际执行时间取决于调度。
* 完成回调还记录各档位计数。后续版本的 `DPU LOAD` 可选 `g基准/轻载/交互/未知/重试唤醒` 以十六进制记录任务完成时最近确认的 GPU 请求，覆盖所有客户端。未取到有效确认的任务单列，不能用来推算物理频率。
* [UFS 连续读取](system/HesWindow.cpp)在桌面阶段多次预读未命中时，连续第三笔 1 至 4 页的请求只多取等量页面。保持原有摘要校验，后续连续读取可以恢复到 28 页。[合成数据回放](system/test-window-tail.inc)中每组三次 4 KiB 读取的额外数据从 52 KiB 降至 4 KiB，两种策略均为三条读命令。未由此推算实机启动增益。

## wsFlt9 实机帧间隔

同一轮开机中两个有触控的四秒窗口。按 DPU 实际换帧统计，120 Hz 为面板工作频率。每个阶段为本段内每帧的平均耗时，GPU 和显示可重叠，不能再加一次 GPU 等待。

| 窗口 | 实际换帧 | 上一帧至下一次校验 | 排队 | 处理 | 写显示寄存器至换帧 | 至少 50 ms 的帧 |
| --- | --- | --- | --- | --- | --- | --- |
| [216.820 至 221.079 秒](../private/boot-log.h43iusx4/desktop/live.txt#L1030) | 97，22.78 FPS | 36.036 ms | 0.024 ms | 0.772 ms | 7.065 ms | 10 |
| [319.501 至 323.558 秒](../private/boot-log.h43iusx4/fps/live.txt#L709) | 183，45.11 FPS | 15.194 ms | 0.023 ms | 0.161 ms | 6.791 ms | 10 |

两个窗口都没有待显示帧积压，交给 DPU 的帧均直显。慢段多出的约 21.7 ms 中约 20.8 ms 在新帧进入校验前。GMU 完成中断到驱动确认平均约 0.23 和 0.24 ms。提交间隔还包含应用自己的更新节奏和手指停顿，不能把它全部算作 GPU 执行或 CPU 降频。两段操作不同，不能作为版本间的增益。复核用 `python3.14 -B hes/scripts/panel-cadence.py 日志目录 --paired`。

## 临时盘与内核栈

HES 的 [16 GiB 临时 Data](system/ram_pages.h) 是稀疏盘。旧实现把每 63 页打包为一块近 256 KiB 的大分配，与线程栈共享指针分配区。wsFlt9 实机峰值样本已达 2,683.5 MiB 的批次映射。[新实现](patches/xnu/hes-ram-physmap.patch)只接收内核自行取得的普通页，通过 ARM64 既有映射访问数据，保留 32 MiB 索引。释放一页不再搬运其他页。页面仍计入物理内存和有线页，重启仍清空数据。持久存储和外置包不变。

[诊断补丁](patches/xnu/hes-kva-observe.patch)在导入时报告 `MARK DATAMAP`，输出分区总容量而非空闲空间。申请地址失败时按 1、2、4 等次数报告 `MARK KVA NOSPACE`。只比较同一轮采集的 Data 驻留量、虚拟地址和物理压力，不能将一次随机布局的容量套用到其他启动。

## Metal v14 和驱动连接生命周期

按 [BaldurA840Uc](../UniXNU-baldur/package/BaldurA840/BaldurA840Uc.cpp#L1404) 的顺序处理连接。普通查询先检查类型，再分配并挂接服务。保留 HES 原有的 Metal、GL 和显示接口，只要 `start` 或后续打开失败，就清理已取得的引用。日用插件已经拒绝只能容纳 1792 字节的旧信箱，驱动也去掉了这条路径的共享页、轮询线程和长期持有的桌面连接。正常 IOConnect 和只读状态页不变。[主机回放](scripts/test-ws-activity.py) 对生成的驱动片段连续发送 4096 个不支持的请求，检查无分配并覆盖挂接、启动和打开失败的清理。

| 来源 | HES 的实现和限制 |
| --- | --- |
| [R169 提交顺序](../UniXNU-baldur/package/BaldurA840/BaldurA840Core.c#L4668) | [两队列](gpu/HesAdmission.h) 在共享描述符有人占用时让 WindowServer 优先。若应用也在排队，桌面最多连续取得两次提交机会。单队列内按先来先服务，等候期间释放锁，醒来复查连接和前一笔完成状态。HES 没有独立的旋转提交者。 |
| [中断等待](../UniXNU-baldur/package/BaldurA840/BaldurA840Core.c#L3421) | [HFI](gpu/hfi_irq.inc) 在同一 fence 已登记等待时直接唤醒线程。先登记再检查，避免丢失早到通知。没有等待者时由[完成回调](gpu/gmu_worker.inc)确认后进入原有的软件回收流程，再更新只读状态页。保留有界定时器、EOP、队列读指针、固件退休和地址空间检查。 |
| [R100 命令生成](../UniXNU-baldur/patches/native-metal/baldur-packets.patch) | [v14](scripts/hes_baldur.py) 在同一遍历中统计有效寄存器和检查范围，跳过 Gen8 构造器填入的零项，省去临时向量和递归。保留本地寄存器规则。没有引入另一套 CP 保护表。 |
| [R150 对照记录](../UniXNU-baldur/records/2026-12-25-r150.md#L28) | 实时执行线程的栈预留至少 1 MiB，保留已有更大默认值。Baldur 在未优化主机构建发现过栈不足，本机首发异常原因仍待确认。 |

`DPU ASYNC` 的可选尾项 `i次数/微秒/微秒/次数` 依次记录匹配中断数、从启用本次通知到中断的均值、中断至完成确认的均值、直接唤醒的次数。两段均值的分母是匹配的中断数。计数变化中或空间不足时丢弃整个尾项。用 [panel-cadence.py](scripts/panel-cadence.py) 回看。不能把它们再叠加到 WindowServer 的等待时长。

保留均衡调频、自动协商的显示格式和原有三缓冲。仍是单硬件上下文，不能并行覆盖等待中的命令或切换其页表。运行结果见[交接记录](../HANDOFF.md)。

## gq3g7G 实测帧率

2026-12-28 23:23（UTC+8），[本次原始记录](../private/boot-log.ct0d80r_/fps.OED8kX/raw.jsonl)中 FE 2446 至 3214 连续 6 个区间，按相邻 FF 设备时钟计算，43.414 秒锁存 1283 帧，平均 **29.55 FPS**。各段约 7 秒，依次为 33.98、38.96、26.34、34.17、23.74 和 19.72 FPS。邻近触控记录包含抬手和停顿。[旧版 vvX4mW](../private/boot-log.kXPFQG/fps.TDZctZ/raw.jsonl) 用同一计数方式，FE 1806 至 2446 共 30.069 秒 680 帧，平均 22.61 FPS。两次操作不同，无法从差值推断优化收益。

| 设备时间（ms） | 实际换帧 | FPS | 上帧确认至验证（ms） | 排队（ms） | 源准备至编程（ms） | 编程至确认（ms） | ≥50 ms |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| [212881–216886](../private/boot-log.ct0d80r_/fps.OED8kX/live.txt#L83) | 211 | 52.68 | 11.721 | 0.033 | 0.127 | 7.096 | 7 |
| [254806–258810](../private/boot-log.ct0d80r_/fps.OED8kX/live.txt#L409) | 165 | 41.21 | 12.661 | 0.021 | 5.473 | 6.111 | 10 |
| [258810–262821](../private/boot-log.ct0d80r_/fps.OED8kX/live.txt#L439) | 82 | 20.44 | 41.496 | 0.024 | 0.591 | 6.806 | 35 |

表中为独立的 FLOW 区间。最后一段 42.7% 的帧间隔至少 50 ms，下一帧到达验证前平均耗时约 41.5 ms。82 次确认时均没有已经验证的下一帧，也没有多个已验证请求排队。排队和源准备合计 0.615 ms，编程到确认 6.806 ms。

[FLOW #1889](../private/boot-log.ct0d80r_/fps.OED8kX/live.txt#L439) 和 [ASYNC #1891](../private/boot-log.ct0d80r_/fps.OED8kX/live.txt#L441) 来自同次启动，起止时间和帧数完全吻合。中间 #1890 缺失，不能补推 LOAD。严格的 `--paired` 报告依旧要求三条连续。按[独立计数](display/HesFrameFlow.h#L248)，82 个合成任务全部完成，82 次 [WindowServer 等待](gpu/deferred.py#L117)按帧平均 24.229 ms，提交 0.995 ms，提交取锁 0.017 ms。[任务发出到驱动确认](gpu/gmu_async.inc#L62)平均 24.249 ms。这些统计会重叠，含线程唤醒和完成检查，不能相加或当作 GPU 纯执行时间。作为同次启动的参照，[208862–212881 ms](../private/boot-log.ct0d80r_/fps.OED8kX/live.txt#L51) 有 163 帧，40.56 FPS，按帧平均等待 9.345 ms。

[当前实现](gpu/HesDeferred.h#L15)一次保留一个待确认的合成任务。[共用描述符的下一个提交](gpu/gmu_worker.inc#L76)需要先确认前一个任务，64 个显示请求槽不能增加 GPU 并发度。慢段仅 3 次主动等前一任务，按全部帧平均 0.876 ms。具体还需区分 GPU 执行、固件回报和线程唤醒。该段没有同步的 GPU 频率或温度样本。

### gq3g7G 图标缺失时的低帧

用 `python3.14 -B hes/scripts/panel-cadence.py private/boot-log.ct0d80r_/fault.uucEdC/icons --paired` 回放。以下两个区间的 FLOW、LOAD、ASYNC 都连续，时钟和帧数一致。按设备时间共 8.192 秒确认 82 帧，约 10.01 FPS，全部间隔 ≥50 ms。该段包含无触摸时间，不能当作连续滑动基准。

| 区间（ms） | 确认帧 | 上帧确认至本帧验证（ms） | 排队和准备（ms） | 编程至确认（ms） | WS 等待（ms） | 发出至观察到完成（ms） |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| [1693798–1697896](../private/boot-log.ct0d80r_/fault.uucEdC/icons/live.txt#L444) | 41 | 93.087 | 0.119 | 6.739 | 59.479 | 59.509 |
| [1697896–1701990](../private/boot-log.ct0d80r_/fault.uucEdC/icons/live.txt#L505) | 41 | 92.279 | 0.123 | 7.438 | 58.941 | 58.968 |

每段有 41 次 WS 提交、41 次异步完成，没有已验证帧积压。最后两列与前面的阶段重叠，包含完成通知和唤醒延迟。显示驱动排队和准备每帧约 0.12 ms。WS 等待约 59 ms，仍不足以解释全部 92 至 93 ms 的验证前间隔。实测时间覆盖 WebKit.GPU 的一次执行记录，缺少触发这次执行的退出原因。

## vvX4mW 慢帧与提交路径

2026-12-28 同次开机的 [FLOW 和 ASYNC](../private/boot-log.kXPFQG/fps.TDZctZ/live.txt#L348) 按设备时钟配对。表内的时长单位为毫秒，每个区间按实际锁存数平均。WindowServer 等待与前面的阶段有重叠，不能相加。

| 设备时间（ms） | 帧数 | FPS | 上帧确认到本帧验证 | 排队 | 源准备到编程 | 编程到确认 | WS 提交 | WS 等待 | ≥50 ms |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 612447–616499 | 103 | 25.42 | 32.565 | 0.020 | 0.161 | 6.590 | 1.417 | 6.369 | 18 |
| 616499–620706 | 58 | 13.79 | 65.455 | 0.019 | 0.236 | 6.815 | 1.229 | 7.689 | 26 |

[慢段](../private/boot-log.kXPFQG/fps.TDZctZ/live.txt#L436) 中没有已验证帧积压，58 次异步提交均已完成。GPU 全局缓存维护共 6136 微秒。两个邻近 [PASS 起点](../private/boot-log.kXPFQG/fps.TDZctZ/live.txt#L406) 与 [终点](../private/boot-log.kXPFQG/fps.TDZctZ/live.txt#L476) 之间，55 次直显尝试均受理，锁存和映射复用也各增 55，未发生驱逐。这个窗口和 FLOW 边界不同。[连续触摸](../private/boot-log.kXPFQG/fps.TDZctZ/live.txt#L412) 无抬起，两个 3003 ms 窗口分别为 14.32 和 21.98 FPS。大部分帧间隔在下一帧到达验证入口之前，具体卡在客户端、调度、合成或等待的哪一段仍待实机区分。

### 对照来源和取舍

- [Baldur R165 实机记录](../UniXNU-baldur/records/2026-12-26-r165.md#L35) 是其 165 Hz 面板上的窗口动画。HES 的 HD224 实测 120 Hz。两端使用相同的系统刷新发送入口和客户链表偏移 8312。HES 计数 `sync_calls=0` 只说明该定时回调没有走到 `hes_dpu_sync`，无法据此确定 WindowServer 的实际节拍。保留固定 120 Hz、三缓冲、均衡调频、自动协商 RGhA/BGRA。强制 BGRA 曾导致桌面启动失败。
- [Baldur 请求队列修复](../UniXNU-baldur/scripts/build-baldur-gop-display.py#L1329) 对应 [HES 请求槽](display/HesValidated.h)。64 槽原子发布，位图只遍历活动请求，满时不覆盖队首。代次号和验证时刻一起读取，异步确认仍核对队首和代次。缓存开机开关，撤掉首四张画面的诊断性内存准备和分段遍历。
- [Baldur 外屏映射](../UniXNU-baldur/package/BaldurDpuDisplay/BaldurDpu13.cpp#L3493) 和 [Iceland](../iceland/package/dp/NativeLegacyDisplay.cpp#L996) 都保留在用槽位。[HES 页面索引](gpu/HesScanoutGuard.h) 只复用空闲槽，完整页面顺序匹配后复用散列表，两侧索引都不变才复用无重叠结论。保留逐页 PTE 核对、独立提交栅栏、复位代次和写入排斥。
- [Baldur 索引实现](../UniXNU-baldur/patches/native-metal/baldur-pass-index.patch#L81) 启发 [HES VM 改写](gpu/fast_submit.py)。只在完整清单的受限路径按句柄索引访问范围，保留别名扩展、脏标记、越界裁剪和保守回退。批量完成按第一次搜索结果延后一次性提交，取消重复扫描。日用版保留 FLOW、LOAD 和 ASYNC，详细 OBS3、OBS3R、KIND、WALK 投影只在诊断版运行。
- [Baldur 中断准入](../UniXNU-baldur/package/BaldurA840/BaldurA840Core.c#L3317) 和 [睡眠等待](../UniXNU-baldur/package/BaldurA840/BaldurA840Core.c#L3421) 对应 [HES HFI](gpu/hfi_irq.inc)。Baldur 读 CP 完成字。HES 用原厂设备树 `hfi` 的 SPI 304（INTID 336），参照原厂 .117 的 `gen8_hwsched_hfi_handler` 仅以消息位唤醒。原工作线程独占队列，只有消费位置、EOP、固件回执和提交号都符合才发布完成。共享内存探测只能推断尚未完成，最长每 100 微秒恢复完整采样（以实际调用为准）。无中断时有独立回查。

默认日用平衡版出现 `MARK GMU HFI OBSERVE` 表示进入观察，连续 8 次通知与完成相符后 `WAKE` 才允许短睡。缺一次即暂停睡眠，连续缺 8 次或故障会回到 `POLL`。申请线路失败也继续轮询。启动参数 `hes-hfi-irq=0` 可禁用观察。[gq3g7G 实机](../HANDOFF.md#gq3g7g-启动记录)已记录 [首次 WAKE](../private/boot-log.ct0d80r_/live.txt#L570) 和 [再次 WAKE](../private/boot-log.ct0d80r_/desktop/live.txt#L333)，两段均未见 POLL。启动期记录不足以判断滑动帧率和发热变化。

## 7QgIPW 直显与帧率

2026-12-28 同次开机。面板计数约 120 Hz，桌面实际换帧有很大波动。[交接首页](../HANDOFF.md)有离线复查命令和未打包的改动。

**最近一次滑动**　[HIDACT 起点](../private/boot-log.k8op1ltf/fps.p2XuiD/live.txt#L88)到[终点](../private/boot-log.k8op1ltf/fps.p2XuiD/live.txt#L382)共 15025 ms，374 次显示确认，平均 24.89 FPS。五段分别为 31.62、15.65、19.94、35.62、21.63 FPS。第二段 3003 ms 内增加 82 次触摸上报，抬起计数未变。整段含抬手和短暂停顿。

同一份日志的 [PASS 起点](../private/boot-log.k8op1ltf/fps.p2XuiD/live.txt#L50)至[终点](../private/boot-log.k8op1ltf/fps.p2XuiD/live.txt#L360)为 1183715 至 1199977 ms。直显尝试增加 370 次，入队增加 369 次，确认增加 368 次。结束时有一次待确认，另一次未入队的原因为缺少写入证明。**99.7% 是这个窗口的直显入队比例**，分母与前面的触摸窗口不同。累计入队 12605 / 18280，约 69%。ROTATE 只统计三缓冲轮换，不能用来算直显比例。

其中[约 4.2 秒](../private/boot-log.k8op1ltf/fps.p2XuiD/live.txt#L138)的 64 次尝试全部直显，邻近的 [CAD 记录](../private/boot-log.k8op1ltf/fps.p2XuiD/live.txt#L206)为 15.19 FPS，编程至显示确认约 7.25 ms。该段没有完整的 FLOW、LOAD 和 ASYNC 配对，无法进一步拆出渲染等待。

**同次开机的其他窗口**　下表每行都匹配了相同起止时间和帧数。时间单位为每次换帧平均毫秒，缓存量为所有 GPU 任务累计维护量除以换帧数。

| 设备时间（ms） | 换帧数 | FPS | 上帧确认到下帧验证 | 编程到确认 | WindowServer 等待 GPU | 缓存维护量（MiB） | 间隔 ≥50 ms |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| [408495–412511](../private/boot-log.k8op1ltf/fps.TI6NyG/live.txt#L366) | 229 | 57.02 | 10.58 | 6.74 | 3.39 | 0.06 | 0 |
| [479609–483617](../private/boot-log.k8op1ltf/fps.bl6oFq/live.txt#L434) | 121 | 30.19 | 25.80 | 7.10 | 19.51 | 56.27 | 5 |
| [629148–633198](../private/boot-log.k8op1ltf/fps.gfCIIT/live.txt#L308) | 64 | 15.80 | 55.15 | 6.86 | 38.49 | 187.70 | 55 |

三段的相邻 PASS 计数没有新增回退。第一段的 PASS 采样跨度较宽。三段负载不同，无法当作同场景性能对比。慢段的延迟主要发生在下一帧验证前。ASYNC 的等待和 LOAD 的缓存维护可能与 FLOW 重叠，不能相加。维护量包括重复处理的内存和其他应用的工作，无法据此认定有同等大小的画面拷贝，也不能将整段等待当成 GPU 执行时间。

**下一个排查点**　沿 [HES 驱动生成入口](gpu/archive.py)、[NativeAdrenoVm.cpp](../upstream/drivers/Adreno740/NativeAdrenoVm.cpp#L819) 的 `publishMappedScoped` 和 `acquireImportedScoped` 查明哪些提交退回整批同步，区分导入资源、私有资源、后台任务及重复维护。再对照 [异步完成](gpu/deferred.py)与[帧计时](display/HesFrameFlow.h)判断等待出现在提交、GPU 完成还是完成通知。尚未确认存在冗余，保留写入证明、别名检查、栅栏、缓存一致性和温控。后续在相同缩放、相近温度、同类滑动下比较实际换帧和长帧次数。

**只读补算（2026-12-28 晚）**　用 `panel-cadence.py` 的 FLOW/LOAD/ASYNC 配对复核 7QgIPW 同次开机数据：

* 维护字节数不能单独预测慢帧。r3vDkb `306936..310945` ms 的 189 帧/4.01 s 中 `maintained_KiB=448356`（约 438 MiB），47.14 帧/秒，`WS_wait=2242 µs`、`cache_us=18143 µs`；gfCIIT `629148..633198` ms 为 `maintained_KiB=192204`（187.7 MiB），15.80 帧/秒，`WS_wait=38487 µs`、`cache_us=15807 µs`。整个窗口的 CPU 缓存维护耗时本身很小。
* gfCIIT `625086..629148` ms（13.05 帧/秒，`WS_wait=28003 µs`）与 `629148..633198` ms 的 `issue_to_observed` 与 `WS_wait` 几乎相同（27794/28003、38456/38487 µs）。同日志 `633875..637876` ms 非 WindowServer 的 `gpu_submissions` 增加 674（相邻 DESKTOP 采样每次 +144～+182，约 140–180 次/秒），该段 GMU issue 出现 `ws=0`、`dw=8024/4381/4867` 的较大提交。但 `613865→632874` ms 的约 19 秒内该计数只增加 24，因此应用争抢只能解释后段突发，不能解释两个慢窗口内的等待。
* 下一版观测：`vvX4mW` 在每个 FLOW 窗口按增量输出 `MARK DPU OBS3/OBS3R/KIND/WALK`（全零不输出），`panel-cadence.py` 解码为 OBS3/OBS3R/KIND/WALK；`MARK GMU issue` 对 WindowServer 提交改为每 64 个编号采样一次（此前只记 `number<=128`）。先看 `complete/submissions`、`submit_kib/scoped_submit_kib`、9 个 fallback 计数和 7 类 mapping 的维护 KiB，确认是否存在整 VM 回退；再用 `ws=1` 的 `dw` 与 ASYNC 的 `issue_to_observed` 对照长帧。

**vvX4mW 首段实机（2026-12-28 22:03，USB 4295436798，90 s）**　日志在 [boot-log.kXPFQG](../private/boot-log.kXPFQG/live.txt)。观察到的窗口里 `OBS3R` 均未出现，WindowServer 的 `complete=submissions`（103/103、165/165、131/131），`scoped_sub_kib` 约为 `actual_sub_kib` 的 57–66%；`KIND` 仅 `import_ro`/`import_rw` 非零（如 34808/97792 KiB、20360/12664 KiB），`driver/wc/cached/kernel` 为 0；`WALK` 如 `submissions=629 visited=47150 held=190701`、`submissions=109 visited=12531 held=38153`。LOAD `3d711..3e6b1` 的 109 次 WS 提交 `cache_us=3507 µs`、`maintained_KiB=35376`、`submit_KiB=30448`、`completion_KiB=0`。这些窗口里没有整 VM 回退或驱动私有 BO 维护主导的证据，维护主要来自导入资源的 scoped 清理。另一方面，完整 FLOW 窗口 `3c767..3d711`（4010 ms，86 帧）仍为 21.45 帧/秒，`to_validation=39748 µs`；新采到的 `GMU issue ws=1` 显示 WindowServer 提交 `dw` 常见 9656–60966（非 WS 样本 334、8673、12474）。下一步围绕 WindowServer 每帧 IB 规模、GPU 执行/完成等待与频率继续核对。USB 流偶发丢行，缺失不能当作 0。

## 主屏硬件拷贝

2026-12-28 已在 [6mPO9E](../HANDOFF.md#6mpo9e--gpu-拷贝和直显已确认进入桌面) 验证两条送显路径，用户确认桌面可操作。日用 `--baldur-desktop` 的 `hes-dpu=3` 保留原有 [逐页校验与直显](display/HesGuardedDpu.inc)。缺少写入证明时，[主屏队列](display/fast_present.py)改用 [A840 A2D](gpu/scanout_blit.inc) 将完整线性 1440 × 2304 的 RGhA 或 BGRA 原样拷到私有槽。只在 GPU 栅栏完成且显示控制器确认切换后退还当次请求。写入方要求收回前台缓冲区时也走硬件拷贝。GPU 忙时保留队首重试，禁止退回 CPU 转色。启动界面、清屏和独立的旧模式 2 保留原实现。

只接受整屏、无额外填充的两种布局，非原生裁切或缩放请求在验证时拒绝。CPU 仍处理命令提交、必要的缓存一致性与同步。Hnvt2U 用两个私有槽，最多约 50.6 MiB。最多保留三个已固定的源映射。GPU 超时后停止重用有风险的映射，可能停在旧画面。

## Hnvt2U 后的三缓冲改动

[Baldur 的显示驱动](../UniXNU-baldur/package/BaldurGopDisplay/GopDisplaySupport.cpp)使用硬件计数器安排轮换。HES 保留 HD224 原有的双计数器与 TE 校验。旧帧和当前帧都受保护时，允许用第三块独立缓冲区准备同格式的下一帧。只有两路计数器各前进一步、TE 周期匹配、刷新完成且扫描地址正确，才能在同一边界上确认新帧并释放最旧帧。错过边界时等完整确认。停止、回滚和隔离仍由原来的驱动处理。

[直显](gpu/HesScanoutGuard.h)用原来的三份映射，各自保护所有物理页，另存一份待验证的写入记录。[GPU 拷贝](display/HesGuardedDpu.inc)在 64 帧后按需申请第三个目标，最多增加 25.3 MiB。设备侧槽位 5 专用，分配失败后仍可使用 0 和 1。写入未完成时允许同一队首在 400 和 900 微秒后各重查一次。换代、取消、超时或驱动报错不触发提前重试。

[指令比对](scripts/test-scanout-blit.py)覆盖两种格式的 18 种源和目标组合。[显示模拟](scripts/test-hes-dpu.py)覆盖直显、拷贝、写入冲突、计数器偏差、超时和回收。`MARK DPU ROTATE` 记录累计的私有轮换、直显轮换和其中使用完整确认的次数，不能加到 `CAD` 帧数上。用同一段 `PIPE` 的等待次数和毫秒数判断是否减少了串行等待。

## AgL1i2 纹理兼容修复

wBHebw 强制切换格式后，WindowServer 导入全屏纹理时报 `44fd`，未到首帧。AgL1i2 保留下面的双格式送显，改由系统协商纹理格式。打包时同时检查选择器未被强制改写和两条直显路径均包含在内。

## wBHebw 原生格式与送显

2026-12-28 16:55 已刷入 [wBHebw](../HANDOFF.md#wbhebw--baldur-原生-bgra)。[Baldur 的 26C5035r 配置](../UniXNU-baldur/board.toml#L458)在源头选择 8 位 BGRA。已只读核对本地 SystemOS 对应 4 字节。[HES 日用配置](scripts/hes_screen.py)只引入这项显示设置，保留原有图层更新区域。原生竖屏无需横屏旋转。

[主屏](display/fast_present.py)先提交完整 1440 × 2304 线性 BGRA。已确认的直显帧跳过 CPU 映射、整屏同步和格式转换。每行 5760 字节共 3240 页。保留 FP16 每行 11520 字节共 6480 页的兼容路径。[写入检查](gpu/HesScanoutGuard.h)要求零偏移、完整覆盖、栅栏完成、逐页匹配。只比较本帧实际使用的页。旧槽仍在扫描时不能交还写入方。[冲突处理](display/HesFlipTimer.inc)会在确有写入冲突时保留一份私有画面。直显条件不满足时允许 CPU 拷贝。

实机用 `DPU METAL8` 确认 BGRA 直显已经锁存。单独的 `DPU FP16` 是私有 BGRA 槽的历史名称，不能判断输入格式。以 `DPU COST` 的来源和 `DPU PASS` 的实际锁存数区分开销。

## v13 均衡版

2026-12-28 15:54 已写入 [qUmCwZ](../private/ufs-active.qUmCwZ/release/SHA256SUMS)。当前 `bash hes/build-daily.sh --baldur-desktop --reuse-m6` 使用 v13 渲染器和 VsgqZt 均衡调频。再次构建前需保留本地 v13 插件、私人配置来源和原始 M6 外置包。以下时序数据来自刷入前的 sdYszu。

* [旧包的锁存记录](../private/boot-log.Clakld/paired.txt)中，设备时间 254058 至 271235 ms 共锁存 326 帧，约 19.0 帧/秒。相邻的 WindowServer 统计完成 380 次提交，CPU 送显只尝试了一次。单改 CPU 转换覆盖不了这段掉帧。提交、排队和 GPU 执行的时间会重叠。
* [CPU 回退](display/HesFrameSync.c)在辅助线程停用时也使用 R159 的八条缓存行展开和四段同步。单次全屏 FP16 仍需覆盖 25.31 MiB。取自 186262 至 190264 ms 的 150 帧样本中，缓存维护平均 10.956 ms，转换 6.701 ms。只有最后一次读取遇到锁忙才允许[让出一次后复读](display/surface_probe.inc)。写入、代际或复位状态变化仍须放弃本次拷贝。
* [GPU 缓存维护](gpu/cache_lines.py)只在 64 字节缓存行上展开现有循环，保留三种操作的原有方向、边界和屏障。四路辅助同步在启动、熄屏或温度偏高时停用，单核路径继续工作。同步本身不再触发升频。
* [均衡版成品](../private/ufs-active.qUmCwZ/linked.txt)使用原有双簇 CPU 和 GPU 界面档位。已从成品核对 R176e 自适应负载、MEMLAT、亮屏和逐帧升频入口均未启用。保留渲染、UFS 和外设改动。旧日志中的芯片温度不能代表电池或外壳温度。

## v13 源码

下表记录上一版 [sdYszu v13](../HANDOFF.md#sdyszu-v13-已刷入) 的实现，其中双簇自适应调频、GPU 高档请求和内存延迟提升已从均衡版关闭。两个入口 [Metal](scripts/hes_metal.py) 和 [日用系统](build-daily.sh) 都用 `--baldur-desktop` 选择 v13。它包含 GMEM、QuartzCore AIR 和四路 FP16 同步，默认不带 SW27k6 的 `--gmu-yield`。启动包用 `--reuse-m6` 复用已部署的外置数据。旧版渲染包不能替代 v13。

| 路径 | 移植内容与适用条件 |
| --- | --- |
| [双簇 CPU](display/baldur_cpu.inc) | 直接使用 BaldurCpuIdle 的 XNU 空闲时间读取和 R176e 自适应调频。按两个簇各自最忙的核心、触摸、硬件队列提交和实际锁存选档。沿用 HES 的温控、频率上限和唯一的 PDP 写入路径。频表不匹配时回到旧策略。 |
| [桌面 GPU](ufs/canoe_perf.h) | 移植 R176e 的提交、触摸、唤醒及同一未完成任务的升频窗口。按 A840 忙时计数、CPU 和 TSENS5 温度、面板与存储状态决定是否请求 826、902 或 1000 MHz。仅用 .117 已有频点和总线档，连续三轮完整温度读数才允许高档。供电来源不明时按电池策略回落。 |
| [内存延迟](display/baldur_memlat.py) | 从本地固定修订生成 CPUCP MEMLAT 协议，核对 .117 的 11 个监视器和频率表。独立工作线程启动自适应策略，读回全部通过后才允许负载或唤醒触发短时提升。熄屏、过热或异常撤销提升。 |
| [NativeMetal](scripts/hes_baldur.py) | 接入 R150、R159 的 IOSurface 回读和私有色彩附件 UBWC，保留 HES 可缓存映射所需的屏障。R168b 的 8 位色彩路径按需开启。保留 GMEM。将 [本机 QuartzCore AIR](scripts/hes_quartz.py) 扩展到匹配的文件和框架入口，WebKit 中止是否消失仍待确认。 |
| [FP16 回退](display/HesFrameSync.c) | 内核直接使用 R159 八行展开的缓存循环。整帧分四块，调用线程也取任务。辅助线程全部结束后才可转换或释放源。实际 CPU 拷贝会触发温度采样，无需伪造 GPU 提交。耗时、覆盖率或调度不合格就回到串行。 |
| [Canoe UFS](ufs/canoe_mcq.h) | 按 Baldur 的 PRD 规则合并相邻 DMA 范围。只对明确的 BUSY 和 TASK SET FULL，在两队列排空、归还资源后有限退避重试。普通读错、残量和身份不符不走该路径。 |
| [Wi-Fi](daily/HesWifiScan.inc) | 对齐 Baldur 的扫描状态、缓存游标、取消和完成通知。清缓存保留等待者，扫描间隔内的刷新请求可延后处理。[自动连接](daily/HesJoin.inc) 优先选择新保存的网络，失败时可尝试原网络。仅匹配最近 60 秒出现的同名受保护热点。手动选择或关机取消。 |
| [蓝牙](daily/HesBtEarly.inc) | 提前登记串口和控制器服务。仅带本机固件地址的版本可提前登记控制器，随后核对实际 HCI 地址。仍需确认系统服务打开串口、收发及配对。 |
| [电量](daily/battery.py) | 依据 HES 原厂 .117 三个模块和设备树。两路同时返回 50% 和 4000 mAh 占位值且电量计状态为零时，每次启动最多发送一次 80 字节基础注册。只用后续可信容量发布电量。未写充电限值、校准或电池曲线。 |

检查实机记录时，`GMU vote` 和 `MEMLAT` 用于核对固件是否接受请求，`DPU SYNC4` 记录同步耗时及辅助线程实际完成的块数。三者均不能代替连续锁存帧率。`DAILY QBG 1 1 80` 仅表明注册收到成功回复，仍须核对 `PACK`、`FG`、`GAUGE` 和系统电源状态。

## 为什么优先检查送帧之前的停顿

来源为 [首段](../private/boot-log.sq1om6rq/live.txt) 和 [后段](../private/boot-log.sq1om6rq/status/live.txt)，时间为来宾单调时钟。只统计同次开机、同一计数器序列。两个端点之间没有连续采样时，不推断每一秒的状态。

* 1475917–1481924 ms 内 DPU 锁存停在 14935，HID 仍报 231 个移动和 22 个抬起。新提交前最后一次按下等了 4485736 µs，编程后锁存用了 6905 µs。此前出现设置进程启动，不能据此认定因果。
* 1534982–1575021 ms 间采样的锁存值都是 15579，仍有 374 个移动、44 个抬起。最后一次按下至编程 7174716 µs，编程到锁存 5785 µs。抽样期间 WindowServer 提交和等待的进入、完成计数均为 16321，GPU 没有在忙，UFS 未见报错，系统调用继续。这里无法确定用户进程在哪一处阻塞。
* 1241257–1245268 ms 内有 208 次实际锁存，约 51.86 帧/秒。至验证 11.419 ms，验证后至源处理开始 0.494 ms，源处理至编程 0.679 ms，等待锁存 6.692 ms。GPU 提交至观察到完成约 5.202 ms，与上述阶段重叠。另一活动窗口 1587143–1591163 ms 为 67.16 帧/秒。面板 120 Hz 不能用来代替实际送帧数。
* 510784–514807 ms 内 136 次锁存，约 33.81 帧/秒。全部已提前验证，缓冲标识重复 136 次，WindowServer GPU 提交为零。每帧从开始处理源到编程平均 22.259 ms。相邻的 137 次 CPU 转换样本中，尝试直扫和建映射合计 3.731 ms，缓存维护 11.404 ms，转换 6.784 ms。两个窗口边界不同，不能逐帧配对。缓冲标识相同也不能证明内容没变。
* HIDSYNC 在 HID 持续成功但锁存不动时记录同一时刻的队列、送帧、等待和资源操作，以及下一次恢复。配合 [desktop-watchdog.py](scripts/desktop-watchdog.py)、[touch-response.py](scripts/touch-response.py) 和 [daily-report.py](scripts/daily-report.py) 分析。只记数字，不记手势内容或网络身份。

## 空查询清队列的复现

按 GopFramebuffer `c24022f` 对照 26C5035r 的调用点。`disp_has_no_clients_gated` 会查两次槽 470，等待换帧时也会查。把 xJ1Zsu 已打包的 ARM64 代码取出，在待提交请求、已验证队首和转交标记都非零的条件下调用一次 470，三项全清零，并调用了强制排空。这能复现丢帧路径。旧机日志没有保存调用栈，无法确认它就是某一次停顿的原因。

[显示适配](display/legacy_queue.py) 现在让 470 只返回计时功能未启用。真正的 471 清理本地状态后调用一次系统原清理方法。再次调用时不重复排空。槽 333 按 44 字节的块 65 返回主屏当前颜色和时序，未就绪或长度错误时不写越界。核对 483 个槽和 213 个透传目标，保留系统清理。见 [链接后队列回放](scripts/test-fast-present-linked.py) 和 [显示模式检查](scripts/test-refresh-linked.py)。

## 已迁移或按 HES 接口重写

| 路径 | 改动和边界 | 离线检查 |
| --- | --- | --- |
| [Metal](scripts/hes_baldur.py) | 只在隔离工作树应用固定修订的渲染阶段计时和索引、规划器、保留对象缓存、AIR 编译、重定位与直接索引、函数复制、纹理用法、块拷贝、裁剪、描述符快照、缓冲形状和私有 BGRA。同步路径只在队列和资源条件允许时帮忙处理一次工作，保留原 FIFO、等待、影子拷贝及预约显示规则。 | 指纹和编译产物配对。实际 1440×2304 的 13 个瓦片内核回放，236 次缓存命中、零可写目录查找。 |
| [GMEM 和缓存](gpu/hes-a840-cache.patch) | 选择 A840 单采样瓦片路径。仅缩短已知 CPU 写入的私有资源同步范围。导入、可写、IOSurface、未知范围保留完整同步与屏障。 | [瓦片回放](scripts/test-baldur-gmem.py) 复核切换、可见性和分块边界。单描述符试例由 4 MiB 缩至 64 字节，原样复用为零。 |
| [呈现](display/HesGuardedDpu.inc) | FP16 三个持久映射位置与两个正在使用的租约分别管理。只淘汰空闲映射，重用时核对代际、物理页和生产者，前一个缓冲区仍等硬件锁存。重新拿锁后检查客户与代际，重试共用 250 ms 截止时间。 | [DPU 模拟](scripts/test-hes-dpu.py) 117 组场景，包括连续 513 次轮转只需三次物理段遍历、变更页和淘汰。[等待回放](scripts/test-scanout-wait.py) 78 项。 |
| [CPU 回退](display/HesFlipTimer.inc) | 仅连续排队的原生 120 Hz FP16 异步拷贝，保留本次只读映射至下一次同步调度结束。下次仍调用 XNU 的 map，由系统判定能否复用。双方都是私有 BGRA 槽且 GPU 无写入凭据时，先检查源并同步，在领取可写目标前核对上一帧释放条件。 | 136 帧同源模型只新建一次映射。另测取消、重入、换源、定时器失败、GPU 锁忙和故障。保留每次全量缓存维护和提交前复查。COST 尾部的 same_read_map 为同一映射对象的命中数。 |
| [送帧](display/HesFrameFlow.h) | WindowServer 等栅栏时短轮询后释放锁分段让出 CPU。SW27k6 在 120 Hz 下连续三次锁存间隔 12.5 至 45 ms，并观测到足够的完成延迟和栅栏等待，才允许在 96 ms 内提升已有轻负载投票。未刷入的源码另允许 45 至 90 ms 区间，要求两种等待各占至少一半。排除积压、60 Hz 回退、熄屏、启动、温度和存储异常。 | [实际内核](scripts/test-power-irq-linked.py) 7,200 帧，64 次续期。PRESSURE 统计的是投票请求，不能换算成频率或帧率。 |
| [供电](gpu/HesGxPower.h) | 按实际固件电平表向上取整并覆盖关联电源域。采用 R175t 的 GX 等待字段，要求 GPU_SET 应答、供电与配置状态都成立，写后核对。按 R175s 在亮屏恢复后给 1,600 ms 合成窗口，上限沿用 646 或 422 MHz。 | [GX 和电平表](tests/gx-power.cpp) 32,780 与 513 项。实际内核 16 组寄存器场景。未打开自主断电。 |
| [UFS](system/HesWindow.cpp) | 将批读合并思路用于 HES 双描述符，单一校验组内 28+1 至 28+28 页按实际长度发出。保留 S1 临时授权和完成撤销、缓存命中边界与尾部截断。校验表带可回退的 LRU 反查，流读优先保留下段缓存。 | 84 组变长 PRD、映射、撤销和校验故障，518 次合成窗口读取。未运行旧三卷测试。 |
| [UFS 完成队列](ufs/canoe_latency.h) | 仅中断模式浅队列且能抢占、无待处理调度时先短查。随后沿用中断睡眠、加锁重查和超时退避。 | 270,336 组主机调度判断，[ARM64 回放](scripts/test-cq-linked.py) 5,123 项，覆盖时钟停摆及中断竞争。 |
| [中断](package/HesIrqDrain.h) | ArmCpu 3c8744f 的单次入口限制适配 HES。只处理实际分派并完成 EOI、仍然挂起且已启用的电平设备中断。排除核间中断、定时器、LPI。 | 覆盖 UFS SPI 297、混合流量及 200,000 次应答上限。 |
| [亮度和唤醒](display/HesDailyIO.inc) | 处理 DCS 发出后很晚才完成、忙时重新选页、滑块覆盖旧目标和灭屏未完成即唤醒。已确认的正常换帧可在总线归属和空闲条件均满足时重试，跳过中断内长轮询。确认非零亮度后恢复触摸，超时仍有恢复出口。 | 控制器与定时器组合回放，包括丢失完成、繁忙和中途停止。 |
| [无线](daily/net_port.py) | 适配 26C5035r 的连接结果、BSSID 变更、连接 ID 和频道结构。当前连接不在扫描表时仅采用真实已授权站点，未观测到的 IE 保持空。扫描去重、连接保护期、缓存时限、熄屏减少扫网、漏事件超时和关机取消。保留 WCN7850、手动操作及 en0。 | 对实际生成的内核和用户客户端做 [Apple80211 回放](tests/wifi-ui.cpp)。WLANUI、SCAN 和 SCANWAIT 分开记录查询命中、实际扫描、取回结果与超时。 |
| [USB](usb/cb3_243.h) | 从 R175u 借用空闲退避。HES 是 DWC3 设备。配置完成且硬件持有等待下一次 SETUP 的描述符，连续 512 次空轮询后才从 1 ms 延到最多 4 ms。 | [EP0](ufs/test-ep0-restart.cpp) 等时模拟 2,400,000 次空轮询减至 600,001 次，仍做 18,750 次所有权检查。 |
| [音频](daily/audio.py) | ADSP 回应改用带截止时间的事件等待。匹配回复和 DMA 期次，保留四期 DMA。FS19 读失败可降速重查，写命令不重发。 | 16 组唤醒竞争、2,048 个有序回复和扬声器故障回放。尚需实听。 |
| [电池](daily/HesBattery.h) 与蓝牙 | QBG 真实电压单独发布，过滤占位电量。Hamilton H4 按 FIFO 可用空间批量收发，保留断线重试与流控。 | 电源管理与迟到回复、640 组固件传输、1,024 种 H4 分块和 CTS 故障。未宣称电量或配对已恢复。 |

## 复测与保留项

SW27k6 构建时启用了 `--gmem --gmu-yield`。当前暂停批量构建，保留上个实机版本和本次日志。外置 Data 沿用 M6sKO1，启动后改动仍在内存中。

同一缩放下分开测持续滚动、设置启动、静止桌面和灭屏唤醒。用 [panel-cadence.py](scripts/panel-cadence.py) 取连续窗口的实际锁存增量，配对 ASYNC、YIELD 和 PRESSURE。`--paired` 只显示编号连续且起止时间和帧数相同的 FLOW、LOAD、ASYNC 三条记录。xJ1Zsu 两段日志分别能还原 24 和 6 组。CANCEL、DBVERR、HIDSYNC 与 UFS E1 用来定位中断点。不能把不同启动或跨记录缺口的累计值直接相减。

保留 HES 单屏节拍、Goodix 与已有的触摸延时窗口。未叠加 R165 的第二套节拍。v13 只移植设备树逐项匹配的 MEMLAT 域。R171 和 R175s 的 SS3、双屏唤醒、A840 自主关电依赖不同的电源和中断状态。R174 至 R176 的 HTP、Iris 解码缓冲复用、GC08A8 和 Gunyah 仍需独立硬件链路验证。R176 的热重启心跳需要既有的保留记录区，[本机表](live-reservations.csv)只有未指定范围的 ramoops 项。没有将这些路径加入日用内核。

