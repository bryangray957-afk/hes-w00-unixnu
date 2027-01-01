# HES-W00 的 UFS 与 macOS Data

**2026-12-30 已暂停。** JAiJ4P 仅 [首启](../../private/boot-log.5fsy40y0/boot/live.txt) 成功，精确匹配 GPT 后检查了 4194433 个空白页才启用读写，首启读、写、同步均有成功记录。[再次正常启动](../../private/boot-log.5fsy40y0/resume/live.txt) 在 data_stage=0、data_status=2 时触发 offline scratch Data mount failed。尚未进入正常 APFS 挂载，现有数据完整性待确认。保留已有分区，勿重置或重试写入。后续只读版本使用临时 Data，禁用下方实验选项。

配套版本为 26C5035r、HES-W00、4 KiB 页、M6 外置底包。构建时显式指定 `--ufs-data --reuse-m6 --baldur-desktop`。普通构建仍只探测首块并用临时 Data。检查日志时应同时看 MODE 和 ACTIVE。

## 移植范围

| Baldur 源码 | HES 路径 |
| --- | --- |
| [NativeUfs](../../UniXNU-baldur/package/BaldurUfs/NativeUfs.cpp) 窗口、读写、FUA、刷新、计时 | [服务](../system/data_service.h)、[队列适配](../display/canoe_data.inc) |
| [RootCommands](../../UniXNU-baldur/package/BaldurUfs/RootCommands.h) 的 1 MiB 上限与 256 KiB PRD、BUSY 和 TASK SET FULL | [命令编码](canoe_data.h)、[MCQ](canoe_mcq.h)、[重试](../display/canoe_dispatch.inc) |
| 设备 DMA 可达性、非一致性缓存维护 | [HES S1 固定映射](canoe_data_map.h)让 16 个 256 KiB 槽和一个元数据槽独立于临时映射；[映射入口](../display/canoe_s1.inc) |
| 直读、预读、SSD 标记、校验表 LRU | [系统卷](../system/HesWindow.cpp)、[索引](../system/HesTableIndex.h)、[预读](../system/window_ahead.inc) |
| 中断唤醒和空闲节电 | [HES 的中断与定时回退](../display/canoe_io.inc)、[空闲档位](canoe_idle.h)、[负载](../display/canoe_perf.inc) |
| 直接使用增量卷、分段读写、定时写回 | [NativeRamBlock](../../upstream/drivers/RamBlock/NativeRamBlock.cpp)、[DirectDisk](../../upstream/drivers/RamBlock/DirectDisk.h)、[PersistOverlay](../../upstream/drivers/RamBlock/PersistOverlay.h)、[HES 构建](../system/build_storage.py) |

保留 HES 实机的 G5×2、MCQ 深度协商、双中断工作队列、额外轮询队列、S1、USB 共享路由和本机空闲时钟。Baldur 的 ABL 直通地址、UTRL 槽布局、异机电源寄存器、原地升级启动分区、崩溃日志和导出分区写入均不适用。未新增原始写盘接口、整盘 TRIM 或重建分区表的命令。

## 首次挂载

[准入条件](../system/data_admission.h)只接受已核对样本的 LUN 0，设备容量为 124637184 个 4096 字节块。实时读取主备 GPT，检查版本、头部和表 CRC、镜像一致性、分区名、唯一标识、边界及相互重叠。地址范围为左闭右开。

| 区域 | LBA |
| --- | --- |
| unixnu | 57510400 – 124619264 |
| 只读外置包保留区 | 62753280 – 62786048 |
| Data 标识及 128 页位图 | 120162687 – 120162816 |
| Data 页 | 120162816 – 124357120 |
| 尾部保留 | 124357120 – 124619264 |

首块为零时读取每一个块。每次最多并行 4 条 1 MiB 命令。先用非零值填充目标，避免旧缓冲区全零被误判。遇到非零或未完整读回时拒绝初始化。全零后再校验 GPT 和首块。仅允许一次带 FUA 的 4 KiB 头部写入，刷新后回读。保留 SHNGDATA 的页数、种子摘要和 CRC，并在头部保留区绑定 HES 标识、分区和位置。下次只恢复完全匹配的头部。已有其他内容、标识不匹配或底包变化时保留原数据并使用临时盘。检测到无法确认 DMA 所有权的控制器故障时会停止相关 I/O，无法保证仍能启动。

每次挂载前先导入外置底包。直接模式只把已写页存进 UFS，未改页来自只读底包。应用的 I/O 描述符仍通过 NativeRamBlock 的缓冲区，不能称整条路径零拷贝。连续 4 个读段可合并成 1 MiB。写操作按 256 KiB 段传输。允许多笔独立请求并行。部分页读改写遵循上游锁序。写回先刷新页，再提交并刷新位图。缓存打开时强制断电可能丢失上次刷新后的修改。正常关机请通过系统退出或已配对 USB 重启。

## 采集与复现

- MARK STORE RO status=5 只说明首块为空。status=0 仅表示原始 SHNGDATA 检查通过。
- MARK DATA MODE 的 result 从 0 至 9 依次表示新建、恢复、禁用、分区不符、头部不符、非零、读取失败、资源不可用、写头或刷盘失败、复读不符。
- MARK DATA ACTIVE 的 direct=1 才意味着 Data 设备已挂接到 UFS。cache=1 为延迟写回。临时盘才声明内存页释放功能。
- MARK DATA IO 的 k=0/1/2 分别为读、写、刷新。n 为命令数，pages 为传输块数，us 为请求累计时间，可重叠。max 为跨类别最长一次请求。初始化扫描单独由 CHECK 计时。
- 在项目根目录执行 `python3.14 -B hes/ufs/test-canoe-data.py`，内存模拟运行时只保留修改页。验证 S1 地址、拒绝路径、完整扫描、按页读改写、三次重新挂载、命令乱序和错误。ARM64 链接测试另查真实编码与越界拒绝。模拟结果不能替代设备冷启动。
