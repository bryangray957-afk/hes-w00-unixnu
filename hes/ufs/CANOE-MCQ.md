# HES-W00 只读 UFS 实验

实验版仅供 HES-W00，实测范围见文末。X8OWqr 仍是实机进过桌面的基线。默认构建继续使用原来的单槽读路径。启用实验需要在原桌面版构建环境里增加 HES_UFS_MCQ=1 和 HES_UFS_IDLE_OPP=1。保留 HES_STORE_PROBE=1、临时 Data 和原 30 个启动样本。没有增加磁盘写命令。

## 系统卷直读与测量

在临时 Data 版使用 `--root-stage`。Baldur 的 [hostRead4k](../../UniXNU-baldur/package/BaldurUfs/RootCommands.h#L554) 支持把数据直接送入传输目标，但[只读校验窗口](../../UniXNU-baldur/package/BaldurUfs/NativeUfs.cpp#L3072)仍有从中间缓冲到 IOMemoryDescriptor 的复制。dQNKRk 为了合并请求，优先走了后者，旧的客户端映射使用率大幅下降。

* 新的 [HesWindow](../system/HesWindow.cpp) 优先把 5 至 256 个完整请求页作为 DMA 目标。一个请求仍限于同一镜像和同一 512 页校验组。若表未缓存，独立提交表读取，与数据并行。未对齐、预读命中或小块保留原路径。预提交资源不足可回退固定缓冲。任何可能已提交的传输失败都不会触发第二次读取。
* [客户端](../display/canoe_client.inc)校验页属性、长度、地址与别名。[S1](canoe_s1.h) 从原 64 段中连续借用至多 10 段，总长度按实际页数发布，一次提交、一次确认、一次撤销。物理页无需连续。每个请求使用已有的独占内存，超过 32 页时用小索引检查重复物理页，冲突时比较完整页地址。没有为数据另建副本。无法确认撤销时保留固定页，阻止内核重新使用。
* [RootRead](canoe_root.h) 仍只产生 READ(10)，每个请求最多 4 段，每段最多 256 KiB。完成后保持页固定，校验通过才调用描述符的 complete。摘要错误时整段清零，返回 I/O 错误。[RootVerify](../system/root_verify.h) 在有 Arm SHA2 且首次与普通校验一致后使用内核已有的 SHA256 压缩例程，分别验证 4 KiB 读页和 16 KiB 摘要表。此步骤仍在 CPU 上执行。
* `MARK ROOT DMA` 依次记录十六进制的完成数、页数、超过 224 KiB 次数、等待 tick 和准备加撤销 tick，19.2 MHz。最后两项是并发请求的累计耗时，包含阻塞，不是 CPU 占用时间。`MARK ROOT READ` 仍只代表常驻缓冲路径。两类均不计其它小读和命中。用 `python3.14 -B hes/scripts/desktop-watchdog.py 采集目录 --meter` 分开看，不要混为总吞吐。
* [模拟 MCQ、S1 和客户端](test-canoe-root.py)覆盖 5 至 256 页的所有长度、64 段饱和、碎片页、未提交回退和不确定完成。[实际读循环](../system/test-window-tail.inc)检查校验失败整段清零和直读的 writeBytes 调用数为零。[内核命令回放](../scripts/test-ufs-linked.py)检查三个只读镜像及 Data 边界。实机是否使用直读须看上述标记。

## Sjmv2a 实测

同一次启动的三个完整只读测试。`python3.14 -B hes/scripts/desktop-watchdog.py private/boot-log.m2ur4o2g/{boot,meter} --meter` 以平板计时和 UFS 实际读页计算十进制 MB/s，含预读、校验表和同期后台读取。每段有 13 条连续记录，首读量约为文件的 1.04–1.07 倍。缺序号、未读满或缓存占比较大的后续片段不作带宽对比。

| 开机后 | 1 × 64 MiB | 4 × 48 MiB | 7 × 40 MiB | 七路用时 | 七路直读次数 | 等待 / 准备回收 / 校验累计 ms |
|---|---:|---:|---:|---:|---:|---:|
| [128 秒](../../private/boot-log.m2ur4o2g/boot/live.txt#L1090) | 379.41 | 502.21 | 476.76 | 645.01 ms | 741 | 479.61 / 566.65 / 319.27 |
| [179 秒](../../private/boot-log.m2ur4o2g/boot/live.txt#L2042) | 330.82 | 528.04 | 389.03 | 786.33 ms | 714 | 434.70 / 551.95 / 271.85 |
| [1089 秒](../../private/boot-log.m2ur4o2g/meter/live.txt#L818) | 514.52 | 1262.71 | 1274.68 | 240.29 ms | 721 | 417.82 / 597.99 / 209.61 |

[七路 39–40](../../private/boot-log.m2ur4o2g/meter/live.txt#L905) 读 306.287 MB，随后重读仅 0.188 MB。单路与四路重读各自不足 0.12 MB。七路 S1 全局锁累计值依次为 282.57、278.24、394.06 ms，分布在并行任务中。直读任务等设备和准备回收两段累计时长除以整段耗时约为 1.62、1.25、4.23。该值用来比较工作重叠程度，不能当作设备队列深度或 CPU 占用率。

[第一轮](../../private/boot-log.m2ur4o2g/boot/live.txt#L1225)和[第三轮](../../private/boot-log.m2ur4o2g/meter/live.txt#L951)都有前台读升档记录。第三轮可用内存更少，吞吐却更高。早期有 [媒体分析](../../private/boot-log.m2ur4o2g/boot/live.txt#L2669)、[符号缓存](../../private/boot-log.m2ur4o2g/boot/live.txt#L3710)等后台逻辑写入，未证明某一项是唯一原因。保护 [S1 映射与故障检查](../../private/boot-log.m2ur4o2g/boot/live.txt#L4226)、完整性校验和临时 Data。

## CCHGRs 实测

2026-12-30 [日志](../../private/boot-log.w1kj3b7b/boot/live.txt#L1897)中首读与复读序号 5–16 完整。用 `python3.14 -B hes/scripts/desktop-watchdog.py private/boot-log.w1kj3b7b/boot --meter` 复算。单位为设备物理页计数对应的 MB/s，时间用设备时钟。可能包括同期后台读。

| 负载 | orMBZA 首读 | CCHGRs 首读 | CCHGRs 复读耗时 |
|---|---:|---:|---:|
| 1 × 64 MiB | 501.28 | 347.07 | 114 ms |
| 4 × 48 MiB | 681.81 | 452.16 | 243 ms |
| 7 × 40 MiB | 713.39 | 448.25 | 241 ms |

7 路首读共 306.418 MB，历时 683.586 ms。721 笔直读合计 286.99 MiB，平均每笔 407.6 KiB。S1 全局锁累计 311.92 ms、准备与回收 596.61 ms、校验 314.64 ms，前版为 489.35、749.56、294.17 ms。多路会重叠，不可叠加或直接从耗时相减。单看锁竞争无法解释这次回退。三组复读各自物理读不到 0.7 MB，也比上一版慢。不能据此推断 UFS 硬件带宽上限。[结束记录](../../private/boot-log.w1kj3b7b/boot/live.txt#L3612)仍为临时 Data，持久写页、同步和 I/O 错误计数均为零。

## 前台连续读

[上次触摸与进程启动](../../private/boot-log.w1kj3b7b/boot/live.txt#L2209)分别在 184.845 和 185.573 秒，首读起点约 189.924 秒。短时交互升频可能已结束，且合并后命令数很低。按 [DMA 读页计数](canoe_perf.h)补充持续负载识别，沿用现有采样线程。只在亮屏桌面近期有输入或已匹配的进程启动、有温控余量且实读达到阈值时使用。停读 48 ms 后撤销，连续最长 1200 ms，随后冷却 400 ms。保留温控与合成降频优先级。`MARK ROOT RATE` 记录触发次数及实际提高的 CPU 域请求数，缓存复读不按文件字节数投票。

## 读请求跨组与双向合并

* [HesWindow](../system/HesWindow.cpp) 只在同一笔已通过边界检查的请求需要两组、两组均未缓存且有两个以上缓存槽时，把两张 16 KiB 摘要表合为一次 32 KiB 读取。结束位置正好在边界、下一张已缓存或只有一个槽时仍只读一张。宽槽不足、尚未提交时才尝试小槽。已提交的 DMA 失败不重发。
* 两张表分别与固定摘要比对，两者都通过才在锁内发布。第二张损坏时报告第二张的地址，直达客户端的本次 DMA 区间清零。数据仍按 512 页分组，每条 READ(10) 最多 256 页。没有跨镜像预读，也不向持久 Data 写入。`python3.14 -B hes/system/test_window_io.py --synthetic-tail` 覆盖两种索引方式、直读和回退，共 1,370 次完成。
* [S1](../display/canoe_s1.inc) 现在允许安装映射的一方顺带批量撤销已完成的租约。设备未确认完成的租约不参加撤销。先前仅在撤销时顺带安装。新租约在旧地址仍保留时分配，避免同一批重用地址。每个请求独立确认，保留同步、故障隔离和页校验。[并发覆盖](test-canoe-root-batch.py)包含安装先取锁与释放先取锁两种顺序。

## orMBZA 实测

[三次一致性探测通过](../../private/boot-log.gg_s038_/boot/live.txt#L29)，[4 KiB 和 16 KiB 校验仍在运行](../../private/boot-log.gg_s038_/boot/live.txt#L7)。[探测](canoe_snoop.h)只在独占、已固定的普通可写缓存页上进行，用同一校验通过的块和反码脏页比对 DMA 后及失效后的内容。通过后，[系统卷直读](../display/canoe_client.inc)仅对有合格映射的目标页省去两次逐行缓存操作，保留同步屏障和摘要校验。遇到不一致会关掉此路径，失效后重验，仍失败则整段清零并报错。其他缓冲保留原缓存操作。

[S1](../display/canoe_s1.inc)把已就绪且地址独立的映射请求合并发布，也能与前一批撤销一起发布。每次最多接纳四个，无额外等待。[第 47104 次回复](../../private/boot-log.gg_s038_/boot/live.txt#L2683)时，单独发布 44870 次，随撤销处理 1008 次，随其他映射处理 1226 次，共省去 2234 次发布。映射撤销仍在归还目标页前确认。

[一次连续的 13 次查询](../../private/boot-log.gg_s038_/boot/live.txt#L2294)用平板时钟和设备页计数，速度为十进制 MB/s。读的是同一套系统文件，含其他进程同期读盘，不能当作裸盘峰值。

| 首读 | CebX6e | orMBZA | 本次秒数 | DMA 直读次数 / 平均 KiB | 并发累计等锁 / 同步 / 校验映射 / 校验内容（ms） |
| --- | ---: | ---: | ---: | ---: | ---: |
| 1 × 64 MiB | 312.92 | 501.28 | 0.141457 | 169 / 394.6 | 59.55 / 31.23 / 28.31 / 45.41 |
| 4 × 48 MiB | 604.45 | 681.81 | 0.307194 | 505 / 397.8 | 312.45 / 82.81 / 68.45 / 203.75 |
| 7 × 40 MiB | 511.52 | 713.39 | 0.429617 | 730 / 402.9 | 489.35 / 123.04 / 99.27 / 294.17 |

并发计时可重叠，不能把各列相加或当作 CPU 时间。七路准备和回收共 749.56 ms，其中有大量等锁。复读分别只有 0.242、0.750、0.426 MB 物理流量。使用 `python3.14 -B hes/scripts/desktop-watchdog.py private/boot-log.gg_s038_/boot --meter` 查看完整区间。

## CebX6e 实测

[首读记录](../../private/boot-log.w_g5t69u/boot/live.txt#L1473)覆盖全部 13 次查询。1 / 4 / 7 路物理首读分别为 70.525 / 209.060 / 306.016 MB，耗时 0.225379 / 0.345866 / 0.598248 秒。复读分别只触发 0.381 / 0.872 / 0.188 MB 物理读取。[开机累计](../../private/boot-log.w_g5t69u/boot/live.txt#L4041)直读 47104 次、554806 页，平均 47.11 KiB，1742 次大于 224 KiB。每次等待平均 679.72 微秒，准备与回收平均 864.81 微秒。开机累计包含大量小页读取，不能据此推算测速时的请求长度。

## dQNKRk 实测

2026-12-30 15:06（UTC+8）使用临时 Data 的首次实测，双向 G5 × 2。设备报告 [persist_state=0](../../private/boot-log.kp3j4zk8/boot/live.txt#L13)，写入、同步、I/O 错误均为零，首块只读检查正常。用户已运行一次只读测速，未要求重跑。日志里的最后两片未完成事件属于采集结束时的 DAILY SHARED。

* [常驻缓冲统计](../../private/boot-log.kp3j4zk8/boot/live.txt#L4969)累计 61440 次、654517 页，每次 42.61 KiB，只有 1787 次超过 224 KiB。最后一次 S1 统计为 8 次映射、8 次释放，同步合计 3004 微秒。旧临时版 z3oL13 同项为 11542 次和 2512215 微秒。时长与操作不同，不能将差值当作端到端节省的时间。
* 原始 EP0 计数 32510 到 32681 增加了 141340 页，主机两次收到数据相隔约 1.23 秒。5 秒汇总把空闲也算了进去。测速第 [6 次](../../private/boot-log.kp3j4zk8/boot/live.txt#L3002) 与 [14 次](../../private/boot-log.kp3j4zk8/boot/live.txt#L3019)查询分别是 5375660989 与 5395491856 设备 tick，19.2 MHz，页计数 916537 到 1042616，期间合计 516.420 MB / 1.032858 秒，约 500 MB/s。计入了脚本间隔、后台读取和可能的复读，不能拆成单、四、七路的首读值。此期间只有 6 次补充的 S1 动态映射。
* 采集到的帧记录序号连续，普通关键记录有缺号。下版将有速率限制的 METER2 与 ROOT READ 分到现有帧记录队列，保留 3:1 轮转。在主机重放时仍拒绝将不连续的查询当作完整测速。
* 旧记录的 E2/E3/E7 显示字段见下。可用 `python3.14 -B hes/scripts/desktop-watchdog.py private/boot-log.kp3j4zk8/boot --meter` 查看设备计数。上版和本版均有 `rsc_error=12`，带宽投票尚无可靠的读回确认。

## 系统卷合并读取（dQNKRk）

2026-12-30 [JAiJ4P 首次启动](../../private/boot-log.5fsy40y0/boot/live.txt) 链路双向 G5×2。初始化前全零检查 4194433 × 4096 字节共 7769 ms，约 2.06 GiB/s。该数字只覆盖当时的大段顺序读与零检查。桌面交互阶段 E7 累计约 18 KiB/调度批次，最后一次 22.22 KiB/批次。E2、E3 和 E7 的批次均包含 Data 工作，页数只计系统卷和校验表。每批可能提交多条 UFS 命令，另见 E8。整段持续时间包含空闲，不能直接与安卓连续读比较。

日用构建加 `--root-stage`，与 `--ufs-data` 互斥。仅在三段只读系统镜像内部使用 [RootRead](canoe_root.h)，16 个常驻 256 KiB 区，每条 READ(10) 最多四个 PRD，合并上限 1 MiB，禁止跨越 512 页校验组。已有摘要命中、至少 5 页、对齐、无预读命中才借用。数据逐页校验后复制到请求方，仍有一次 CPU 拷贝。提交前资源不够沿用原路径，提交后错误直接失败。常驻映射和临时 Data 不写 unixnu。MARK ROOT READ 中 wait_us 含排队、命令和唤醒，inv_us 是 CPU 失效处理，wide 是超过 56 页的命令次数。并发等待时间重叠，评估读取吞吐时用同一组请求的墙钟时间。

## 初版双队列（历史记录）

[核心](canoe_mcq.h)在只读头探测结束后检查 UFSHCI 4.0、MCQCAP、固件交接和队列状态。只接受 QCFGPTR 解码结果 0x1000、0x2000 或 0x1c000，实际值待测。按原厂 DTB 映射 0x1da5000 操作寄存器，队列间隔 256 字节。每个 SQ、CQ 各 4 个表项，当前每队列限制一个在途标签。64 KiB 预留内存中，第 0 页放两组描述符和环形队列，第 1 至 14 页放数据，第 15 页保留给退出记录。超过 7 页的请求拆成 7 页与余下部分并行提交，独立的上层请求仍由 diskLock 串行处理。拆分会增加物理命令数，性能需实测。

门铃前复核命令、数据范围及 DMA 路由。完成时检查 CQ 指针、描述符、OCS、UPIU 和每页原有摘要。控制器修改前不符合条件则保留单槽路径。修改后状态异常停止读并保留 DMA 区，禁止强行切回旧队列。

## 中断和时钟

[XNU 适配](../display/canoe_io.inc)继续使用 SPI 297 原有独占对象。回调屏蔽中断并调度唤醒，队列所有者复核完成项。首次等待最多 2 ms，累计 3 次等待未观察到中断则回退轮询。不会把中断次数当成已完成命令数。

[空闲策略](canoe_idle.h)在 2 秒无新请求后核对排空状态，原时钟匹配 403 MHz 时尝试进入 Hibern8，再按原厂 AXI、ICE、UniPro 时钟表切到 100 MHz。唤醒时恢复原寄存器并核对，然后退出 Hibern8。该策略没有降低电压或总线投票，没有调整 G5×2 齿轮。厂商固件、共享时钟和电源域的实时状态仍需实机验证。异常可能导致无法挂载、卡住或重启。

## 验证与日志

- 运行 bash hes/ufs/test.sh，以及 python3 -B 分别运行 check_canoe_stock.py、check_canoe_irq.py、check_batch_entry.py 和 ../scripts/test-boot-events.py。原厂核对脚本固定使用本机 stock-117 模块布局。
- E8 的 UFS MCQ 行里，attempted 表示已尝试，active 表示已切换。commands 为成功完成的队列命令，pairs 为双队列提交次数。irqs、missed、idle_cycles 分别为中断、等待未见中断、完整休眠恢复次数。timer 仅表示已分配计时器。opp_disabled 表示时钟状态不匹配。mcq_error 和 storage_fault 非零时不能认为验证成功。
- E2、E3、E7 仍按上层批次计数。E8 每 128 次 USB 回复中占一个普通状态位置，不增加主机请求。跨计数器采样不保证同一时刻。
- 参考 [Linux MCQ](https://codebrowser.dev/linux/linux/drivers/ufs/core/ufs-mcq.c.html) 和 [高通 UFS](https://codebrowser.dev/linux/linux/drivers/ufs/host/ufs-qcom.c.html)。寄存器范围与 OPP 以 HES 原厂设备树和模块为准。

## HES-W00 实测记录

SlEY70 已实测，配置表偏移 0x1c000。该版每批四次完整清点。Y7ZYkD 改为提交前、完成后各清点一次，准备与确认阶段仍检查实时归属和环形队列。两版在 loginwindow 首次出现时累计平均每批分别为 6.253 和 3.431 ms。Y7ZYkD 在首次观察到 Finder 和 Dock 都启动时约 602 秒，每批 GR0 清点 2.786 ms，其余 0.620 ms。用户看到菜单栏，但未看到 Dock。计时从 fastboot 断开算起，事件存在采集延迟。E8 尚未观测到完整空闲调频周期。原表述中的未实测状态仅限最初构建阶段。

[时序对照](../../private/boot-log.TimAzz/performance.txt) 和 [桌面记录](../../private/boot-log.TimAzz/desktop-timeline.txt)。按首次 E2 至两进程都出现那一批的物理页数差和主机时间差，X8OWqr 与 Y7ZYkD 分别约 5.01 和 5.31 MiB/s。含预读与摘要表，不能作为纯顺序吞吐或原厂对照。E3、E7、E8 分开发送，计数器采样点不同。

## HES 原厂启动策略和连续读取

运行 `python3 -B hes/ufs/check_canoe_stock.py` 核对 stock-117 的启动脚本、模块绑定和外部调用。两个设备树均为 UFS SID 0x60、fastmap。init.qcom.rc 在 early-init 关闭调频、门控和自动 Hibern8。init.qti.kernel.rc 将 dm-0 到 dm-2 的预读从启动时 2048 KiB 调到启动后 512 KiB。脚本只代表配置意图。HES 的 56 KiB DMA 窗口保持不变，观察到 Dock 活动才启动空闲定时器。

`HES_UFS_PIN_ROUTES=1` 仅适用于只读 MCQ 实验。在 diskLock 下，首次读取、USB 状态变更和休眠恢复后完整核对路由。连续读取的 DMA 边界只读全局故障状态，不再轮询 SMR/S2CR。保留上下文、队列和命令边界检查以及只读镜像摘要。假定其他执行环境不会在锁外重写路由。若假定失效且没有硬件故障，直到下一次完整核对前可能无法发现变化。默认构建仍每批全扫。

E8 高两位 0xc0 表示已复用路由，历史版本 0x80 和 0x40 分别表示活跃路由检查和分组巡检。在 USB 开启的模拟连续 160 次检查中，GR0 audit 读取次数从 21600 降到 294（首次 135，之后每次 1）。不含 heldCurrent 和控制器访问，不能据此推算实机吞吐。

## 2Di7AS 测试状态与清理

[发布目录](../../private/ufs-active.2Di7AS/release/) 含测试镜像、原厂恢复镜像、SHA256SUMS 和预检记录。镜像通过离线预检，已单次刷入 boot_a，见下方实测。重新构建可在仓库根目录运行 `bash private/ufs-active.2Di7AS/pin.sh`。中间目录已清理，完整预检需要重新构建。

[GN5KNX 基线](../../private/boot-log.rGSgoX/performance.txt) 的最后有效统计为 242.5 秒，混合读取 5.45 MiB/s，每批 3.448 ms，路由检查占 82.06%。该次未采到 Finder 和 Dock 启动事件。下一次比较同一启动阶段的 pinned_routes、route、mean_ms、physical_MiB/s 和错误计数。尚未确认 Dock 是否可见和长时间稳定性。

后续构建结束核验发布目录摘要，保留可恢复镜像、当前候选版本、构建参数及诊断记录。清除本轮临时测试程序、已淘汰的未刷写试验版本和中间打包目录，保留历史实测版本及原厂输入。

### 2Di7AS 实机结果

[三次启动对照](../../private/boot-log.vjSza1/performance.txt) 和 [本次显示记录](../../private/boot-log.vjSza1/desktop-timeline.txt)。以 fastboot 断开为零点，主机首次收到累计标志的时间可能滞后。日志队列有丢弃。进程启动标志不保证用户已看到桌面。

| 首次收到标志 | Y7ZYkD | 2Di7AS |
| --- | ---: | ---: |
| WindowServer | 112.5 s | 74.8 s |
| loginwindow | 122.3 s | 74.8 s |
| 表面传输与换帧回收 | 239.5 s | 288.4 s |
| GPU 提交 | 347.1 s | 311.7 s |
| Finder 和 Dock 均启动 | 602.1 s | 321.1 s |

两版均为双向 G5 × 2。到两个进程均启动时，平均每批服务时间从 3.404 降到 0.518 ms。首帧变晚 48.9 s。第 224.7 至 247.1 秒，E7 差值仅 16 批，约 0.2 MiB，驱动服务时间约 13 ms。此计时不含锁前排队、复制交付和上层摘要校验。后段连续活跃窗口约 41 至 42 MiB/s，不能代替顺序跑分。

下一步优先记录 WindowServer 首次申请显示缓冲、首次提交和首次完成的设备时间，分离登录、图形和 USB 排队延迟。另计磁盘锁等待和校验、复制开销。当前每批最多 56 KiB、两个队列各一个在途标签，持有磁盘锁直至完成，尚未实现跨请求并发和直接映射上层缓冲。原厂脚本的 2 MiB 是逻辑盘预读窗口，不能直接当作单次 DMA 长度。没有同机原厂同负载对照数据。

## 1UrbQ3 静默启动与并发读（离线验证）

在仓库根目录执行 `bash hes/build-quiet-desktop.sh` 可重建。[发布目录](../../private/ufs-active.1UrbQ3/release/) 包含新版、原始 boot_a 和 SHA256SUMS。自动登录开启，Data 仍为临时。未刷机，尚无本版实测。

- IOKit 最多四个异步工作项，队满可同步处理。调度器把两个独立读请求配对提交至 SQ0、SQ1。每队列仍仅一个在途命令，控制器提交、等待完成和 USB 切换仍受 diskLock 保护。没有实现每个队列独立回收。
- UEFI 优先预留 512 KiB，空间不足回退 64 KiB。宽模式每条命令最多 28 个 4 KiB 页，即 112 KiB，配对合计最多 224 KiB。回退时保留旧的 56 KiB 路径。
- 四块可借用的 DMA 缓冲区沿用固件 CB0 映射。完全未命中时直接就地校验，省去一次中转。缓存拼接、缓存写入和向 IOMemoryDescriptor 交付仍有复制。直接映射任意调用方内存还缺少动态 IOMMU 映射、失效和生命周期管理。
- 宽模式上层单次读取上限由 1 MiB 提高到 2 MiB。连续小读按访问位置扩展，每次最多取 112 KiB，受 512 页摘要组边界限制。这里没有实现原厂 2 MiB 异步预读窗口。离线连续读取 96 个 4 KiB 页，预热后数据批次从 7 减到 4，不能据此推算开机时间。
- 关闭常规引导文字、早期色标、蓝色调试层和重复 GPU 探测。面板测试帧改为一次 GOP 交接。固件自身和异常信息仍可能显示，首帧前可能黑屏，不保证出现苹果标志。

### 下一次实测

保持同机、相同启动条件，用 2Di7AS 的主机首次收包时间作对照。首个表面传输为 288.4 秒，Finder 和 Dock 进程均启动为 321.1 秒，另需观察屏幕上 Dock 是否可见。

1. EB 的 wide_pages 为 28 表示宽模式，0 表示回退。检查 wide_batches、paired_reads 和 pool_full 的增量，判断请求能否配对、缓冲是否耗尽。
2. EA 的 ws_ok_ms、ws_error_ms、surface_ms、retired_ms 取自设备计时器。比较首次成功申请、表面传输、换帧回收之间的间隔。不要与主机收包时间直接相减。gpu_submitted 还可能来自其他进程。
3. lock_ms 和 copy_ms 是累计磁盘锁等待和回退缓冲复制时间，不含缓存等待、摘要校验和最终交付。结合 E7 观察首帧前磁盘空闲区间，避免将整段等待归因于 UFS。

## oklm1W 双环乱序完成（离线验证）

[发布目录](../../private/ufs-active.oklm1W/release/) 由 `bash hes/build-quiet-desktop.sh` 构建。新镜像 SHA256 为 `556c86053698c2a8e5f8365a3169361f1847e470bba24dc37b52e65630bfb65c`。未刷入。保持临时 Data、自动登录、静默启动。此次只改宽模式队列，64 KiB 回退、单次预读上限及 DMA 映射沿用上版。

- [原厂模块检查](check_canoe_stock.py)确认 stock-117 的 ESI 处理使用 ufshcd_mcq_write_cqis 与 ufshcd_mcq_poll_cqe_lock。参考 [Linux MCQ](https://codebrowser.dev/linux/linux/drivers/ufs/core/ufs-mcq.c.html) 分开处理主机排队和设备活动命令数。现有资料没有给出本机 LU 实际队列深度。保留 MAC 编码 1，即最多向设备同时发出两条命令。
- 两个 SQ 各允许两个在途请求。四个独立标签分别使用第 0 页偏移 512、1536、2560、3584 的 UCD。每个 CQ 独立推进，按描述符地址找标签、比对队列归属和响应，再唤醒调用者。调用者交付完才释放槽位。单次控制器占用最多提交 16 条，随后排空并释放 diskLock，给共享 USB 路由、摘要表和电源操作让出机会。
- 硬件队列可重叠运行。单个工作线程仍在 diskLock 内等待并回收完成项，首次等待可用 SPI 297，随后轮询。尚未采用原厂每队列独立中断和 CPU 分发。全局锁、单流顺序请求和设备侧深度均可能限制收益。
- EB 新增 queue_peak（主机已提交且尚未回收的峰值，0 至 4）和 refills_mod（有旧请求未完成时再次补位的累计次数，按 2^20 取模）。wide_batches 现按成功排空的一轮计数，paired_reads 为对侧队列较深时补入的命令数，不能直接与前版按批计算吞吐。对照 E8 commands、storage_fault、EA surface_ms 和实际桌面。峰值 4 不代表设备同时执行四条命令。
- 通过 bash hes/ufs/test.sh、test-canoe-dispatch.py、check_canoe_irq.py、check_batch_entry.py、test_async_window.py、test-boot-events.py 和镜像预检。模拟覆盖 100 次命令乱序回收、合并完成、环回绕、持续补位、超时、错误标签和故障唤醒。实际中断、缓存一致性和启动收益仍待验证。

## r0Eigp 动态深度、双队列工作线程及条件式 ESI

[发布目录](../../private/ufs-active.r0Eigp/release/) 内的 boot_a 镜像 SHA256 为 `9b0317a04ff8a5039206295bb0b3db5a7cadb02c6c23aec00fdfae1ebff657a3`。仅 HES-W00，静默启动，临时 Data，自动登录。离线构建和模拟已验证，尚未上机。重建用 `bash hes/build-quiet-desktop.sh`，须保留 [ArmCpu 修改](../../upstream/drivers/ArmCpu/ArmCpu.cpp)。

- 512 KiB 模式读取设备描述符前 36 字节和 LU0 描述符前 28 字节，取偏移 0x21 和 0x06 的深度，按非零限制和四个独立 DMA 槽位配置 MAC。两值均为零沿用 2。字段语义参考 [Linux UFS 定义](https://github.com/torvalds/linux/blob/v6.12/include/ufs/ufs.h) 与 [MCQ 配置](https://codebrowser.dev/linux/linux/drivers/ufs/core/ufs-mcq.c.html)。两个 SQ 各最多两个标签。设备深度大于 4 时仍受主机缓冲限制。描述符命令失败或返回内容无效可能阻止挂载。
- 两个队列分别在 kernel-high 和可并发的 kernel 线程组运行。第二个读请求可在首个门铃后启动另一个工作线程。队列各自推进 SQ/CQ 和处理完成，按共享门锁领取槽位。等待硬件期间释放 diskLock，USB 路由、休眠、传统读取与摘要表等独占路径仍须等待两个队列退出。每线程每轮最多 8 条。线程由 XNU 调度，允许迁核。
- 两份本机 DTB 均给出 ITS 0x17040000、设备号 0x60 和前两个亲和目标 4、5。参考 [GICv3 ITS 命令](https://codebrowser.dev/linux/linux/drivers/irqchip/irq-gic-v3-its.c.html) 和 [高通 ESI](https://codebrowser.dev/linux/linux/drivers/ufs/host/ufs-qcom.c.html)。仅在宽模式、CPU 在线、ITS 空闲且没有已启用的 LPI 表等条件下建立专用表。预留 448 KiB 至重启，事件 0 和 1 映射到 LPI 8192 和 8193。先发送 ITS INT 检验实际目标，再尝试对并发读启用 ESI。SPI 297 保留给兼容路径。ITS 忙、资源不足或自测未通过时继续使用 SPI。累计三次等待超时且 CQ 已推进时优先从 ESI 降至 SPI，再从 SPI 降至轮询。控制器错误、MMIO 异常和路由错误不保证可回退。
- 新增 EC 数据包。device_depth、lu_depth 和 mac_depth 是描述符及选定上限。cq0、cq1 统计分队列完成数，irq0、irq1 统计分发唤醒。cpu_mask0、cpu_mask1 是工作线程入口累计 CPU 位图，不能单独证明同时执行。its_stage 依次为 0 未尝试、1 控制器、2 CPU 帧、3 分配、4 基址、5 重分发器、6 测试中断、7 双路测试送达。esi_ready 是配置状态。仅当 esi0、esi1 两个 24 位计数都增长，且 CQ 正常推进、E8 无故障时，才有两路硬件完成通知的实机证据。EB 的 paired_reads 在双线程模式下按有第二队列完成且峰值至少 2 的轮次计数。
- 局限与风险。依赖继承的 CB0 总线访问、ITS 与重分发器可访问，以及运行期间目标 CPU 未丢失 LPI 配置。未实现跨深睡的 ITS 恢复或与其他 MSI 客户端共享表。测试 INT 验证 ITS 到 CPU 的路径，不能验证 UFS 到翻译器的写入。实机可能无法挂载、卡死、黑屏或重启。数据卷仍临时，不增加 UFS 介质写命令。没有新增刷写授权。
- 验证用 `bash hes/ufs/test.sh`，再用 python3 -B 执行本目录 check_canoe_stock.py、check_canoe_irq.py、test-canoe-parallel.py、test-canoe-dispatch.py、check_batch_entry.py 和 ../scripts/test-boot-events.py。覆盖 81 组深度、两种 ITS 目标编码、忙碌控制器、分路与延迟中断、SPI 回退、196 个并发成功读取、迟到的第二个请求、USB 排他和故障唤醒。首帧和桌面耗时待与同机日志对比。

## prlLhP 单请求并发读取

[发布目录](../../private/ufs-active.prlLhP/release/) 的 boot_a 镜像 SHA256 为 `28343b30629584e621837e30bd1ccebdb31e2db454b5c873ef2146173ce6b83c`。沿用 r0Eigp 的静默启动、临时 Data、动态深度、条件式 ESI 与回退策略，尚未实机验证。使用同一构建脚本。

- 在 [HesWindow](../system/HesWindow.cpp) 将提交和等待分开。宽模式下摘要表缺失时先提交 16 KiB 表读取，再发数据请求。表和数据都验证成功才交付。没有可用槽时沿用同步读取。E7 的 hesTableReads 也计入宽模式完成的表请求。
- 已缓存摘要的连续大读可在本次数据返回前，提前排入下一段完整的 112 KiB。只在本次请求和同一摘要组范围内工作，跳过已缓存区间。首段校验、交付或后续读取失败时回收未完成请求。2 MiB 对齐读取包含 18 个完整段及 32 KiB 尾段，模拟中有 17 次相邻完整段重叠提交。没有实现跨请求的 2 MiB 预测预读。
- 离线验证通过宽模式 23,112 次、兼容模式 68,946 次模拟回调。覆盖未对齐、缓存淘汰、短写、摘要与数据错误和队列饱和。并发测试增加 32 对摘要和数据反序交付、128 次排空重启。模拟器每轮只派发一次主线程，原测试偶发超时，现将迟到请求控制在同一轮并单测跨轮重启。
- 实机关注 EC 两个 CQ 是否都推进、EB 队列峰值和槽位耗尽次数，结合 E7 读量、EA 首帧及 Dock 可见时间对比。重叠提交次数不能直接换算成吞吐量或启动提速。新镜像与原始镜像均通过 SHA256 校验。

## uRQvHL 自适应跨请求预读

[发布目录](../../private/ufs-active.uRQvHL/release/)。仅 HES-W00，沿用 prlLhP 的静默启动、自动登录、临时 Data、双队列与条件式 ESI。首次实机启动仍有挂载失败、黑屏、停机或重启风险。编译入口为 `bash hes/build-quiet-desktop.sh`。

- [后台预读](../system/window_ahead.inc) 复用每卷现有的 32 个缓存槽，未另分配 2 MiB 缓存。只在宽模式和缓存分配充足时启用。每卷跟踪一个连续访问位置，至少连续三个对齐请求且累计 16 页后启动。累计读取 16、64、128、256 页时，目标分别为 56、112、224、512 页，最大 2 MiB。实际覆盖取决于空闲带宽和缓存碎片。
- 所有卷共享一个低优先级后台任务，每次仅借用一个 DMA 槽。存在排队请求或空闲槽少于三个时让出，每次传输最多 28 页。跳读、非对齐请求或停止服务会终止后续投递，已经提交的读取回收后再退出。不会跨卷，每个命令止于摘要组边界。后台填入的数据仍在前台按页校验后交付。
- ED 的 ahead_jobs 记录任务执行次数，ahead_read、ahead_saved、ahead_used 分别为读取、存入缓存、首次被前台取用且成功交付的页数。按每次填充计数，重复命中不累加。ahead_busy 为让出次数，ahead_discard 为已读但未发布的页数，ahead_errors 为等待失败次数。分时段比较时考虑上一时段已缓存的页。E3 的总预读页数已包含后台读取。
- 离线测试命令为 `CHECK_WIDE=1 CHECK_AHEAD=1 CHECK_TABLES=1 CHECK_EVICTION=1 python3 -B hes/system/test_window_io.py`。宽模式 23,229 次、兼容模式 68,946 次回调。三卷各自连续读取 1 MiB 后，原前台缓存已覆盖后续 20 页，后台补齐 492 页。模拟主动等预读任务完成后再消费这 2 MiB，数据命令为零，跨组摘要读取一次。此场景检验覆盖和正确性，不能推断实机启动速度。另覆盖队列拥塞、跳读取消、损坏页、卷末、离线与引用释放。

## uRQvHL 实机与桌面显示

- [刷写记录](../../private/boot-log.YVO5JH/flash.log)确认 boot_a 写入成功，激活 A 槽后剩余重试 7 次。fastboot 附带的 super 读取请求不受支持。未写入 super。
- [启动事件](../../private/boot-log.YVO5JH/events.txt)在采集计时 106.444 秒时断开。已观察到挂载成功、G5×2 双向链路、设备深度 64，采样时 wide_pages 和 ahead_jobs 均为 0。不能把设备深度当成实测并发数。用户照片确认 Finder 菜单和桌面图标已出现，左上角 Location 组件被水平截断，底部未见 Dock。缺少桌面期 USB 数据，无法据此断定 Dock 退出或 GPU 挂起。
- 拍到的引导菜单停在 1 秒，右下角绿色标记由 DarwinBoot 在跳转前写入。静默显示交接沿用旧画面。后续静默版在有效默认项倒计时前直接返回该项，去掉绿色标记，保留异常返回菜单。首帧前可能空白。
- 将宽队列启动移至存储探测结果发布、磁盘锁释放之后，工作线程准备就绪再发布。下一次需核对 wide_pages、两个 CQ、ITS 和 ahead_jobs 是否实际推进。

### 渲染排查

[早期样本](../../private/boot-log.7bU3cC/live.txt)第 64 帧出现 GOP timeout，目标 9、完成 8，SRC pending 后执行复制。这是历史风险，无法证明本次照片的原因。[等待逻辑](../display/scanout_sync.h)和[表面查询](../display/surface_probe.inc)在原有等待超时后查询当前表面，仅对已知且无 fallback 标志的写入目标额外等待最多约 24 ms。目标固定，后续提交不延长等待。仍超时则沿用原复制路径，可能仍有不完整帧。首次成功和超时分别记录 MARK WRITER ready 和 timeout。下一次需对照连续画面、Dock 进程和这些事件判断是否改善。

[8GMput 离线版](../../private/ufs-active.8GMput/release/)已通过成品预检、镜像摘要、显示交接、表面查询和 28 项 DPU 模拟测试。已清理本轮打包中间目录，尚未刷入。

### 8GMput 首次刷写

[实机记录](../../private/boot-log.tQBfZu/flash.log)确认设备 canoe，USB 反复重新枚举后恢复稳定。仅写入 boot_a，A 槽重试从 0 恢复至 7 并重启一次。fastboot 附带的 super 读取不受支持，未写入该分区。用户观察到黑底进度条。重启后约两分钟内[USB 采集](../../private/boot-log.tQBfZu/live.txt)未重新枚举，尚无数据判断宽队列启动、挂载或桌面渲染结果。

用户后续确认 8GMput 进入桌面，壁纸先黑后恢复，菜单和图标也有缺块或闪烁。采集第 431 秒再次枚举 fastboot，查询 A 槽剩余重试 0。中间未捕获系统 USB 事件，不能据此推断是系统自行重启或某个驱动崩溃。已停止本轮采集。

### 7zlZaa 显示对照版

[镜像](../../private/ufs-active.7zlZaa/release/) 保留 8GMput 的 UFS、GPU 写入等待和静默引导设置，仅调整显示回退。此前 GPU 忙时 CPU 目标也可能被拒绝，随后切回旧 GOP，再复制新内容。现在直接扫描仍要求 GPU 完成，CPU 专用槽不再要求两个 GPU 环全空。全屏 BGRA 和半浮点转换在可用时都先写独立后台槽，再提交给 DPU。仍存在源写入超时、DPU 不可用或部分画面更新退回 GOP 的可能。实际原因待验证。

成品预检和 SHA256 校验通过。test-hes-dpu.py 的 29 个模拟场景含 GPU 忙时从直接扫描切换至两个 CPU 槽再恢复。test-display-handoff.py 验证生成代码中 BGRA 提交顺序，test-surface-probe.py 通过。打包中间文件已清理，未刷写。触控进度见 [驱动说明](../DRIVERS.md#触控)，尚未接入这个镜像。

### BNmGXE 实机

[采集](../../private/boot-log.7dfQuT/raw.jsonl)最后可用分项读数含 wide_pages=28、wide_batches=40752、paired_reads=10750、cq0=44652、cq1=16744、its_stage=4、ahead_jobs=1882、ahead_used=12319。mcq_error、storage_fault、ahead_errors 均为 0。计数器按不同时刻更新，证明两条完成队列和后台预读有活动，不能据此推算峰值吞吐。系统黑屏后重启，未能验证桌面。[触控和图形记录](../DRIVERS.md#bnmgxe-实机结果)。

### uaNQab 启动耗时对照

用首次离开 fastboot 到主机收到 EXEC WindowServer 的间隔对齐，取该事件 tick 最近的 E7 样本。每页 4096 字节，单位 MiB，数字取整。采集有延迟，不能视为进桌面耗时。

| 采集 | 系统 USB 出现 | WindowServer | 读盘 | 请求 | 预读 | 缓存命中 |
|---|---:|---:|---:|---:|---:|---:|
| [YVO5JH](../../private/boot-log.YVO5JH/raw.jsonl) | 41.99 s | 53.87 s | 340 | 291 | 57 | 25 |
| [BNmGXE](../../private/boot-log.7dfQuT/raw.jsonl) | 40.83 s | 59.58 s | 1139 | 626 | 589 | 104 |
| [uaNQab](../../private/boot-log.qinIMN/raw.jsonl) | 40.18 s | 59.57 s | 1072 | 611 | 533 | 101 |

与 YVO5JH 相比，预读多约 476 MiB，请求多约 320 MiB。缓存命中包含重用，不能用命中量直接反推预读浪费。三次软件配置和采集时点不同。建议在相同请求轨迹上分别统计顺序扩读与后台预读的命中、丢弃，先对启动期低命中流缩小窗口。另需补齐系统 USB 前各阶段计时。uaNQab 最后一次启动计时未记录首次画面交付，约 68 秒后 USB 断开。

### 前台预读收缩实验

旧代码把单个大请求拆出的相邻片段也当作顺序流，且预读一旦有命中就清空整个卷的未命中计数。新代码只用独立请求训练相邻次数。前台额外读取的页计入预算，每页首次使用返还两个单位，重复命中不再返还。预算紧张时第三个相邻请求最多取 14 页，第四个请求可恢复完整宽度。后台仍能对确认的连续请求扩展到 512 页。

用 test_window_io.py 调用实际读取循环，宽度 28 页，模拟磁盘，读数包含校验表。以下每一行使用相同请求序列对比。

| 场景 | 旧读取页数 | 新读取页数 | 旧命令数 | 新命令数 |
|---|---:|---:|---:|---:|
| 512 次单页读，每对相邻，组间隔 16 页 | 3744 | 719 | 264 | 506 |
| 96 组三次单页读 | 2808 | 1638 | 198 | 288 |
| 96 组三次四页读 | 3096 | 2226 | 198 | 285 |

48 次分散的 128 KiB 请求，额外读取从 192 页降到 0，命令数均为 102。1、2、4 条连续流各读 96 页，命令数仍为 4、8、16。小请求的命令数可能增加，需用实机延迟和首帧时间判断收益。这些负载没有回放实际启动地址。

## 71P22P 双队列、合并与后台预读（仅离线）

本地静默桌面构建已通过预检，启动镜像 SHA-256 为 `086fb5e7f8a2c117e0d1177c1201270c9d0b9c541948194ee562e883b1e30a94`。保留临时 Data 和桌面后触控初始化。上一实机版本出现光标后黑屏重启，原因未定位。此构建尚未实机启动。

- 原有两个工作线程已在处理 CQ 时释放 diskLock。此次允许任一空闲队列在另一队列等待期间重新接单，每队列每轮最多 8 条命令。完成时仅唤醒对应请求，故障时唤醒所有等待者。路由、电源和旧路径仍需要独占访问。累计锁等待时间可能包含多个线程的重叠等待。
- 上层异步任务数从 4 增至 6。每个四项环保留一个空位，设备与逻辑单元报告的有效深度进一步限制并发，两者都未知时保留 2。512 KiB 映射不变，标签 4、5 仅借用前两个数据区的后半段，最多各 14 页。6 个短请求或 4 个 28 页请求可同时持有缓冲。任务或缓冲耗尽仍有同步回退。
- FIFO 头两个请求已经排队、地址向前连续、同一 512 页分组、合计不超过 28 页且范围允许时，用一条 READ(10) 配两个 PRD。分别交付和释放，保留原摘要验证。未将调用方内存直接映射到控制器。
- 每卷按后台实际读取的页数累计未利用量，首次成功交付每页抵扣 2，重复命中不重复抵扣。累计到 256 页时窗口减半，512 页时缩到 28 页，连续有效读取可恢复到 2 MiB。Stock-117 的启动脚本从 2 MiB 调到 512 KiB，按命中收缩是本项目的策略。
- 对照 [Linux MCQ](https://github.com/torvalds/linux/blob/master/drivers/ufs/core/ufs-mcq.c) 和 [Linux PRDT](https://github.com/torvalds/linux/blob/master/drivers/ufs/core/ufshcd.c)。本地 Iceland 板级补丁使用 UTRL 门铃，未据此推定 HES 队列布局。

离线覆盖深度 1 至 6、乱序完成、环回绕、双向阻塞后接单、USB 独占、故障唤醒和两段合并。三卷回放宽路径完成 16,890 次，兼容路径完成 49,497 次。构建与 Goodix 静态检查通过。后续实机需核对峰值在途量、读盘量、首帧和桌面耗时，以及光标后重启是否复现。模拟结果不能换算成实际吞吐率。

## jD5ohw 对照 Stock-117（离线，未刷写）

[本地镜像目录](../../private/ufs-active.jD5ohw/release/) 的启动镜像 SHA256 为 `5b10adcbdb487a9ce9280fbae90a50726d27eff8e0b9ab79e5f00ff6bdb38931`。保留临时 Data 与原有触控策略。uaNQab 光标后重启原因仍待定位。

| 项目 | 本次实现与实机验收 |
|---|---|
| 并发 | 两对 SQ/CQ 每环 16 个表项，每队列最多 8 条在途指令。上层 16 个任务。512 KiB 映射中 448 KiB 为数据区，最多容纳 16 个 7 页请求、8 个 14 页请求或 4 个 28 页请求。EC 的 mac_depth 和 EB 的 queue_peak 需使用新版解码器，分别借用 EC 第 25 位与 EB 第 7 位编码 16。原厂 8 个亲和目标与设备深度 64 均不能证明原厂实际并发数。 |
| 传输 | 同一 512 页分组的两个相邻 28 页请求可发单条 224 KiB READ(10)，分别交付。入口成对入队，第二段无空间时只发第一段。持续流水中不保证每次合并。 |
| DMA | 仅限只读池。启动时清理一次，完成后仍逐段同步。若将来 CPU 写入数据区，必须恢复提交前的同步。完整流水切片跳过预测缓存副本，仍经 writeBytes 交付。尚无对调用方页面的 SMMU 映射、撤销与失效同步，不能直接把物理地址给设备。 |
| ITS | 参考 [Linux ITS 表页探测](https://github.com/torvalds/linux/blob/master/drivers/irqchip/irq-gic-v3-its.c)，依次尝试 64、16、4 KiB，维持每表 64 KiB。若 EC 的 its_stage 仍为 4，its_detail 1/2 表示设备表或集合表页探测，3/4 表示相应基址回读，5 表示命令队列基址，6 表示读指针检查。还须看到 esi_ready 且 esi0、esi1 实际增长。 |
| 预读 | 保留未命中收缩，启动上限 2 MiB，以 Dock 首次活动近似 Android boot_completed，此后上限 512 KiB。 |
| 带宽 | 两份 DTB 均有 ufs-ddr、cpu-ufs。通过 [原厂对照脚本](check_canoe_stock.py) 验证 ufs_qcom_icc_update_bw、setup_clocks、init 调用 icc_set_bw，另有频率及 PM QoS 请求。当前 XNU 未实现对应互连带宽和 QoS 控制，不能从 G5×2 推算实际读速。 |

离线通过 UFS 全套测试、arm64e 编译、16 客户端压力 30 轮、分支故障注入、事件解码、镜像预检及 Goodix 静态检查。三卷宽路径 16,890 次完成、10,890 次模拟读取，兼容路径 49,497 次完成、30,783 次模拟读取。模拟调用计数不等于硬件命令数。实机比较应使用相同工作负载，记录 EC、EB、E7、EA、Dock 时间、存储错误与 USB 断开点。

## DQoErS 多队列与调用方 DMA（离线）

[镜像与预检](../../private/ufs-active.DQoErS/release/) SHA256 `dea18ff1c772514a433fa0278e4bfc423b1e93e30b095921375b747e00c3213e`。未刷写。临时 Data，保留已有触控策略，上一实机版重启原因未确认。

- 依据 MCQCAP、有效深度和空闲寄存器，在两条原有队列之外增加最多六条轮询队列。独立固定 12 KiB 物理连续内存，仅在继承的 CB0 关闭地址翻译时使用。两名工作线程按奇偶分组处理，每轮合计仍限 16 条命令。额外队列不启用中断。EC 的 hw_queues 表示配置数，poll_completed=1 表示至少有一条额外队列曾完成读取。cq0、cq1 现按工作线程累计。原两路 ESI 仍须实机确认。
- [直接 DMA](../display/canoe_client.inc) 仅覆盖已取得摘要、无预读或缓存拼接、整页对齐的 IOBufferMemoryDescriptor。prepare 后检查内核虚拟地址、连续物理段、逐页映射、地址范围和 CB0 状态，交付前校验摘要。摘要错误时清零该段并报告失败。分散页、非内核映射和忙时沿用缓冲池。未完成动态 SMMU 映射。若提交后无法确认完成，保留内存和未完成请求以防设备继续写入已释放的页，此时可能卡住，不能视为可恢复错误。
- EE 每 128 次发送中的第 76 项报告尝试、类型或准备失败、对齐、映射、池满、直接读取页数和隔离次数。direct_pages 记录 DMA 完成，仍需核对完整性结果。若为零，不能宣称实际减少了复制。
- Stock-117 的 ufs_qcom_icc_update_bw 从 ufs_qcom_bw_table 取得 HS-A/B G5 双通道峰值参数 5836800 和 819200，分别对应 ufs-ddr、cpu-ufs。已纳入原厂模块回归检查。它们是 Linux ICC 请求值，不能直接写入 RPMh 寄存器或等同于实测吞吐。XNU 尚缺对应的互连提供者、共享 BCM 投票和 CPU QoS 控制。
- 通过 UFS 测试套件、8 队列并发模拟、直接 DMA 地址及失败隔离测试、三卷宽路径 16896 次完成和兼容路径 49497 次完成、事件解码、Goodix 静态检查、镜像预检和 SHA256 核对。模拟测试不验证实际内存一致性、中断可达性、启动稳定性或性能。

## Fdnadr · HES-W00 桌面候选版（未刷写）

镜像位于 `private/ufs-active.Fdnadr/release/HES-E9-4K-OD-SMP-HWSCHED-Render-boot_a.img`，SHA256 为 `cf9d5123e302783fe65d08ce7d986c5249551d84a0c3b150c0175954712b2b95`。保留 DQoErS 供回退对比。仍只读 UFS，Data 临时。上次实机光标后重启的原因未定。

### 实机基线与复现

运行 `python3.14 -B hes/scripts/ufs-boot-summary.py private/boot-log.qinIMN/raw.jsonl`。uaNQab 最后一个连续采样区间中，收发 G5 双通道，物理读取 49.08 MiB/s，请求量 27.10 MiB/s。最近一组 E7 累计平均每批 59.32 KiB，按服务计数折算 91.65 MiB/s，路由占 5.59%。EA 累计锁等待 12055 ms、复制 2 ms。EB 峰值 4、池满 874 次。EC 的 mac_depth 为 4，ITS 阶段 4，esi_ready 为 0。E8 未报告存储故障。不同事件采样时刻不同，累计等待可以重叠。以上数字不能代表顺序读峰值，无法推断新版提速比例或重启原因。汇总遇 USB 重新枚举时清空计数器基线。

### 相对 DQoErS 的改动

- 两份设备树的 `ufshcd_core.poll_queues=8` 指定轮询队列数。参考 [Linux MCQ](https://github.com/torvalds/linux/blob/master/drivers/ufs/core/ufs-mcq.c) 的分类，保留两条主队列，另配最多八条轮询队列。控制器能力、空闲寄存器、映射和队列深度可限制数量。两名工作线程合计最多 16 个在途标签。原厂实际队列数仍未知。16 客户端模拟覆盖全部十条队列，重复 30 轮通过。
- 直接读可向 1–28 个已固定的整页提交，连续段用一个 PRD，分散页用多 PRD。额外 28 KiB 存放扩展队列和命令描述符。直接请求独立分配标签，最多 16 个 112 KiB 请求。缓冲路径仍可合并到 224 KiB。未覆盖的描述符、拼接请求仍需复制。按 IOStorage 优先级分派普通、低优先级、后台三类读取。
- EE 记录 direct_pages 和 quarantine，EF 记录 scatter_pages、三个优先级计数、max_queues、completed_mask 和 poll_commands。EC 的 hw_queues 为实际配置数。EF 掩码 0x3ff 才能证明十条队列都曾完成请求，不能推断同时在途十条。需同时核对 E8 错误和完整性结果。
- [原厂互连检查](check_canoe_icc.py) 从 qnoc-canoe.ko 还原 UFS 到 DDR 和 CPU 到 UFS 的路径。启动阶段只读命令数据库，按资源单位和 VCD 计算 SN2、SN0、SH1、SH0、ACV、MC0、CN0 的 UFS 分量，F0 输出计划。参考 [Linux BCM](https://github.com/torvalds/linux/blob/master/drivers/interconnect/qcom/bcm-voter.c) 和 [TCS 布局](https://github.com/torvalds/linux/blob/master/include/soc/qcom/tcs.h)。尚未取得其他客户端的共享投票及 TCS 所有权，未写入 RPMh。
- [原厂检查](check_canoe_stock.py) 核对 PDP SCMI 协议 0x13、6+2 核性能域、收发邮箱、共享内存、两组 QoS vote 44，以及 ufs_qcom_cpufreq_dwork 传给 freq_qos_update_request 的 2496000、4500000 kHz 两档请求。这些值不能直接当作 SCMI 档位。仍缺固件实际可用档位、CPU 与电源管理 QoS 联动，以及 ESI 独立中断验证。
- [独立地址空间](canoe_iova.h) 已在离线模型验证 448 页映射、重复标签的旧令牌拒绝、回滚与失效超时隔离。它依赖专属上下文和授权窗口，未接管当前关闭翻译的 CB0。实机候选版走物理分散页路径。
- 在仓库根目录运行 `PYTHON=python3.14 bash hes/ufs/test-canoe-stack.sh private/ufs-active.Fdnadr` 复查。下次实机应比较相同启动阶段的吞吐、锁等待、队列峰值、预读命中与丢弃、直接读覆盖、首帧和桌面时间。原厂同机同负载基准仍缺失。
- Fdnadr 在清理前已通过 Goodix 内核符号检查。归档只保留发行镜像、构建日志和预检记录。清理后复跑脚本会明确跳过已删除的展开内核，继续核对预检记录和两个镜像摘要。

## DeVEqm · UFS 负载联动 CPU 调频（尚未实测）

镜像 `private/ufs-active.DeVEqm/release/HES-E9-4K-OD-SMP-HWSCHED-Render-boot_a.img`，SHA256 为 `3466247eae25e38bb3d14723abb0c7d9eecd6e18c4d21a4926192bdc7ef2e61c`。保留 Fdnadr 作无调频对照。

### 依据和接入位置

- Stock-117 的 init.qcom.rc 在启动完成后写 cpu_boost=1。复核 ufs-qcom.ko 后补充一处之前遗漏的请求值。模式 1 对两组分别请求 2496000 和 2668800 kHz，模式 2 请求 4500000 kHz。监控周期 5 ms，下阈值 64，上阈值 128。模块在发送命令时计数。检查见 [check_canoe_stock.py](check_canoe_stock.py)。
- [采样任务](../display/canoe_perf.inc) 使用 [Iceland 同平台实现](../../iceland/package/power/IcelandCpuFreqProbe.cpp) 的 PDP 发送邮箱和 TSENS 地址，已对照两份 HES 设备树及 qcom_cpucp.ko。使用普通 SCMI 消息。没有写入其他机型的快速通道寄存器。[档位解析](canoe_perf.h) 对照 [Linux SCMI 性能协议](https://github.com/torvalds/linux/blob/master/drivers/firmware/arm_scmi/perf.c)，区分索引与性能值，分页读取固件表。两队列工作线程均在提交 SQ 尾指针时计数。完成批次释放磁盘锁后唤醒调频任务。
- 旧版（含 HyCcrc）在 Dock 进程出现前按 50 ms 窗口在有读取时请求模式 2，最高不超过域的持续频率和固件限制。Dock 出现后按 5 ms 窗口切换，超过 128 才进入模式 1，低于 64 释放。两组按 SCMI 域 0 和 1 顺序对应。选用不超过目标的最高可用档，保留已经更高的原档。这里使用 LEVEL_SET，仍与原厂 Linux 的最低频率约束有差异。默认温度达到 85°C 或读不到有效温度则撤销，低于 75°C 才允许恢复。这些阈值是本版适配选择。
- VFUQIq 从启动即采用 5 ms 窗口，超过 128 条命令请求模式 1，少于 64 条释放。取消启动模式 2。TSENS 达到 80°C 或缺失时撤销本驱动的请求，至少 1 秒且降至 72°C 及以下才允许恢复。VFUQIq 已实测一次，完整采样中 TSENS 峰值 56.7°C，调频成功 SET 计数为 0，未验证重负载换档。
- 空闲或存储错误时尝试恢复原档。固件已自行换档时不覆盖。正常拒绝第二域时尝试回退第一域。若发生超时或响应标识不符，停用邮箱以避免复用未完成请求，已生效的档位可能无法恢复。新的 MMIO 路径尚未验证访问权限，仍有重启风险。
- F1 上报协议版本、错误、模式、两域最近一次回读档位对应的 kHz、成功 SET 次数和温度（十分之一摄氏度，-1000 表示缺失）。不是硬件实时频率计。错误高字节 1/2/3/4 对应通道忙、响应异常、固件拒绝、超时，低字节为消息号。低值 1–13 为发现、档位、资源或任务异常。F0 仍为带宽计划。缺少继承的其他客户端带宽投票和共享资源仲裁，未覆盖 RPMh。XNU 的 CPU 空闲延迟约束及专属 SMMU 上下文也未接入。
- 离线验证包括双域分页、索引和普通档位、上限、失配、超时、拒绝回退、温度与存储错误撤销、无重复 SET，以及两条三卷读路径。清理前已对最终打包内核核对调频任务、SCMI 更新符号和 Goodix 入口。归档复查命令为 `PYTHON=python3.14 bash hes/ufs/test-canoe-stack.sh private/ufs-active.DeVEqm`。

## 2ju1ew · 启动带宽、空闲提示与完成等待（未刷写）

镜像 `private/ufs-active.2ju1ew/release/HES-E9-4K-OD-SMP-HWSCHED-Render-boot_a.img`，SHA256 为 `b42de4fe55d919be5a399d8e89dc4fbd26ff36696cda6e4c84ead2323e5243bb`。对照版为 DeVEqm。UFS 仍为只读，Data 仍为临时。新代码会访问应用端 RPMh 控制器，首次实机可能遇到寄存器访问异常、固件不响应、功耗上升、黑屏或重启。

### 启动带宽

- [两份设备树和 Stock-117 互连检查](check_canoe_icc.py) 验证 apps_bcm_voter 位于 apps_rsc_drv2，基址 0x18920000，TCS 偏移 0xd00，间距 0x2a0，活动组数 3。选择活动组 1，避开触控的组 0。原厂模块有写入接口，未发现导出的 rpmh_read。读回协议参考新版 [Linux BCM 投票](https://github.com/torvalds/linux/blob/master/drivers/interconnect/qcom/bcm-voter.c) 和 [Linux RPMh RSC](https://github.com/torvalds/linux/blob/master/drivers/soc/qcom/rpmh-rsc.c)，荣耀硬件是否接受读取尚需实测。
- [实际调用点](../display/batch.inc) 在发布只读卷之前。[控制器实现](canoe_rsc.h) 在 G5 双通道且命令数据库解析成功时读取七个现有投票。保留 X 值，对数值峰值取较大值，对位掩码取并集。变化的项在提交前再次读取，按 VCD 排序并标识分组结束，提交后逐项回读。原值已满足时跳过写入。该策略假设启动交接期没有其他写入同一组资源的驱动。它保留继承值并维持启动投票，不提供所有客户端的动态撤票，也不会在空闲时主动降低共享带宽。
- 读取不支持、命令槽忙、提交前基线变化时不发送带宽写入。提交后超时或回读失败时无法确认最终投票，不重放、不擅自覆盖，也不阻止继续挂载。若硬件无法访问映射或总线卡死，软件超时可能不起作用。
- F3 的 bcm_read、bcm_raised、bcm_confirmed 是七位掩码，低位起依次为 SN2、SN0、SH1、SH0、ACV、MC0、CN0。bcm_raised 表示提交并收到完成的变化项。bcm_confirmed 包括初始已满足项及写后匹配项。rsc_error=0 且 bcm_confirmed=127 才可视为七项匹配。全零只表示缺少执行证据。错误码 1 为版本，2–5 为槽位或设置，6/7 为读写超时，8/9 为完成状态或返回值异常，10/11 为合并或基线变化，12 为回读不符，13 为映射失败。

### CPU 和队列

- [XNU 补丁](../patches/xnu/hes-ufs-wfe.patch) 独立合并 UFS 与系统已有的 WFE 建议值，不覆盖并发更新。按 DT 两组 vote 44，在事务期间给出 44 微秒的浅空闲建议，受内核上限约束，正常或错误返回均撤销。Linux PM QoS 的退出延迟上限与 XNU 的建议停留时间语义不同，实际唤醒延迟没有保证。
- [完成等待](../display/canoe_io.inc) 区分带中断和纯轮询的在途命令，进展后重启快速检查，累计 512 次等待的失败边界不变。前四次间隔 1 微秒，纯轮询接下来 28 次间隔 4 微秒，然后使用 44 微秒定时等待。连续 64 次没有进展才使用 1 毫秒退避。F2 的 wfe_windows 是建议次数，cq_deadline、cq_backoff 是进入相应等待分支次数，wfe_us 是采样瞬间的建议值。
- 独立 SMMU 仍缺由平台明确移交的上下文和路由切换条件。保留当前 CB0 物理散页路径及 USB CB3。未声称恢复原厂性能或解决光标后重启。
- 已通过 RSC 模拟、真实等待函数模拟、ARM64e 编译、两份 DT、三卷 49497 与 16896 次完成、USB 解码、打包内核符号及 Goodix 检查和镜像校验。复查可运行 `PYTHON=python3.14 bash hes/ufs/test-canoe-stack.sh private/ufs-active.2ju1ew`。归档后没有展开内核，脚本将跳过 Goodix 符号重查。

## E2Wqkt · UFS 独立 S1 地址空间

镜像 `private/ufs-active.E2Wqkt/release/HES-E9-4K-OD-SMP-HWSCHED-Render-boot_a.img`，SHA256 为 `cee71f1dd5811e3f8ccd362d7d51369d3834a49b5985587ed48a11082f573592`。2ju1ew 保留作未启用地址翻译的对照。两版均使用临时 Data 和只读系统卷。

- [上下文和页表](canoe_s1.h) 使用 UFS 的独占 SID 0x60 路由和 CB0，建立全新 S1 根表，采用 ASID 0。没有占用另一个上下文编号。USB 继续使用 CB3 和 ASID 3。保留 GR1、SMR、S2CR，不做全局 TLB 失效。基础条件为此前 HES 实测的 ID2 0x5211、CBAR0 0x1f000、CBA2R0 1 和关闭翻译的 CB0。具体寄存器定义对照 [Linux ARM SMMU](https://github.com/torvalds/linux/blob/master/drivers/iommu/arm/arm-smmu/arm-smmu.h)，写入次序参考 [Linux SMMU 上下文配置](https://github.com/torvalds/linux/blob/master/drivers/iommu/arm/arm-smmu/arm-smmu.c)。故障采用轮询方式。
- [驱动接入](../display/canoe_s1.inc) 使用 6 页固定内存。512 KiB 启动池按原地址映射，跳过第 15 页退出记录。扩展队列从 0x110000000 开始，客户缓冲区最多 16 组，每组 28 个 4 KiB 页。分散的物理页可以通过连续 IOVA 使用一个 PRD。客户页按请求固定到确认完成与同步失效之后。地址翻译有效时使用 SPI 和轮询，避免将 ITS 物理门铃作为已映射地址。早期固件检查和首批样本仍在原配置下完成。
- MCQ 在旧传输队列停稳且任务队列停止后才启用翻译。接管前分配失败时允许原路径。控制寄存器拒绝配置且未发起新 DMA 时，恢复旧值并复核。路由丢失、同步超时、翻译故障或无法确认完成时隔离请求，可能卡在挂载、黑屏或重启。后续不会在设备仍可能写入时释放客户页。没有跨固件全局资源管理器，依赖交接后没有其他写入 CB0 的主体。
- F4 的 s1_phase 依次为 0 未启用、1 页表就绪、2 切换中、3 已启用、4 已恢复、5 已隔离。建议同时观察 s1_error=0、s1_control 最低位为 1、s1_commands 增长以及 E8 的存储故障。iova_pages 为映射页累计，iova_releases 为回收请求数，两者单位不同。F4 缺失无法证明开启或失败。s1_error 的 1–3 为准备，4–6 为交接前态，7–8 为启用和同步，9–12 为回退，14 为控制寄存器或 FSR 变化，15–16 为动态映射与释放。
- [页表测试](test-canoe-s1.cpp) 独立遍历映射、验证 448 页和失败隔离。[联合测试](test-canoe-s1-stack.py) 执行实际 MCQ 启动及客户端代码，核对十组队列、非连续物理页对应的单一 IOVA、饱和回收和丢失完成。全套回归、两条三卷读路径、F4 解码、最终内核符号、Goodix 和镜像摘要均已离线验证。清理后可运行 `PYTHON=python3.14 bash hes/ufs/test-canoe-stack.sh private/ufs-active.E2Wqkt`。

## E2Wqkt 实机接管与桌面启动异常

仅写 boot_a，激活 A 后重试数 7，重启一次。日志位于 private/boot-log.9KEFnn，运行 `python3.14 -B hes/scripts/ufs-boot-summary.py private/boot-log.9KEFnn/raw.jsonl` 可复查。149.153 秒时 USB 断开。最后一批各类型样本的时刻不同。

- F4 在 tick 3081 已进入 phase 3，SCTLR 为 0x27。最后 F4 记录 70,694 条翻译开启后的命令，FSR 和 s1_error 为 0。MCQ 累计 70,968 条，完成掩码 0x3ff，十组队列均有完成，峰值深度 16，mcq_error 和 storage_fault 为 0。沿用 SID 0x60 / CB0 的独立页表接管已在设备运行。ESI 未启用，ICC 投票未确认。
- G5×2，观测窗口内物理平均 15.40 MiB/s，按服务时间计算 47.89 MiB/s。这是启动混合负载。56,774 次客户端请求都落入旧的 unsupported 分组，direct_pages、iova_pages 和 iova_releases 均为 0。客户页直达尚无实机证据。
- USB 捕获到 WindowServer 和 loginwindow。断开后用户照片显示首个 panic 为 AMFI 创建 OSDictionary 副本失败。D53 的八个返回地址低位 DC299968、DC24F4D4、DC26F754、DBC5BE20、DBAB1CD4、DBA80618、DBA977F0、DBA97CC0 与本版内核偏移 0xd46e0000 同时匹配。前三帧依次位于 IOUserServer::withTask、IOPlatformExpertDevice::newUserClient、is_io_service_open_extended。第一帧前的调用为 IOUserClient::copyClientEntitlements。不能据此确定字典复制失败的底层原因。
- 二次故障位于 hes_late_panic_hold。照片 PC 低位按 DBC97FA4 还原到 075B7FA4 的 str。晚期映射从显存偏移 0xa00000 开始，旧第 840 行首像素相对映射基址为 -0x562a80，符合照片 FAR 的页内偏移 0x580。现将标题和五行正文移到 1948 至 2087 行，限制晚期绘图起始行为 1821 至 2284，保留首次错误及回溯。

## xE4RoV 离线候选

- boot_a SHA-256 为 0ae3a74b20149bb204cea413f113ba8dd6d443cb5dc343da737542ada01d6354。未刷写。静默桌面脚本暂设 HES_ISOLATE_DEXT=1，在 XNU 的 dk 中保留 kIODKEnable 并设置 kIODKDisableDextLaunch。IOService 会停止启动 DriverKit 扩展，依赖扩展的设备可能不可用。未更改签名或权限校验。HES_ISOLATE_DEXT=0 可恢复默认启动策略。此项用于隔离触发路径，AMFI 字典复制失败仍待定位。
- F5 将客户端描述符分为 buffers 和 generic_md，另报 bad_length、bad_direction、prepare_fail、map_fail、generic_pages。普通描述符映射需显式 HES_GENERIC_DMA=1，本镜像关闭。启用时仅在 S1 工作期间准备并建立内核视图，逐页核对物理地址，保留视图直至校验结束，失败回退或隔离。generic_pages 记录 DMA 完成页数，摘要验证随后进行。
- test-d60-text.py、test-canoe-stack.sh、Goodix、预检和镜像摘要通过。模拟普通映射成功、拒绝和短映射，三卷常规路径 49,497 次完成，宽路径 16,896 次完成。已清理构建中间目录。实机待核对 F4、F5、首次 panic、桌面与外设。

## xE4RoV 实机与 Jq76qJ 离线改动

仅写入 boot_a，A 槽重试恢复到 7，重启一次。日志 private/boot-log.vfYJUE 在约 287 秒时因本次采集被中断而结束，不能据此确定崩溃时刻。后续照片显示 Finder 菜单、桌面图标、局部截断的日历及壁纸，另有 zone map exhausted，分配区为 kalloc.type.var…4096。无证据说明具体分配者，不能将新故障归因于之前的 AMFI panic 或触控。

- 首次 USB 重新枚举 41.58 秒。WindowServer 与 loginwindow 在约 49.4 秒的样本里均已出现，首次 surface 传输与交换完成约 234.5 秒，Finder 与 Dock 约 254.2 秒。进程启动不能确认界面完整。设备侧从显示探针开始计算，第一次 WS 提交 197054 ms，首次传输 198089 ms。第 1 到 8、16 帧采样全黑，第 32 帧亮点仅 271 个。第 110 至 227 秒间累计 UFS 服务时间从 35.54 增至 38.87 秒，累计锁等待保持 10308 ms，需定位上层等待。
- 最新各包共记录 164900 条 MCQ 命令，S1 phase 3，FSR、MCQ 与存储错误均为 0。F5 的 139301 次均为普通描述符。本次未启用普通页直达。保留隔离 DriverKit 的启动参数，依赖用户态驱动的外设仍可能受影响。
- 新版将同一顺序流中被前台部分赶上的后台预读裁去前缀，保留经常规摘要核验后才能交付的后缀。完全赶超、跳转或发生冲突仍丢弃。宽路径三卷回放 16950 次完成、11001 次读取，覆盖追上 1、8、27、28、32 页。实际启动收益待测。
- MARK IOWAIT 记录超过一秒的 IOService 等待和匹配耗时，不修改超时。MARK Z4K 记录可变类型 4096 字节分配区每新增约 16384 个在用对象时的请求类型、大小和区域编号。高水位样本会受缓存和并发影响，仅用于定位线索，不能独立证明哪种对象未释放。未扩大 zone map。

Jq76qJ 的 boot_a SHA-256 为 e0b42266d699b25beb7015bd4b7d13dc7851de7ee1c837ce2c8273ca5877eeeb。镜像预检、Goodix 最终链接、S1 入口、IOWAIT、Z4K、帧头补读及 DPU 重采样标记通过，已清理编译中间文件。详见 [显示及输入](../DRIVERS.md#xe4rov-显示及手指输入)。

### Jq76qJ 启动等待

private/boot-log.rYkL6w/raw.jsonl 按主机采集相对时间约 49.7 秒收到 WindowServer，247.5 秒收到首帧传输，267.6 秒收到 Finder 和 Dock。212.27 至 233.48 秒，read_ops 保持 52193，disk_pages 保持 553984。IOWAIT 见 IOMedia 匹配 7557 ms。应继续定位 WindowServer 首次提交前的等待，计数停滞本身不能排除未完成的 I/O。末段 USB EP0 读取失败，未确认是否再次发生 zone map 耗尽。

本次 G5 双通道，ufs-boot-summary.py 的服务吞吐约 50.35 MiB/s。Iceland 4600ec2 的 package/IcelandUfs.cpp 也使用 28 个 4 KiB 页及中间缓冲。两机工作负载不同，无法由启动日志推导顺序读峰值。Iceland 首次 GPU 提交与 HES 首帧传输为不同事件，后续对比须统一计时点。

### Iceland 对照与首帧分段

主机时间以 raw.jsonl 第一条 unix_ns 为零。每个时间窗取其中首尾两个 ufs_commands 样本，累计命令计时差由 ufs_ticks 差除以 counter_hz 得出。并发、排队和上层等待会影响结果，不能当作磁盘占用率。

| 日志 | 主机采样区间（秒） | 命令增量 | 累计命令计时差（秒） |
| --- | --- | ---: | ---: |
| vfYJUE | 50.1–108.9 | 30786 | 27.436 |
| vfYJUE | 120.9–179.4 | 743 | 0.594 |
| vfYJUE | 200.2–229.2 | 22 | 0.019 |
| rYkL6w | 50.4–109.5 | 36705 | 33.187 |
| rYkL6w | 121.0–179.2 | 924 | 0.768 |
| rYkL6w | 200.1–229.0 | 39 | 0.037 |

设备端 BOOT CLOCK 的 surface_ms 减 ws_ok_ms 分别为 1035 ms 和 280 ms。两次主要延迟均发生在首次成功提交之前。hes/display/HesBoardHooks.cpp 的 slot 3 才触发 hes_touch_boot。下一次应记录 WindowServer 打开图形服务、首次请求提交和返回的时间，并采样阻塞线程的等待对象。仅有提交返回时间不能区分调用前等待和首次调用内部阻塞。

Iceland 4600ec2 的 board.toml 开启持久 Data，HES 使用临时 Data。缺少同机冷启动对照。其日志可见 AppleUserHIDEventDriver 成功启动，未见针对 OSEntitlements 字典复制失败的专用修复。7RMvIa 的 DEXT BEGIN、SERVER、FAIL 只跟踪启动边界。若再现 E2Wqkt，应核对崩溃前的服务标识、IOUserServer::withTask 中 copyClientEntitlements 的进入和返回及当时的分配压力，保留原始权限检查。

### 首帧前读盘分段回放

运行 `python3.14 -B hes/scripts/ufs-boot-summary.py private/boot-log.*/raw.jsonl`。24 份历史采集能在同一次 USB 枚举内观察到 WindowServer 启动标志和后续首次表面传输。按主机首次收到两种累计标志的时间差统计，不能当作用户看到桌面的时刻。

| 采集 | 两标志间隔 s | 有效覆盖 s | 累计 UFS 服务 s | 低活动采样区间合计 s |
| --- | ---: | ---: | ---: | ---: |
| TimAzz | 126.95 | 126.95 | 125.240 | 0.00 |
| vjSza1 | 213.56 | 213.56 | 29.914 | 116.59 |
| vfYJUE | 185.16 | 180.68 | 32.634 | 106.52 |
| rYkL6w | 197.82 | 197.82 | 44.163 | 109.63 |

ws_light_s 累加相邻样本中 UFS 服务计时增量低于主机间隔 5% 的区间。5% 是报告使用的描述性阈值。排除不连续批次、计数回退、时钟改变和间隔超 10 秒的样本。自适应 USB 采样周期会影响此指标，设备累计计时不覆盖锁前排队或整个文件系统路径。它不能换算成空闲时间或直接相减得出某项服务耗时。

三份存在百秒以上低活动区间的采集中，最早的 vjSza1 对应 2Di7AS，当时尚未设置全局 DriverKit 隔离。全局禁用无法单独解释这一现象。后续实机需配合 WS FIRST METHOD、WS SUBMIT BEGIN、WS submit rc 和设备 BOOT CLOCK 判断首次调用前后各阶段的等待。主机事件可能积压，不将收包时间与设备时间相减。

## CgALUF 实机与 Stock-117 对照

[CgALUF](../../private/ufs-active.CgALUF/release/HES-E9-4K-OD-SMP-HWSCHED-Render-boot_a.img) 的 SHA-256 为 `6ae4873e3811befe25a511804eeb9690ea9a739cbc1ba2c23b606bd2cca69c39`。[刷写记录](../../private/boot-log.hCJF21/flash.log) 中 fastboot 自动尝试读取 super 时收到 unknown command。随后 boot_a 写入成功，A 槽激活后剩余 7 次重试，主机执行一次重启。系统卷只读，Data 临时，交换关闭。

| 项目 | 原厂或上游依据 | 实现与实测 |
| --- | --- | --- |
| 并发上限 | [原厂检查](check_canoe_stock.py) 从 Stock-117 的 ufs_qcom_get_hba_mac 读出 64 | 主机、设备和非零 LU 深度取最小值。按 [Linux MCQ](https://github.com/torvalds/linux/blob/master/drivers/ufs/core/ufs-mcq.c) 写入深度减一并回读。设备、主机均为 64，LU 为 0。两个中断队列和八个轮询队列均有完成记录 |
| 描述符 | 旧版 16 份 UCD | 第 0–15 号保留原位置，第 16–63 号占扩展区末尾 6 KiB。扩展区共 32 KiB。新增标签只接收客户 DMA，临时缓冲仍有 16 份。四条队列时最多 60，仅两条或未接管 S1 时 16 |
| 映射 | 两份设备树均为 SID 0x60、fastmap、dma-coherent 和 4 KiB MSI | [S1](canoe_s1.h) 使用九个固定页，客户区 64 份独立映射，每份最多 28 页，共 1,792 页。批量更新叶项，按占用组检查别名。同步失效和缓存维护仍在，尚未复刻原厂 fastmap |
| 中断 | 两组目标为 CPU 4、5 | 参考 [Linux DMA-IOMMU](https://github.com/torvalds/linux/blob/master/drivers/iommu/dma-iommu.c) 和 [ARM 页表](https://github.com/torvalds/linux/blob/master/drivers/iommu/io-pgtable-arm.c)，预留不可执行设备页。仅在两个 ITS 测试事件都送达后使用翻译地址 0x1107ff040。实机停在阶段 5，未启用 ESI，继续用共享 SPI 297 |
| 带宽 | [互连图和重定位](check_canoe_icc.py) 核对两条路径和七个键 | 对照 [Linux BCM](https://github.com/torvalds/linux/blob/master/drivers/interconnect/qcom/bcm-voter.c)，SH1、ACV、CN0 使用开关位。RSC 版本 0x403，读取和提交掩码 0x7f，确认掩码 0，错误 12，无法确认投票生效 |
| 读取 | 预读窗口上限 2 MiB | 通用 IOMemoryDescriptor 可使用客户 DMA。页对齐、摘要已缓存、同一 2 MiB 分组且无预读冲突时，一次映射并行提交两条 112 KiB 请求。分组从卷起点算。第二个标签不足时只完成首段，后段继续读取 |

### 启动负载

| 样本 | 峰值在途 | 客户直达页 | 物理读取 MiB/s | 需求 MiB/s | KiB/批 | 服务计时 MiB/s |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| [SUw4GL](../../private/boot-log.m1jVjD/events.txt) 末次有效样本 | 16 | 0 | 46.30 | 39.15 | 55.26 | 62.35 |
| [CgALUF](../../private/boot-log.hCJF21/events.txt) 首次启动末次有效样本 | 53 | 196330 | 31.94 | 27.09 | 41.16 | 54.82 |

两组均为 G5 双通道。两次启动终点不同。仅取首次收到 surface_transferred、swap_retired 的批次，累计物理读取分别为 45.68 和 31.69 MiB/s。这里有采样间隔、并发和用户态等待的影响，不能据此推算连续读取峰值或原厂跑分。各包采样时刻不同，不能交叉相除。较深的队列和客户直达已经在实机工作，尚无提速证据。CgALUF 采到的 MCQ、存储错误和 S1 故障均为零，不能排除样本间发生故障。

```bash
python3.14 -B hes/scripts/ufs-boot-summary.py private/boot-log.{m1jVjD,hCJF21}/raw.jsonl
```

### 首次重启与 65j0ZL

[原始事件](../../private/boot-log.hCJF21/events.txt) 中第一次枚举报普通关中断超时。原始计数 2024184991 到 2024198161，差 13170，24 MHz 下为 548.75 微秒。USB 记录没有该次调用位置。之后又出现一次 XNU 枚举，断开前未收到第二条完整 panic，随后回到 fastboot。不能把两次断开归为同一个原因。

[Iceland](../../iceland/board.toml) 关闭了中断屏蔽和禁止抢占的两项开发检查。HES 使用 [单独开关](../patches/xnu/hes-irq-trace.patch) `hes-irq-trace=1`，仅在默认 12000 tick 的普通中断屏蔽路径采用 XNU arm_init.c 的桌面阈值 0xd0000 tick（约 35.5 ms）。500 微秒至该阈值之间记录次数、最长时间和对应恢复调用地址的低 32 位。该项调整会让较短的卡顿继续运行，不能缩短关中断本身。硬件中断处理、栈快照、抢占和看门狗策略保持不变。

[65j0ZL](../../private/ufs-active.65j0ZL/release/HES-E9-4K-OD-SMP-HWSCHED-Render-boot_a.img) 的 SHA-256 为 `2c93ca9753520b911f9d3d9446463d59dadf1eabb38da387695fea585ae3f268`。F6 的 irq_site 为恢复调用指令去除内核滑移后的低位，零表示无可用地址。md_setup_ms、s1_wait_ms、s1_install_ms、s1_revoke_ms 分别记录描述符准备、等待 S1 锁、安装和解除映射的累计毫秒。多线程时间重叠，不可将四项之和当成开机延迟。

[内核回放](../scripts/test-hes-irq.py) 从实际镜像中提取内核和默认参数，模拟线程、时钟和调度状态。旧版进入超时处理，新版恢复中断，测试同时核对实际调用位置、显式关闭开关、非默认阈值、硬件中断、栈快照与桌面上限。

```bash
private/shim-test/bin/python -B hes/scripts/test-hes-irq.py --legacy private/ufs-active.CgALUF
private/shim-test/bin/python -B hes/scripts/test-hes-irq.py private/ufs-active.65j0ZL
```

## 2026-12-22 · rBGygY 实机，3a8KqC 改动

[按 USB 枚举汇总](../../private/boot-log.algZzm/ufs-sessions.txt)按每次断开重新计时，使用同一枚举内的连续计数计算吞吐。下表的 MiB/s 均为启动负载下实际读取的页数除以主机观测时间。启动会穿插 CPU 工作和用户态等待，这些数字不能直接与原厂顺序读跑分比较。

| 镜像与枚举 | WindowServer 与 loginwindow | 首次画面传输 | 截至首次传输的读取速率 | 最后一次有效速率 | 并发峰值 |
| --- | ---: | ---: | ---: | ---: | ---: |
| CgALUF 首次 | 60.2 s | 83.3 s | 31.69 MiB/s | 31.94 MiB/s | 53 |
| rBGygY 首次 | 51.5 s | 78.3 s | 32.49 MiB/s | 32.06 MiB/s | 52 |
| rBGygY 自动重启后 | 51.2 s | 85.3 s | 31.34 MiB/s | 31.44 MiB/s | 36 |

两次都已在 G5 双通道运行，控制器深度 64，十条完成队列有活动。MCQ、S1、存储错误和隔离计数均为 0。首帧时间一次缩短、一次延长，现有实测无法证明稳定提速。画面传输和可操作桌面之间还有明显间隔。[重启与显示记录](../DRIVERS.md)包含两次不同的故障现场。

- [S1 页表](canoe_s1.h)在已有失效与回收顺序保证的空闲叶上建立新映射，保留发布屏障。撤销映射后仍同步刷新 ASID，完成前不归还地址。初始切换、MSI、异常回滚不变。对照 [Linux ARM 页表](https://github.com/torvalds/linux/blob/master/drivers/iommu/io-pgtable-arm.c)和 [ARM SMMU](https://github.com/torvalds/linux/blob/master/drivers/iommu/arm/arm-smmu/arm-smmu.c)。64 个新映射省下 64 次同步，64 次释放仍各同步一次。[直接 DMA](../display/canoe_client.inc)按物理连续段查询，224 KiB 连续请求只查一次，碎片页仍逐页核对 VA 和两片之间的别名。
- [ITS](canoe_its.h)按 GICD_TYPER 选择 LPI 位宽，先检查两组属性表和待处理中断表，再启用目标 CPU。两次都报 `its_stage=5 its_detail=3`，范围是首个目标 CPU 的 CTLR 状态检查或 EnableLPIs 确认。两组基址已通过回读，ESI 尚未启用，当前回退到共享 SPI 297。下次若改动，需区分启用前状态、写回值与等待完成超时。参考 [Linux ITS](https://github.com/torvalds/linux/blob/master/drivers/irqchip/irq-gic-v3-its.c)。
- [带宽投票](canoe_rsc.h)报 `rsc_error=12`。七项写后均收到了读响应，前后非零负载和 bit 29 掩码全为 0。未能确认七项带宽投票是否生效。Stock-117 模块使用批量写入，未核实该版本支持同样的读回语义。保留既有投票，不循环写入。对照 [Linux RPMh](https://github.com/torvalds/linux/blob/master/drivers/soc/qcom/rpmh-rsc.c) 和 [BCM](https://github.com/torvalds/linux/blob/master/drivers/interconnect/qcom/bcm-voter.c)。
- 两次 F6 最后一次采样的 S1 锁累计等待分别为 253492 和 256829 ms。多个线程同时累计，不能直接当成墙钟启动耗时。3a8KqC 在原有锁内跟踪任务槽、完成队列、第二条读取通道和共享磁盘的等待者，无人睡眠时省去内核唤醒，保留故障广播和中断计数。已通过并发、超时、乱序、饱和、失效和三卷读取回放。


## 3a8KqC 与 15DGbk

15DGbk 第一轮由用户观察到自动重启，只有第二轮取得系统 USB 采样。下表各自以系统 USB 上线为零点，取前 200 秒内的最后一个完整样本。原始记录分别在 [3a8KqC](../../private/boot-log.uvK3Ga/raw.jsonl) 和 [15DGbk](../../private/boot-log.l4UFNG/raw.jsonl)。[桌面和触控记录](../DESKTOP-15DGbk.md)单列了不完整画面和首次启动的重启。

| 观测项 | 3a8KqC | 15DGbk 自动重启 |
| --- | ---: | ---: |
| WindowServer 与 loginwindow | 11.3 秒 | 9.7 秒 |
| 第一次 surface 传输及换帧完成 | 46.6 秒 | 42.3 秒 |
| Dock 启动 | 91.7 秒 | 68.5 秒 |
| Finder 启动 | 106.7 秒 | 68.5 秒 |
| 取样截止 | 198.1 秒 | 198.6 秒 |
| 实际读取 / 需求读取，MiB/s | 30.74 / 28.29 | 32.27 / 29.78 |
| 批次 / 命令 / 队列峰值 | 125913 / 271581 / 30 | 140062 / 286669 / 31 |
| 服务时间内吞吐，MiB/s | 48.89 | 55.02 |
| 描述符准备累计 ms | 1133290 | 1564877 |
| 等待 S1 锁累计 ms | 779433 | 365593 |
| S1 建映射 / 撤映射累计 ms | 50055 / 76642 | 29858 / 69311 |

相同窗口物理读速约增加 5%，设备仍是 G5 双通道、10 队列、每队列深度 64，未报告 MCQ、S1 或存储故障。中断仍走 SPI 297，ITS 第 5 步 detail 3，ESI 未启用，BCM 确认位为 0。启动阶段小块读取与顺序峰值测试负载不同，尚未达到可确认的原厂性能。两个样本的工作量不同，且存储、图形和触控一起改过，不能从两次启动推导单项因果。计时跨多个线程累加，会重叠。等待 S1 下降的同时，准备描述符的累计时间上升。

15DGbk 对同组 224 KiB 读取仍保留两次 112 KiB 提交和两个独立 IOVA，在每个映射阶段合并锁操作和发布。两条命令都回收后才撤映射，合并 ASID 同步。页表通过活跃页位图减少别名查找。丢失完成事件时保留可疑映射及缓冲，第二条无法提交时只结算第一条。成品的分支检查覆盖两次 SQ、CQ 等待、两个任务槽释放和回滚。64 深度回放验证 2048 次乱序完成和 57344 页。没有添加磁盘写命令。

从项目根目录可按相同口径重算。续采有约 94 秒空档，不用于这张表。

```sh
python3.14 -B hes/scripts/ufs-boot-summary.py --usb-entry 4295030591 --seconds 200 private/boot-log.uvK3Ga/raw.jsonl
python3.14 -B hes/scripts/ufs-boot-summary.py --usb-entry 4295032667 --seconds 200 private/boot-log.l4UFNG/raw.jsonl
```

### 15DGbk 之后的离线改动

15DGbk 的十个队列均有完成记录，峰值 31。实机 200 秒窗口共 140,062 批，平均 47 KiB，物理读取 32.27 MiB/s。路由检查占服务计时 5.74%，即使该项耗时降为零，也解释不了与原厂顺序读峰值的差距。WindowServer 进程出现到首传的主机观测间隔为 32.52 秒，同窗 UFS 服务计时增加 17.842 秒，期间有 25,777 条命令。各工作可并发，不能把两者相减就当成渲染耗时。设备端首次成功提交到首传是另一个区间。

| 目标 | 新处理 | 离线证据与实机待查项 |
| --- | --- | --- |
| 缩短描述符准备 | [直接 DMA](../display/canoe_client.inc)在固定描述符后复用普通缓存、可写、物理地址一致的内核映射。任一页不符合就用原映射路径，随请求释放。[临时缓冲](../system/HesWindow.cpp)按需分配，每卷最多 32 个常驻槽 | [客户端测试](test-canoe-client.py)覆盖可写性、别名、缓存属性和失败回退。F7 的 `alias_pages`、`view_pages`、`alias_io`、`view_io` 记录实际分布。对照每次请求准备耗时和每页成本 |
| 减少大读的队列往返 | 同一校验组中符合条件的 224 KiB 读取用一条 READ(10) 和两个 112 KiB PRD。两段各有独立 S1 映射，共用一个任务号、一次等待、一次释放。丢失完成时一并隔离，跨组、小读和暂存路径保留原处理 | [成品 ARM64 回放](../scripts/test-ufs-linked.py)覆盖 1,536 个偏移及 DMA 排除条件。[深度回放](test-canoe-depth.py)达到 64 个在途任务、3,072 次乱序完成、114,688 页。下次比较每 MiB 的命令数、队列峰值和服务耗时 |
| 查明为什么没有启用 ESI | [ITS](canoe_its.h)按 GICR_CTLR 的 EnableLPIs 和 RWP 位区分写前占用、写前等待超时、写后挂起和未置位。写入前后合用 1,000 次轮询预算，不接管已启用的目标。参考 [Linux ITS](https://github.com/torvalds/linux/blob/master/drivers/irqchip/irq-gic-v3-its.c#L3007-L3056) | 失败时仍用 SPI 297，只有 stage 5 且 detail 3 或 6 才解释控制位。查看 `its_cpu`、`its_write`、`its_before`、`its_after`、`its_seen`、`its_polls`。BCM 读回仍缺实机确认 |
| 保留最早故障 | [并行完成路径](../display/canoe_parallel.inc)让先发布的错误保留，其他通道的取消不再覆盖原因 | 故障注入重复 100 次均保留首因。两轮窗口回放分别完成 76,146 和 25,851 次，覆盖三个卷及预读淘汰 |

没有开启存储写入。原厂实际差距要用同机、同一数据集和相同队列深度重测。当前实机数据只覆盖桌面启动期的混合读取。

### 8c78Tu 自动重启

[成品](../../private/ufs-active.8c78Tu/release/SHA256SUMS)首次进桌面后出现禁止抢占超时，见[照片与时钟对照](../DESKTOP-15DGbk.md)。下表只统计[再次枚举的 USB 4295039214](../../private/boot-log.eZYy3T/raw.jsonl)，以该实例出现为零点。[200 秒窗口](../../private/boot-log.eZYy3T/ufs-200.txt)的最后一批在 199.3 秒。两次窗口长度和实际 I/O 工作量略有不同。

| 从系统 USB 上线起 | 15DGbk 自动重启 | 8c78Tu 自动重启 |
| --- | ---: | ---: |
| WindowServer、loginwindow | 9.7 秒 | 9.5 秒 |
| 画面首传、换帧 | 42.3 秒 | 41.6 秒 |
| Finder、Dock 进程 | 68.5 秒 | 70.4 秒 |
| 物理读 / 需求读，MiB/s | 32.27 / 29.78 | 37.09 / 33.75 |
| 服务时间内吞吐，MiB/s | 55.02 | 59.38 |
| 批次 / 命令 / 峰值 | 140062 / 286669 / 31 | 144602 / 318702 / 34 |
| 描述符准备累计 ms | 1564877 | 2886 |
| 等待 S1 锁累计 ms | 365593 | 380691 |
| S1 建映射 / 撤映射累计 ms | 29858 / 69311 | 32082 / 74215 |

- 物理读和需求读分别增加约 14.9% 和 13.3%。F7 采到复用已有映射 1,550,101 页，临时映射 0 页。描述符准备累计值大幅降低，其他并行等待仍然存在。各类采样轮流上报，页数不要求同一时刻对齐。
- G5 双通道，10 个队列有完成记录，设备与控制器深度 64。未采到 MCQ 或 S1 错误，完成中断未丢失。ITS 仍是阶段 5、细节 3，1000 次轮询后目标使能未置位，ESI 未启用。BCM 已请求 127，确认值 0。不能据此宣称达到原厂性能。
- WindowServer 到首次传输 32.09 秒，同一采样窗口累计服务 17.477 秒，24,983 条命令。设备侧首次提交到首传 24.220 秒。读速上升未带来桌面进程提前，启动还包含临时 Data、服务启动及合成工作。

```bash
python3.14 -B hes/scripts/ufs-boot-summary.py --usb-entry 4295039214 --seconds 200 private/boot-log.eZYy3T/raw.jsonl
```

## Fbmf6M 离线复验

此版未刷机，最近一次实测速率仍取上表。前 200 秒内的 380691 ms 是多个工作线程累计等待 S1 锁的时间，并发等待有重叠。不能从开机耗时中直接减去该值。首传前已见 24983 条命令及累计 17.477 秒服务时间，仍缺足够证据分离 I/O 等待、进程就绪和屏幕合成各自占用的关键路径。

完整回放通过了 [MCQ 与 S1 测试](test-canoe-stack.sh)。从[成品](../../private/ufs-active.Fbmf6M/release/SHA256SUMS)解出的 ARM64 代码通过单标签双 PRD、1536 个偏移、DMA 排除范围和成对映射检查。队列实现包含 64 个异步任务。真实并发峰值、ITS、ESI 和 BCM 状态仍须依靠下一次实机采集判定。显示和触控结论见[桌面记录](../DESKTOP-15DGbk.md)。

## rJrhBU · 桌面交互调频实验

对照版 qCgifq 和实验版均保留 USB SSH、Goodix 两帧确认，关闭会阻止直接扫描的诊断条。rmYQCP 已实测触摸可用、桌面卡顿、壁纸延迟出现，当次未取得系统 USB 日志。更早的 boot-log.rZXkL3 有 15 次 PDP 读数均为模式 0，SET 计数 0。频率字段来自最近一次固件查询，无法据此判断各核瞬时负载或线程调度情况。

执行 `HES_INTERACTIVE_CPU=1 HES_USB_SSH=1 HES_HEART=0 HES_ICELAND_CA=0 bash hes/build-quiet-desktop.sh`。关闭 HES_INTERACTIVE_CPU 可恢复仅存储负载触发的策略。含 SSH 主机私钥的调试镜像只留在本机。

沿用 Stock-117 对照出的 6+2 性能域和 HES 模式 1 的请求上限 2496000、2668800 kHz，具体档位由 SCMI 表和固件限制决定。参考 [Iceland 触摸](../../iceland/package/touch/IcelandTouchProbe.cpp#L451) 和 [GPU 通知](../../iceland/package/power/IcelandCpuFreqProbe.cpp#L741)。配对后成功的活动报告请求 260 ms，GPU 上报忙碌度 55% 至 100% 时请求 220 ms。共享截止时间只延长。5 ms 采样任务独占邮箱，保留温控、存储错误撤销和固件改档保护。未改 XNU 调度器、核心亲和性或启动期全速策略。重复误触仍可能延长请求。

用 `python3.14 -B hes/ufs/test-canoe-worker.py` 回放无存储交互、重叠、到期和过热。实机对照应在相同桌面负载下核对 PDP 的 perf_sets、perf_mode、perf_error 及 peak_deci_c。用 SSH 运行 hes/scripts/hes-ssh-perf.sh 可补充进程、内存和 CPU 负载。两种采集工具需分时使用 EP0。

### rJrhBU 实机与 oThqOf 延迟对照

[刷写记录](../../private/boot-log.mHOBlJ/flash.log)显示 rJrhBU 已写入 A 槽。用户反馈启动加载时间相近，滑动和拖动更流畅，响应仍迟钝。系统 USB 未重新枚举，未取得负载、频率或帧时间。上一轮同时移除了诊断条，无法单独归因于 CPU 调频。

oThqOf 沿用上方构建参数和温控限制。正常中断仍优先，漏中断时将空闲、活动探测间隔从 16、4 个循环缩至 4、2 个循环（循环休眠 2 ms，实际时间还含传输与调度）。保留 SPI 错误退避和两次扫描确认。配对后首次按下通过过滤即在同步 HID 调用前请求提频。首次失败仍等 8 ms，重试再失败时按 16、32、64、128 ms 退避，再恢复 1 秒。

首帧全局等待仍为 64 ms。后续全局等待上限从 8 ms 缩到 2 ms，单表面写入等待从 24 ms 缩到 6 ms。到期后保留未完成目标并等刷新重试，不能读正在写入的页面。预算不等于实际端到端延迟，慢任务可能错过刷新。测试需分开比较轻点、持续拖动和启动时间。无系统日志时不推断实际 GPU 等待时长。

### OrSQiJ · 按最忙核心的负载延长提频

构建命令为 `HES_CPU_LOAD=1 HES_INTERACTIVE_CPU=1 HES_USB_SSH=1 HES_HEART=0 HES_ICELAND_CA=0 bash hes/build-quiet-desktop.sh`。对照版为 oThqOf。保留原有起始触摸提示、HID 重试和显示等待预算。两版均未通过实机性能验收。

参考 [Iceland 核心统计](../../iceland/package/power/IcelandCpuFreqProbe.cpp#L382)，用 [XNU 处理器计数](../../xnu/osfmk/kern/processor.c#L854) 的用户、系统和空闲增量计算忙碌度。每次读取前清零输出，因为 XNU 使用累加。100 ms 约为 10 个时钟单位，忽略总增量不在 6 到 20 之间的窗口。重新出现的核心先建立基准。最高单核忙碌度达到 75% 时向两组 CPU 请求已有模式 1，低于 45% 时释放负载请求。此处阈值是 HES 的实验参数。未改 XNU 的线程放置策略。

交互提示有效或 5 ms 内有至少 8 条 UFS 命令时延长观察期 2 秒，期间每 100 ms 读取一次八核计数。负载本身不能续期。完全空闲后仅运行计算且没有交互和 I/O 的任务不会自行唤醒此机制。温控和故障保护高于所有请求。用 `python3.14 -B hes/ufs/test-canoe-worker.py` 验证模拟时钟、跨回绕计数、单核满载、缺失核心、过热和超时恢复。实测应记录启动至可操作时间、同一应用冷启动时间、重复拖动响应和温度，不能用目标频率推算实际性能。

### NvNkSt · 空闲后首次触摸提前唤醒调频任务

OrSQiJ 实机在桌面加载期间画面停住，通知不消失，输入无响应。未取得系统日志，不能区分 GPU 等待、输入路径、CPU 采样或其他原因。回退 rJrhBU 的两次发送在写入之前失败，后续查询已停止。

对照 [YLP Linux 配置](../../private/honor-ylp-linux/kernel/preview.config) 和 [SCMI 实现](../../private/honor-ylp-linux/kernel/0001-linux.patch)，版本 fb56a4a。该机采用 schedutil 和固件限制，未将其 CPU 容量、频率表或调度器移植到 HES。HES 仍由单个后台任务处理两簇的 SCMI 请求，保留温度和固件限制。空闲时收到触摸提示的首次等待由 5 ms 缩短为 1 ms，已有任务不改期，后续仍按 5 ms 采样。首次窗口可能不足 5 ms，此时触摸请求独立于存储阈值。

构建使用 HES_CPU_LOAD=0 HES_INTERACTIVE_CPU=1 HES_USB_SSH=1 HES_HEART=0 HES_ICELAND_CA=0 bash hes/build-quiet-desktop.sh。保留 oThqOf 的触摸路径，恢复 rJrhBU 的 64/8/24 ms 显示等待。多项变化并存，不能单独归因。未实测响应时间。

### KWLAEn · 优先对照 Iceland 的连续合成提示

[GPU 侧](../../iceland/package/adreno840/IcelandGpuPower.cpp#L1040) 以 45 ms 识别连续提交，低占用时仍向 CPU 发出 35 的提示。[CPU 侧](../../iceland/package/power/IcelandCpuFreqProbe.cpp#L741) 区分 25% 以上的轻负载和 55% 以上的重负载。HES 渲染路径在 [prepare.py](../gpu/prepare.py#L296) 移除 gpuDcvsStart，保持单个 HFI 读取者。eOABva 仅调整接收端，渲染模式缺少事件源，不用于实测。

KWLAEn 沿用 NvNkSt 构建参数。由成功的 WindowServer 提交提供替代信号，间隔不超过 45 ms 时发出 35 的提示。多次提交可能来自同一帧，不能视为帧率或实测 GPU 占用。轻负载独立续期 180 ms，模式 3 取各簇固件参考频率上限的 62% 和 40%，仍受模式 1 上限、实际档位和固件限制约束。Iceland 使用档位比例，HES 用频率比例，两者并不等价。触摸、重负载和密集读取优先，温度异常或存储错误撤销请求。不重新开启 GPU DCVS，不读取八核负载，不改变线程放置。

离线验证覆盖成功与失败提交、45/46 ms 边界、轻重请求覆盖和降档、到期恢复、过热、SCMI 超时及显示等待。未实测桌面流畅度或耗电。

### Fj441G · 桌面禁止抢占超时诊断

KWLAEn 启动后照片显示 HES LATE PANIC，禁止抢占总时长约 12.304 ms，净时长约 12.186 ms。按 24 MHz 将屏显值换算为 295296 和 292464 tick 做模拟输入，未取得原始堆栈。[先前 USB 记录](../../private/boot-log.obOS5Q/live.txt) 的模式 1 读数为 2496000 和 1747200 kHz，不能据此把超时归因于调频。

构建参数和 CPU、GPU 策略沿用 KWLAEn。Iceland 在 board.toml 关闭该调试检查，HES 选择只在 hes-preempt-trace=1 且原阈值等于 120000 tick 时把诊断范围扩到 15 ms 以下。5 至不足 10 ms 和 10 至不足 15 ms 各自保留第一次净时长、总时长、已有回溯和恢复地址。USB F8 优先发送后一区间，累计次数覆盖两个区间。未及时读出的短区间可能不会传到主机。15 ms 起仍走原超时处理。

用 private/shim-test/bin/python -B hes/scripts/test-hes-irq.py private/ufs-active.Fj441G 重放镜像。原版同一输入进 panic 路径，新版应返回并保留长区间记录。采集后加 --events 指向同版 events.txt 解析调用位置。放宽调试阈值不能消除长临界区，不能据此判断实机稳定性。

### GQIrRX · Iceland 交互调频实验

Fj441G 已进桌面，用户反馈仍卡顿，USB 未重新枚举，缺少本次负载与帧时间。H7w2Ek 是中间构建，GQIrRX 加入匹配拒绝后的单次恢复。构建命令为 `HES_UI_POWER=1 HES_CPU_LOAD=1 HES_INTERACTIVE_CPU=1 HES_USB_SSH=1 HES_HEART=0 HES_ICELAND_CA=0 bash hes/build-quiet-desktop.sh`。移除前两个开关恢复 Fj441G 的调频策略。沿用 15 ms 禁止抢占诊断边界。

- [Iceland CPU](../../iceland/package/power/IcelandCpuFreqProbe.cpp) 和 [GPU](../../iceland/package/adreno840/IcelandGpuPower.cpp) 分别提供启动窗口、分簇阈值及 GPU 与带宽联合请求的参考。HES 用普通 SCMI 及已有 TSENS 读数。首次采样后 25 秒请求两簇模式 1，仍使用 2496000 和 2668800 kHz 的请求上限。100 ms 采样按 0–5 和 6–7 号核分别取峰值，55% 和 70% 进入，低于 35% 和 50% 退出。仅计算负载触发时模式 4、5 对应单个簇，模式 1 为两簇。连续合成叠加负载可请求两簇。持续计算不会自行延长 2 秒观察窗口。线程放置未改。
- [调频任务](../display/canoe_perf.inc) 在启动或连续合成期间请求 HES GPU 第 7 档 422 MHz、带宽索引 3。触摸或重负载提示请求第 11 档 646 MHz、带宽索引 5。空闲回到初始第 3 档 222 MHz、索引 1。请求对应[原厂表](../gpu/hes-profile.json)，并非实测。GPU 负载提示来源仍是成功提交间隔，未开启第二个 DCVS 线程。80°C、传感器异常、存储故障均撤销请求。温度来自现有 SoC 传感器，不能当作独立 GPU 结温。
- [提交锁](../gpu/archive.py) 只尝试获取，忙时下个窗口重试。[HFI 请求](../gpu/ui_vote.inc) 仅在作业完成、无待处理消息时发送。使用 ID 30，最多 20 次 100 微秒等待，实际耗时另含寄存器访问和调度。明确拒绝后关闭本轮启动的动态请求，若已有加速档且被拒绝的不是恢复请求，先尝试一次恢复。超时、错序或通道故障留在失败状态，可能中断渲染。默认不启用该实验。
- 采集后检查 MARK GMU vote 的 level、bw、rc 和 UFS PDP 模式、温度、累计写入数，对照触摸前后画面和空闲恢复。rc=0 表示收到成功回复，不代表已测量时钟。只记录前 12 次切换及故障。USB 不可用时无法据此验证。CPU 与 GPU 同时改变，不能将变化单独归因于其中一项。

## rmYQCP 触摸对照

用户确认 rmYQCP 能触摸，桌面很卡，壁纸出现慢。AvKqKc 有桌面记录，缺少同等触控验收。后续对照以 rmYQCP 为准。原镜像包含 USB SSH 和心跳开关，保留在本机。

用 `bash hes/build-rmy-control.sh` 构建当前源码对照版。HES_RMY_TOUCH 还原等桌面提交及 HID 重试策略。关闭交互升频、按核负载升频、UI 联动及小块暂存实验。保留 EP0 与触控统计。关闭 USB SSH、屏幕心跳、面板、像素检查，并用 CPU 双缓冲替代心跳模式对直接扫描的限制。此组合不能当作原镜像的实机结果。尤其注意若桌面没有继续提交，旧的触控启动逻辑仍可能持续等待。

## Yv5HJ9 桌面停止更新后的 USB 记录

同一 USB entry 4295065125 的 NiKJE3、dWsYip、mNDa4g、my8Sxi 四段采样中，18 个 WS PATH 均为 183 183 183 183 183 0 0。首末相隔 320.7 秒，最长间隔约 197 秒。窗口提交入口与返回、围栏等待与返回计数相等，不能据此定位上层线程在等什么。其他进程 GPU 提交从 3651 到 4573，HID 活动报告计数从 5304 到 16592。未确认全程无人触碰，不能直接折算误触率。

WindowServer PID 104 的 air-v3 文件打开失败记录中，30 个至少 10 位十六进制键前缀不匹配预装包，28 个在样本中出现对应临时文件打开成功。日志只含前缀且有积压，不能从这些记录推算编译时间。

HaOjVp 曾使用 HES_FLOOD_GUARD，实机反馈触摸完全无响应，现已移除此开关。以下为该实验的历史行为。1 秒内两次达到 7 指后，对持续 3 至 6 指的尾波按释放处理，距末次 3 指以上帧 500 ms 后退出。单指和双指沿用冷却与按下确认。噪声持续时可能压制真实多指输入。用 `python3 -B hes/tests/touch_publish.py` 回放，实机需对照静置时 HID 增量和单指拖动时 WS PATH 变化。

已恢复 Yv5HJ9 的过滤逻辑。连续 3 至 6 指尾波可反复延长 HaOjVp 的 120 ms 冷却，屏蔽后续单指。该次未取得 USB 日志，无法确认实机原因。touch_publish.py 已覆盖重复洪泛和尾波后的单指恢复。Yv5HJ9 曾出现桌面停更，不能作为已解决卡顿的版本。

## Yv5HJ9 无触摸对照

用 `bash hes/build-no-touch-control.sh` 离线构建。延用 Yv5HJ9 的存储、双缓冲和 CPU 策略，关闭 Goodix 及其 HID 发布，增加 USB FC 统计。无 SSH、心跳、面板和像素采样。此版只用于观察桌面，手指无法操作。通用构建的 CA 参数改为显式选择，不再跟随 AIR 包。

对照 F9 的窗口提交和 FC 的 PRESENT。present_attempts 是进入源缓冲检查的次数，deferred 为累计推迟次数。lock_busy、writer_pending、copy_changed 分别记录查询锁忙、等待写入、复制后复查失败，可能重叠。head_retries 为最近的队首重试次数，在新请求和通过源检查时清零，last_reason 是最近一次推迟的位掩码。各字段独立读取，按连续多包的变化判断。若提交停住而 head_retries 持续增加，检查 last_reason 和各分类增量。若两者均不增长，不能归因于重试循环。静态桌面可能没有新提交，需要同时观察菜单栏时钟等预期变化。此对照不能单独区分硬件、HID 和触控引起的交互负载。

### 同步计数对照

无触摸 fdbp2r 与启用触摸 vG9FZE 均采集 F9、FC、FB。使用 `python3 -B hes/scripts/present-report.py private/boot-log.目录名`，可一次传入多个目录。报告按 USB entry 和每种包独立分段，间隔超过 20 秒或计数回退时不跨段计算。n=1 只给出快照。head_retries 的 peak 是采样峰值，可能漏掉短时间内完成的重试。

实测时优先观察无触摸版，记录到 Finder 和 Dock 后保持 USB 连接，至少跨过两次菜单栏分钟变化。带触摸版先同样静置，随后单指拖动。用同样的供电、屏幕方向和等待时间。若两版均停顿，可排除 Goodix 输入是停顿的必要条件。若只在打开触摸后出现，则还需区分 Goodix、HID、触摸 GPI 路由以及用户操作带来的负载。F9 计数相等并不代表用户态线程正常，也不能判定 GPU 已完成全部工作。

### fdbp2r 无触摸实测

用户确认桌面和壁纸最终都加载，耗时较长，菜单栏时钟正常更新。boot-log.pspXYZ 设备计时首次 WS 成功 17.386 秒、首次传输和退休 46.195 秒。Yv5HJ9 首次退休 46.797 秒。此时间不代表壁纸完成。随后同一 USB entry 4295138042 的 boot-log.VyFh2W 短时采到 WS 提交停在 120，boot-log.ZeN0jG 前 63 秒提交从 120 到 123，送显尝试从 134 到 137，累计推迟仍为 32。该段不支持无限重试。初次启动约 193 万页附近 S1 等待累计约 840 秒，为多线程累计，不能换算为启动延迟。后续先用 vG9FZE 对照触摸，再独立验证小块暂存。

### 小块读取独立对照

`HES_STAGE_SMALL=1 bash hes/build-no-touch-control.sh` 构建无触摸小块暂存对照。未指定开关时仍默认为 0。与 fdbp2r 比较时，先按 USB 首次枚举对齐，再分别比较首帧、Finder 和 Dock 到达时间，以及接近同一读取页数的累计 S1 等待。不要将累计等待视为用户可见耗时。fdbp2r 的 [USB 相对时间报告](../../private/boot-log.pspXYZ/ufs-comparison.txt) 显示首次采到 WindowServer 15.7 秒、换帧 46.8 秒、Finder 和 Dock 92.4 秒。前两者之间有 21570 条全系统存储命令，未区分发起进程。壁纸完成时间须另行观察。

### gqlsQq 实机反馈

用户确认桌面加载体感无改善。[USB 报告](../../private/boot-log.bJtkpX/ufs-comparison.txt) 首次换帧 46.4 秒，Finder、Dock 和 GPU 提交首次同时可见 75.6 秒。末段报告需求读取速率 32.10 MiB/s，fdbp2r 为 32.19 MiB/s。不能用进程出现时间推算壁纸完成时间。

[事件记录](../../private/boot-log.bJtkpX/events.txt) 中 sig=9 ns=20 code=3e9 共 23 条，fdbp2r 为 11 条。本次 tick 32478 到 39620 的 WS PATH 样本均为 75，tick 39945 记录 WallpaperControl 退出，40830 采到 76。需区分扩展超时与壁纸服务本身，空闲无触摸时提交不增长也不能判定卡死。

### 桌面停顿与超时对照

运行 `python3 hes/scripts/desktop-watchdog.py private/boot-log.{pspXYZ,bJtkpX}`。按首个 EP0 样本对齐，共同 224.17 秒内两版分别收到 11、23 条 Watchdog 退出。首次退出在 203.8、183.8 秒，各自从首次退出起 20 秒内为 9、11 条。前版采集在首批退出后约 20 秒结束，无法比较第二批。USB 收到时间受排队影响。

gqlsQq 接收时间 153.6–194.3 秒内 WS PATH 入口和完成均保持 75，PRESENT 样本保持 77/7，其他进程 GPU 提交从 927 到 3493。未见该路径内部积压。下一次应记录壁纸服务和扩展各自的完整启动名、PID、运行时间与等待状态。当前 EXEC 仅覆盖 PID 小于 256，退出名来自 p_comm，不能据此确认壁纸服务退出。

## 2026-12-25 · UFS 完成队列短等待实测

两次实机使用同一 `vG9FZE` 底包和同一触控策略。构建时 `HES_CQ_WAIT=measure` 保留 `IODelay`，`HES_CQ_WAIT=spin` 在 19.2 MHz 条件下轮询原始计数器。开关默认关闭。E1 只统计 `CanoeLatency::pause` 中 1 和 4 微秒的请求，累计时间包含等待中间被调度走的时间。`waitQueue` 和 `wait` 的 44 微秒与 1 毫秒等待不计入 E1。见[桌面、触控与时钟对照](../DESKTOP-15DGbk.md)。

| 系统 USB 枚举后前 210 秒的完整批次 | `vHEsMQ` 原路径 | `cSj5ll` 限次轮询 |
| --- | ---: | ---: |
| E1 请求累计 / 实际累计（µs） | 556046 / 8086267 | 657784 / 694014 |
| E3 批次数 / 累计服务（秒） | 146056 / 125.02 | 145139 / 132.55 |
| E3 平均服务（毫秒/批） | 0.856 | 0.913 |
| F4 累计释放 IOVA | 276409 | 304260 |
| F6 等锁 / 安装 / 撤销（秒） | 423.135 / 32.420 / 75.204 | 884.831 / 35.610 / 81.199 |

`cSj5ll` 首批 EP0 数据后 92.2 至 106.1 秒之间，F9 入口和返回均保持 22，FE 编程和确认均保持 20。其间 E2 的 93.84 至 106.06 秒窗口物理读取 385.44 MiB。E1 的 97.29 至 104.19 秒窗口内共 20096 次短等待，累计 22131 µs，没有一次达到 44 µs。这段时间在首次采到 Finder 和 Dock 之前，不能用作拖动手势时长。

按接近的回收量交叉检查。原版 F4 序号 3548 的累计释放为 276409，其前后 F6 序号 3500 和 3628 的累计等锁为 414087 和 423135 ms。轮询版 F4 序号 3292 的累计释放为 275540，前后 F6 序号 3244 和 3372 对应 702217 和 724225 ms。批次大小、并发度和触控动作不同，不能据此判定轮询导致竞争增加。

下一步可在 `HesUfsDomain::map/release` 分开统计请求数、等待和持锁耗时，细分 `CanoeS1::Ops::update` 的发布、`syncAsid`、上下文核验。比较同一工作量下持锁时间和排队线程数，独立记录应用启动与壁纸可见时间。保留严格同步失效、异常隔离、命令超时及故障广播，先看各阶段实测占比。

### E0 S1 分段诊断实测 · 2026-12-25

`HES_S1_DIAG=1` 为可选诊断，默认关闭。`uBKouQ` 在序号模 128 为 0 时返回 E0。前两项 `map_calls`、`release_calls` 按锁外返回路径计数，包含失败。`lock_wait_ms` 与 F6 共用等待计数源，单位为毫秒。旧草稿的 32 位微秒不够用，`cSj5ll` 到第 382 秒已有 5,611,823 毫秒累计等待。并发线程的等待互相重叠。

其余四项为不重叠的锁内累计微秒。`update_us` 计 `mapCoherentPages` 及 `Tables::update` 进入发布回调之前的工作，`publish_us` 计发布，`sync_us` 包含 `syncAsid` 内部的所有权核验，`validate_us` 计入口和回调中其余上下文核验。未计入分配器等开销，各计数独立采样。F6 保留安装与撤销总耗时，切勿直接相减不同时间点的累计量。时钟无效或超出字段容量时保留普通 DA，任一锁内阶段累计到约 71 分 35 秒会超出 32 位微秒范围。诊断没有修改超时、屏障、同步失效、隔离或回滚。

复查 `cSj5ll` 的连续样本。首批 EP0 后第 271.738 至 282.148 秒，F6 4524 → 4652 等锁增加 440521 ms，安装和撤销增加 2959 和 6466 ms。同批 FB 4516 → 4644 中候选 383、HID 活动 216、抬起 7、错误 0。相邻 F4 在 266.62–276.78 和 276.78–287.15 秒分别多释放 22117 和 22601 个 IOVA。269.17–279.42 秒 F9 返回和 FE 确认分别增加 39 和 38，后一个相邻窗口均增加 51。各组采样边界不同，不能推算单次触摸耗时，也未覆盖十几分钟后的失效。

### uBKouQ 实测与 SKNhPI 回收对照 · 2026-12-25 至 26 日

用户在主机 23:48 操作，拖动跟手很多，应用仍打开得很慢。取 [do5xsee3](../../private/boot-log.do5xsee3/raw.jsonl) 内连续、同槽、未回退的样本，首批 EP0 为 0 秒。各列使用各自严格落在窗口内的首尾样本，精确时间及序号见[分段记录](../../private/hes-revoke.WTfocJ/intervals.txt)。每次等锁均值用 E0 等锁增量除以映射和回收调用增量之和。F6 计全部安装与撤销，E0 计四段，用同一 E0 的四段之和作百分比的分母。

| 首批 EP0 后区间 | E0 平均等锁 ms/次 | E0 同步 / 其他核验 | F6 安装 / 撤销增量 s | F4 释放增量 | E2 物理 / 需求 MiB/s |
| --- | ---: | ---: | ---: | ---: | ---: |
| 0–210 秒 | 1.00 | 55.15% / 44.45% | 27.61 / 64.25 | 224055 | 29.12 / 26.19 |
| 210–360 秒 | 1.23 | 54.93% / 44.69% | 23.36 / 53.10 | 190739 | 38.82 / 35.68 |
| 6–10 分钟 | 2.20 | 55.15% / 44.46% | 45.22 / 102.44 | 387508 | 47.13 / 43.34 |
| 10–15 分钟 | 4.06 | 55.22% / 44.36% | 58.96 / 133.68 | 459702 | 41.20 / 37.86 |
| 23:48 这一分钟，含在 6–10 分钟内 | 2.72 | 55.04% / 44.54% | 11.98 / 26.76 | 90298 | 53.26 / 50.19 |

另按各文件内部首尾样本分别统计。续采 `TyyZJ1` 的物理读取 11.18 MiB/s，E0 等锁平均 4.196 ms/次。用户反馈断触后单独采集的 `As2mBG` 中物理读取仅 0.53 MiB/s，E0 等锁平均 0.093 ms/次，四段时间合计只占窗口 4.71%。此时 850 份 HID 活动报告对应的相邻显示样本仅确认 3 次换帧。不能把存储对照版当作断触修复。

E0 序号 0–14976 的四段增量依次为 1.976、0.179、291.113、234.756 秒。`syncAsid` 含自身的所有权读回，与其余上下文核验合计占已测四段的 **99.59%**。独立的 F6 序号 44–15020 安装和撤销合计 532.174 秒。两者的量级相符。23:48:03.466–59.220 的 E0 四段累计 45.06 秒，占所在窗口的约 81%。多个线程累计等待 599.096 秒，不能换算成某个应用启动耗时。等锁在数秒内可大幅波动，长窗口均值在上升，无法用排队持续下降解释跟手改善。

#### 一次同步回收两笔已完成读取，默认关闭

[SKNhPI](../../private/hes-kernel.SKNhPI/release/HES-E9-4K-OD-SMP-HWSCHED-Render-boot_a.img) 只在 `uBKouQ` 的配置上增加 `HES_S1_PAIR_RELEASE=1`，依赖 `HES_S1_DIAG=1`。没有刷写。SHA-256 为 `e2119d80f9e1e365fd8236614720223139e0ff389fe25e8c46e41c1be41dd454`，`vG9FZE` 底包前缀和 FAT 内核以外字节保持不变，压缩区余 97856 字节。

- [客户端](../display/canoe_client.inc)区分实际入队和未提交回滚。仅单映射、已入队、确认完成的请求能在[域锁](../display/canoe_s1.inc)前发布凭据副本。持锁者最多再取一份已就绪的副本，不等搭档。双 PRD、未入队、未完成以及原调用者还未取走结果的同索引新一代均走原路径。
- 沿用 `CanoeS1::release` 对两份租约逐一检查代次及地址，统一发布、同步失效、核验，成功后才释放索引。两个调用者一直保留各自固定的描述符，均须取得原域锁。联合撤销失败时双方均返回失败并走隔离路径。未改映射安装、触控、CPU 策略、屏障、超时和磁盘读写权限。
- D8 在序号模 128 为 3 时取样，panic 优先。依次为成功的单份回收、原有双 PRD 回收、新合并回收、取走同伴处理结果的调用、同索引忙回退、完成未确认、失败调用。后四项可能重叠。无错误的连续窗口可用 `revoke_joined` 增量估算节省的同步次数。E0/F6 仍按每个调用计时，取结果的线程也会等锁。
- [回放](test-canoe-s1-diag.py)将 1、2、3、63、64 笔完成分别同时置于锁前，133 笔共执行 68 次同步，覆盖同索引复用、双 PRD、回滚、超时、所有权丢失、错误代次、错误地址、故障状态及未完成。ASan/UBSan 和 12 轮 TSan 通过。该排队程度是测试条件。实机应分别核对 D8 合并比例、单位工作量的 E0 同步及等待、F4 故障、应用点击至可用时间和拖动。

```sh
HES_KERNEL_ONLY=1 HES_GOODIX=1 HES_CQ_WAIT=measure HES_S1_DIAG=1 HES_TOUCH_DIAG=1 HES_S1_PAIR_RELEASE=1 bash hes/build-rmy-control.sh
PYTHON=python3.14 bash hes/test-offline.sh --sources
python3.14 -B hes/scripts/test-ufs-image.py private/hes-kernel.SKNhPI
```

## 2026-12-26 · S1 上下文批量回读与四路合并回收

E0 实机数据（do5xsee3）显示每笔回收的同步约 213 µs、核验约 184 µs，S1 锁内 99.6% 时间仍在逐寄存器 MMIO 回读与 TLBSYNC/等待上。本版在按页 TLBIVAL 基础上继续削减锁内回读与同步次数：

- [context-io.h](context-io.h)：新增 `readContextState`（一次读 FSR/control/TCR/TTBR0，按需跳过 TBR）与 `readGr1Pair`（一次读 CBAR0/CBA2R0），各用一次 `fence()` 完成快照；原 `contextRead`/`readGr1`/`faultStatus`/`readContext64` 保持不变，USB/GPI 等其他路径不受影响。
- [canoe_s1.h](canoe_s1.h)：`CanoeS1::current` 改用批量回读（保持 Full/BeforeInstall/Owned 三档检查项与隔离码 14 不变）；[canoe_s1.inc](../display/canoe_s1.inc) 的 `contextOwned` 合并 `hesGrPage` 三个寄存器与 GR1 成对回读，一次屏障后再比较。字段集合与失败隔离语义不变，仅去掉重复 `dsb`。
- 四路合并回收：`CanoeS1::maxJoined=4`（当时软件对单批可回收映射租约的限制，和硬件队列深度分开）。`CanoeS1::Ops` 维护最多 3 段 deferred `TlbRange`；`releaseMany` 支持本笔加最多 3 个伙伴在一次发布、一次按页 TLBIVAL/TLBSYNC 中一起回收；`HesUfsDomain::release` 在持锁时收集最多 3 个别的 `Ready` ReturnSlot，成功后置 Done/失败置 Failed。`revokes[Joined]` 现在按“合并的伙伴租约数”累加（每个伙伴省一次同步，故 133 笔同时完成回放由 68 次 drains 降到 39 次）；`Answered` 仍是取走完成结果的调用次数（133 笔回放为 98）。
- 测试：`test-canoe-s1-diag.py` 保留队列化 1/2/3/63/64 笔并发、失败隔离、D8 计数与回退路径，四路合并后断言 `Joined=Answered=98, Solo=1`；`test-canoe-s1.cpp`、`test-tlb.cpp` 不变通过；`test-ufs-image.py` 改查 `releaseMany` 符号下的两次 `Ops::update` 调用及 `Ops::update` 内联的 +0x620 页失效。
- 验证：`PYTHONPATH= bash hes/ufs/test.sh` 全通过；内核只读构建 `private/hes-kernel.oMo5nH/kernel.macho` 通过 `verify.py`、Goodix 镜像测试和 `test-ufs-image.inspect()` 链接仿真（单标签/双 PRD、1,536 偏移、DMA 排除、四路合并路径）。**未刷写设备**；批量回读、TLBIVAL 与四路合并的实机收益/兼容性仍需下轮授权启动后对比 E0/D8/F6。

## 2026-12-26 · 回收按页 TLBIVAL（参考 ArmSmmu4K / Linux io-pgtable-arm）

上游 ArmSmmu4K（Adreno740 与存储驱动在用）在解除不超过 512 个 4 KiB 叶页时逐页发 TLBIVAL（SMMUv2 CB +0x620，AArch64 格式：VA[55:12] 在 43:0，ASID 在 63:48），只在更大的映射或拆分 L2 块时用 TLBIASID；[ArmSmmu4KLive.c](../../upstream/kits/ArmSmmu4K/ArmSmmu4KLive.c) 说明每次 unmap 发 TLBIASID 会把整个 ASID 的 TLB 清空。Linux io-pgtable-arm 的 unmap 同样逐页失效。HES 的 S1 原先每次回收都调用 `syncAsid(io,0)`，E0 实测 `syncAsid` 与上下文核验占已测等锁段的 **99.59%**；每次释放都会顺带清掉其余在途租约的翻译缓存。

- [context-io.h](context-io.h)：新增 `tlbInvalidateLeaf`（64 位写 +0x620，与现有 +0x20/+0x28 相同的设备内存写路径）和 `contextFence`；未放宽原有寄存器白名单。
- [tlb.h](tlb.h)：新增 `syncAsidPages(io, asid, ranges, count)`。合法 4 KiB 对齐且总页数不超过 512 的 1~2 段范围按页发 TLBIVAL，批量写后一次屏障，再走原有 TLBSYNC（0x7f0=`UINT32_MAX`）/状态轮询/所有权复核；超过 512 页或范围异常仍回退 TLBIASID。`syncAsid` 保持原实现不变（USB 测试桩仅友元该函数）。
- [canoe_s1.h](canoe_s1.h)：`CanoeS1::Ops::update` 的解除路径改用 `syncAsidPages`；成对/合并回收时第一份解除先记录待同步范围，第二份一起对两段范围下发 TLBIVAL 和一次 TLBSYNC。映射路径语义不变（不加映射期失效）。
- 测试：`test-tlb.cpp` 覆盖单/双范围 TLBIVAL 编码、顺序、屏障、ASID 回退（>512 页、未对齐、空范围）和所有权丢失；`test-canoe-s1.cpp` 计数 1,792 次单页 TLBIVAL、1 次回退页和成对回收 56 页 TLBIVAL，drains 仍与原来一致；`test-ufs-image.py` 改为检查 `Ops::update` 内联了 +0x620 的页失效路径且不再调用 `syncAsid`。
- 验证：`PYTHONPATH= bash hes/ufs/test.sh` 全通过（ASan/UBSan、S1 诊断、181cf 差分 81,920 例、live.dtb SMMU 路由/一致性检查）；内核只读构建 `private/hes-kernel.2c5lJC/kernel.macho` 通过 `verify.py`、Goodix 镜像测试及 `test-ufs-image.inspect()` 链接仿真（1,536 偏移与 DMA 排除、成对 S1 与 64 任务路径）。**未刷写设备**，实机 TLBIVAL 硬件支持与收益需等下轮授权启动记录 D8/E0/F6。

## 2026-12-26 · 深度队列自适应自旋等待（参考 Sheng CompletionWait.h）

- [canoe_latency.h](canoe_latency.h)：新增 `spinBusy=6`；`delayUs(attempt, irq, busy)` 在可等待中断且 `busy>=6` 时直接返回 `voteUs`（44 µs deadline，立即按完成中断休眠），跳过 1/4 µs 短检查；轮询等待（`irq=false`）、无中断或浅队列保持原有分级和 512 次等待上限。
- [canoe_mcq.h](canoe_mcq.h)：`pump` 等待时传入本泵在途计数 `live`；[canoe_parallel.inc](../display/canoe_parallel.inc) 的 `Lane::wait` 改为传入原子 `host->live`（两车道合计在途数）；[canoe_io.inc](../display/canoe_io.inc) 的 `waitQueue`/`wait` 增加 `busy` 参数并透传给 `delayUs`。
- 测试：`test-canoe-latency.cpp`、`test-canoe-waits.py`（含 `HES_CQ_WAIT=1/2` 三档）新增浅/深队列、轮询、单流与既有分级断言；`test-canoe-mcq.cpp` 记录 `wait` 传入的在途数并断言深度 1..16 的 `maxBusy`；`test-canoe-parallel.py`/`test-canoe-depth.py` 测试桩同步签名。
- 验证：`PYTHONPATH= bash hes/ufs/test.sh` 全通过；单独运行 `test-canoe-parallel.py`、`test-canoe-depth.py`、`test-canoe-dispatch.py`、`test-canoe-waits.py` 通过；内核只读构建 `private/hes-kernel.EaeiY0/kernel.macho` 通过 `verify.py`、Goodix 镜像测试和 `test-ufs-image.inspect()` 链接仿真。**未刷写设备**；实机队列深度下 CPU 占用与完成延迟需下轮授权对比 E1/E2 的 `deadlines/irq_sleeps/short_checks` 计数。

## 2026-12-26 · WB-IS 一致性映射评估（参考 Sheng SmmuTakeover.h / NativeUfs.cpp）

结论：HES 现有 S1 已具备等效 WB-IS 共页属性，**不移植 Sheng 的 1 GiB 全地址身份映射**。

- HES [tables.h](tables.h) 叶项 `flags=(3<<53)|0xf47` 已含 SH=Inner Shareable（bits 9:8=3）、AttrIndx=1；[canoe_s1.h](canoe_s1.h) 写 MAIR0=`0xf404ff44`（attr1=`0xff`，Normal WB RWA）、TCR=`0x803518`（coherent walks）；固定池用同属性 identity 叶项，客户页经独立 `0x110000000` 窗口映射，live.dtb 也声明 `dma-coherent`。Sheng 的 1 GiB 身份块主要省去逐页映射和失效，但会取消 HES 按租约限制 UFS DMA 可达页的所有权/隔离语义，且需要 ATOS/硅上 snoop 探测与失败回退，风险高于当前收益。
- 继续保留显式 S1 映射 + 按页 TLBIVAL/TLBSYNC + `dc civac` 维护与所有权复核；本轮未改 S1 属性、CBAR 或 TCR。

### 点按后的存储活动与 CPU 调频

`bash hes/build-launch-io.sh` 在 waGVja 的双通道触控和 Iceland 调频基础上启用 `HES_LAUNCH_IO`。未改变 GPU 请求时长、触控算法、UFS 队列或系统启动项。

- 输入回调记录设备时钟，只有调频线程写入性能请求。开机加速结束后，若输入后 500 ms 内新增至少 96 条 UFS 命令，且有一次采样达到 16 条或 CPU 忙，申请 1600 ms 加速。两次申请至少间隔 3200 ms。命令是系统级总量，后台工作也可能满足条件，不能将每次触发认作打开应用。
- 达到 74°C 立即限制请求，回升需连续 400 ms 不高于 70°C。间隔超过 25 ms 的采样不算连续。80°C、传感器无效或存储故障仍立即撤销加速。原有固件限频、域所有权和恢复判定保留。
- `MARK LAUNCH` 的 input 和 ms 使用同一设备开机时钟，分别表示输入提示和加速申请。ops 为从首个输入后采样开始累计的命令，busy 为两簇忙碌位图，warm 为限档标志。与同一轮的 GUI exec、相同 PID 的首次 GPU 提交分别对照。提交时间无法证明窗口已显示。USB 文本队列可能滞后，不能直接拿接收时刻相减。
- 旧版 M4cAUD 在 tick 145684 到 149307 的连续 E0 样本中新增 6258 次映射，同步和上下文核验合计约 2.35 秒，累计等锁约 0.88 秒。计数覆盖系统全部活动，并发等待有重叠，不代表单个应用耗时。本次未改变内存映射或跳过校验。

### 20–56 KiB 请求暂存

`bash hes/build-medium-io.sh` 沿用应用启动调频版，加上 `HES_STAGE_MEDIUM=1`。在已取得校验表、无缓存前后缀、无预取、整页且处于同一校验组的 5–14 页读取中，尝试借用既有暂存池。在队列锁内按 112 KiB 区域从尾部填充，至少保留两个完整区域。容量不足时在提交前返回原有客户端 DMA 路径。提交后若完成失败，直接报错，不会再次提交。借用的数据仍逐页验证，复制后才归还。相邻请求沿用现有双 PRD 合并逻辑，不等待后续请求。

`MARK STAGE` 记录累计尝试、暂存入队数和对应页数。统计点在入队之后，三个计数分开读取，可能包含并发更新。入队不代表成功完成。实机应比较相同工作量的 S1 映射次数、等锁和同步耗时，以及应用真正可交互的时间。复制成本和缓冲竞争可能抵消部分收益。

```sh
python3.14 -B hes/ufs/test-canoe-dispatch.py
python3.14 -B hes/ufs/test-canoe-parallel.py
CHECK_WIDE=1 CHECK_MEDIUM=1 CHECK_EVICTION=1 python3.14 -B hes/system/test_window_io.py
```

离线三卷回放开启校验表淘汰时完成 25218 次请求。相邻 5–14 页合成测试中，20 次借用对应 10 次硬件命令完成，按逆序归还。这里使用 MCQ completed 计数，pairs 也会受队列深度影响，不能单独用于计算合并次数。

### 应用进程启动时的补充加速

`bash hes/build-exec-io.sh` 基于 zBw39p。系统设置、Safari、备忘录、计算器、预览和文本编辑在 exec 时发布一个绝对时间戳，现有调频线程在后续采样中读取，不由 exec 发硬件请求。仅接受此前 6 秒内有触摸、启动时不在加速期、采样延迟不超过 600 毫秒的事件。保留原 3200 毫秒冷却间隔，成功后 CPU 加速 1600 毫秒，受原有温控和存储故障保护。GPU 策略不变。MARK EXECBOOST 记录请求，不代表硬件升频成功或窗口可操作。

zBw39p 的 4295212008 记录中，两个 System Settings exec 在最近 LAUNCH 之后分别相隔 2956 和 2038 毫秒。test-canoe-worker.py 用这两段间隔回放，前者等 244 毫秒后可以申请，后者在冷却结束前过期。记录中的输入只能用于时间关联，无法判断点击目标或首窗出现时刻。

## 2026-12-26 · 双 PRD 读取的联合回收

以每次 USB 枚举为起点，限制在前 120 秒。物理读速率由采样区间内的物理页增量计算，包含预读。按需读速率单独计量。下表使用最后一个可用的 E0 累计样本，将等待总时长和四个锁内阶段之和分别除以同一包的映射与回收调用总数。等待线程可以重叠，累计值不能直接加到开机时长上。

| 构建与 USB 实例 | 物理读 MiB/s | 按需读 MiB/s | 每次等锁 µs | 每次锁内计时 µs |
| --- | ---: | ---: | ---: | ---: |
| [BLgGIP 4295225571](../../private/boot-log.yRFi5p/ufs-4295225571-120.txt) | 33.84 | 28.24 | 80.18 | 194.53 |
| [4TLHyq 4295230135](../../private/boot-log.nkP2xf/ufs-4295230135-120.txt) | 34.72 | 29.18 | 103.38 | 198.04 |
| [4TLHyq 4295231037](../../private/boot-log.nkP2xf/ufs-4295231037-120.txt) | 34.34 | 28.80 | 112.10 | 201.00 |
| [on5SIR 4295232834](../../private/boot-log.AKES7a/ufs-4295232834-120.txt) | 32.41 | 27.14 | 208.12 | 198.44 |
| [YUdK1j 4295235192](../../private/boot-log.Xu0qh1/ufs-4295235192-120.txt) | 32.07 | 26.82 | 79.98 | 191.24 |

五次收发均为 G5 × 2，MCQ 和存储错误计数为零。on5SIR 的 20,438 次映射和 20,438 次回收共等锁 8,507 毫秒。同步和校验分别占用 4.534 和 3.531 秒。启动负载有差异，尚无相同负载下的原厂读速率。Stock-117 的两条互连路径与七个 BCM 资源通过离线核对。实机请求发出后读回为 0，带宽是否生效仍待证实。

YUdK1j 的 16,810 次映射和 16,810 次回收共等锁 2,689 毫秒。每批平均服务时间为 0.604 毫秒，上版 0.602 毫秒。D8 记录 703 笔合并伙伴应答和 411 笔单独回收的双段请求。首帧传递标志从 28.5 秒提前至 27.3 秒，Finder 和 Dock 标志从 52.2 秒提前至 50.2 秒。不同启动的读量与映射调用数不同，本次等锁较少，尚无持续吞吐提升的证据。

[回收入口](../display/canoe_s1.inc)允许已提交且已确认完成的双 PRD 读取和其他完成项一起撤销映射。持锁者只取已经就绪的整笔请求，最多四个映射，空间不足时跳过整笔。两段映射均按值保存在槽位内。调用方始终等到同步结果明确才归还描述符。未提交的回滚单独执行。[映射管理](canoe_s1.h)在整组成功后才归还占用位，任一代次、所有权、地址或同步异常都隔离该域。D8 的 joined 按伙伴命令计数，双段伙伴同样只省一次同步。on5SIR 旧版样本中有 835 笔单独回收的双段请求，不能假设它们全部有可合并的伙伴。

[并发回放](test-canoe-s1-diag.py)覆盖两笔各 56 页的读取。112 个叶页失效、一次 TLBSYNC、四段均解除才算通过。另测空间不足、旧响应占槽、未提交、代次失配、超时和丢失所有权。12 轮 ThreadSanitizer 通过。可用以下命令复查同一 USB 实例和主机回放。

```sh
python3.14 -B hes/scripts/ufs-boot-summary.py --usb-entry 4295232834 --seconds 120 --gui-flags private/boot-log.AKES7a/raw.jsonl
python3.14 -B hes/ufs/test-canoe-s1-diag.py
```

## 2026-12-26 · 应用冷启动时借用 15–28 页缓冲区

[YUdK1j 实机日志](../../private/boot-log.Xu0qh1/live.txt)中，系统设置第一次 exec 记录为 215678 毫秒，最近一次 LAUNCH 记录中的 input 为 214266 毫秒。其间第 249 次翻帧提交前等了 1223886 微秒，面板锁存又用 11259 微秒。后两次启动与附近输入时间相隔 88 和 75 毫秒。输入时间只用于相关性分析，不携带应用目标。用户反馈首次开窗超过 3 秒。[翻帧报告](../../private/boot-log.Xu0qh1/frames.txt)按 USB 和翻帧序号去重，100 个样本中位数 67.47 毫秒。新计时不参与旧版 FLOW/TAP 源帧关联。

用设备时钟复核。[启动报告](../../private/boot-log.Xu0qh1/launch-aligned.txt)以 FF 包中的 mach_ms 包围 input 和 exec，要求相邻计数连续、时钟不倒退、原始计时与 mach_ms 增量一致。随后分别选取包围两侧 FF 的 E2 和 E0 计数。各窗口覆盖整个系统及邻近活动，不能归到单个应用。USB 传输事件存在排队延迟，先前的 465.55、238.57 和 233.33 MiB 均来自主机接收窗口，不用于比较点按时负载。

| 系统设置 | 附近输入至 exec | warm | FF 设备时间 ms | E2 包序号 | 全系统物理读 / 按需读 MiB | E0 映射 / 回收 | 等锁总计 |
| --- | ---: | ---: | --- | --- | ---: | ---: | ---: |
| 首次 | 1412 ms | 1 | 211340–216510 | 4098–4258 | 200.14 / 178.27 | 1013 / 1013 | 272 ms |
| 第二次 | 88 ms | 0 | 339743–344909 | 7042–7202 | 213.00 / 182.09 | 263 / 263 | 59 ms |
| 第三次 | 75 ms | 0 | 444803–449721 | 9730–9890 | 94.38 / 79.76 | 76 / 76 | 6 ms |

E0 比 E2 稀疏，跨度更长。首次申请加速时受温控限制。首次输入后 4352 ms，VM4K 记录 free 为 896 页，当时仍有超过 40 万页可用。时点晚于 exec，无法据此推断开窗前内存耗尽。

[服务核对](../../private/boot-log.Xu0qh1/policy-audit.txt)确认两个测试版的 Data 种子相同，配置中的 29 个标签在原盘中均存在，14 个在 LaunchDaemons，15 个在 LaunchAgents。镜像仅有系统级 disabled.plist。实际仍观察到 coresymbolicatio 和 mediaanalysisd 分别至少 1408 和 256 MiB 的延迟逻辑写入，不是物理 UFS 写入。首次点击附近前者没有新跨档标记。另有 [136 条不同 PID 与短名组合的启动约束退出](../../private/boot-log.Xu0qh1/pressure.txt)，原因见 [XNU reason.h](../../xnu/bsd/sys/reason.h#L316)。退出消息存在排队和丢失，无法用接收时刻推断其阻塞了哪次点击。未更改服务或签名策略。

运行 `bash hes/build-touch-io.sh` 选择对照版。原始平板构建默认保留 5–14 页策略。仅在 Dock 已启动且最近 6 秒内收到触控提示时，完整且未命中缓存的单段 15–28 页读取才会额外尝试暂存。该时间窗内的后台请求也可能受益。只有没有排队请求且至少三个完整区域空闲时才借用其中一个，保留其余两个。繁忙时立即回到客户端 DMA，已入队的请求不因窗口过期而撤销。跨校验组、读前取、已有缓存前后缀和双段路径沿用原逻辑。校验或传输失败时直接报错，不再发起一次读取。保持原有逐页校验，不增加预测缓存复制。新增 MARK STAGEUI 单独记录这批请求的尝试数、暂存入队数和页数，不能当作完成次数。

主机回放命令如下。时间边界、缓冲区保留、损坏数据、短写、读失败和整包内已链接的 ARM64 分支都必须验证。

```sh
python3.14 -B hes/ufs/test-canoe-dispatch.py
python3.14 -B hes/ufs/test-canoe-parallel.py
CHECK_TOUCH_STAGE=1 CHECK_WIDE=1 CHECK_MEDIUM=1 CHECK_EVICTION=1 CHECK_ADAPTIVE=1 CHECK_TABLES=1 CHECK_AHEAD=1 python3.14 -B hes/system/test_window_io.py
```

## 2026-12-26 · 原厂 Android 只读对照和 macOS 手动测速

这台 HES-W00 的 [11.0.0.117 原厂读数](../../private/stock-ufs.FbJtvE/direct.txt)为 XBSTOR XBUSC1B5AAATH3、规格 0x0410、收发 G5 × 2、Rate B。[块队列](../../private/stock-ufs.FbJtvE/info.txt)为 mq-deadline，设备深度 63，最大请求 1024 KiB，sda 预读 1024 KiB，dm 预读 512 KiB。硬件配置无法直接给出应用速度。

Android 使用现有的 dd 和系统分区文件，按 1 MiB 顺序读到 /dev/null。没有安装程序、写测试文件、改系统参数或清缓存。尝试 iflag=direct 时返回 EINVAL，以下为普通文件读。sda 第三字段的增量乘 512 后换算为十进制 MB，参见 [Linux 块计数说明](https://docs.kernel.org/5.18/block/stat.html)。dm 计数仅供交叉验证，不与 sda 相加。块层统计包含后台流量，压缩、预读和缓存都会影响两列数值。

| [首读样本](../../private/stock-ufs.FbJtvE/matched.txt) | 文件 MB/s | 覆盖两次采样的 sda MB/s | sda 读取 MB |
| --- | ---: | ---: | ---: |
| 单路 64 MiB | 617.54 | 615.18 | 67.58 |
| 4 路各 48 MiB | 1489.50 | 1027.14 | 139.43 |
| 7 路各 40 MiB，第一组 | 2753.20 | 1728.53 | 185.37 |
| 7 路各 40 MiB，第二组 | 3467.68 | 1451.28 | 123.70 |

[另一组 7 路整文件读](../../private/stock-ufs.FbJtvE/results.txt)共取 1391.32 MB 文件内容。读取任务耗时 482.154 ms，sda 增加 913.00 MB，按任务时间折算 1893.59 MB/s，preload-verity 增加 905.92 MB。第二遍 sda 只增加 0.03 MB。该组计时不含前后采样，未测裸盘上限。原始记录见[等量读取](../../private/stock-ufs.FbJtvE/measure-matched.txt)及[系统预装文件读取](../../private/stock-ufs.FbJtvE/measure-preload.txt)。prod1 的 /product/app 位于 overlay 层，未纳入对比。

运行 `bash hes/build-ufs-meter.sh` 在触控暂存版上加入桌面「UFS 只读测速」。登录不会运行。手动打开后只读[已核对文件大小的系统资源](../../private/boot-log.Xu0qh1/read-files.txt)，按上述三档分别首读和重读，重复运行可能已命中缓存。首读指本次测试的第一遍，不保证没有缓存。文件速率按读取任务用时换算。设备速率使用两次 HESReadMeter 快照之间实际完成的 4096 字节页和设备计时器差值，覆盖全系统及额外采样开销。若 zsh 时钟不可用，则两列都用快照间隔。短读、错误、计数回退和时钟变化均停止测试。两端文件系统、解压和完整性校验不同，不能从这些数值推导裸盘性能比例。

驱动在查询时采集计数，保留原有读取和逐页校验路径。Dock 出现后最多每 250 ms 记录一次 MARK UFSMETER，消息可丢失，其他注册表查询也可能触发。主机报告只展示相邻计数差，分组和文件速率以平板结果为准。

```sh
python3.14 -B hes/scripts/desktop-watchdog.py --launch private/boot-log.Xu0qh1
python3.14 -B hes/scripts/test-guest-ufs-read.py
python3.14 -B hes/scripts/test-desktop-watchdog.py
```

## 2026-12-26 · oAg5s6 实机读速与发热排查

[本次启动记录](../../private/boot-log.HmeDJm/comparison.txt)从 USB 接通开始。前 120 秒混合物理读取 33.88 MiB/s，按需 28.50 MiB/s，平均服务 0.608 ms，每次映射或回收等锁 77.74 µs。前一版 YUdK1j 为 32.07、26.82、0.604 和 79.98。本次更早打开应用，不能把这一次差值全部归给暂存。最后一组 STAGEUI 快照中 2048 次尝试有 1294 次入队，共 25144 页。收发 G5 双通道，未见 MCQ、存储、S1 错误或隔离。

[系统设置](../../private/boot-log.HmeDJm/launch.txt)附近的输入、温控下的加速请求和 exec 分别在 145515、145584 和 145953 ms，输入至 exec 为 438 ms。用户反馈开窗仍超过 3 秒。FF 包的设备时间为 140947–146533 ms，E2 2434–2594 全系统读取 345.16 MiB。该事件在主机收到时，设备已接近测速时段。请勿用接收时的 E2 559.34 MiB 代表应用读量。[翻帧样本](../../private/boot-log.HmeDJm/frames.txt)共 98 个，中位数 64.93 ms，最大 12664.36 ms。首个关联样本 123 在 358954 µs 后提交，22210 µs 后锁存，无法确认对应的画面内容。

[手动测速](../../private/boot-log.HmeDJm/meter.txt)获取 7 个快照。下表列出读量最大的三个相邻间隔。按顺序及字节量推测对应各组首读附近，缺失的采样可能将首读、重读和组间准备合并。没有文件级精确分组和独立的应用读取速率。MB/s 用十进制计。

| 推测组别 | 全系统设备读取 MB | 采样跨度 s | macOS MB/s | Android 相近文件量 sda MB/s |
| --- | ---: | ---: | ---: | ---: |
| 单路 | 89.293 | 0.528693 | 168.89 | 615.18 |
| 4 路 | 233.923 | 1.325974 | 176.42 | 1027.14 |
| 7 路 | 342.725 | 1.616751 | 211.98 | 1451.28–1728.53 |

[测速前后](../../private/boot-log.HmeDJm/meter-io.txt)设备时钟 189.58–196.39 秒。FF 锚点 186.14–192.11 和 192.11–197.62 附近的两个 E0 周期中，分别执行 1623 和 2273 次映射及等量回收，累计等待 683 和 3347 ms。两侧相邻周期为 10 和 2 ms。并发等待可以重叠，累计时间不能从测速或应用耗时直接扣除。后续存储实验应在不改变调频的对照组上复查映射锁和暂存池。

[温度与调频](../../private/boot-log.HmeDJm/thermal.txt)共 109 个有效 F1 样本，最高传感器读数 73.7°C。USB 后第 300–360 秒，触控帧计数在 304.2–358.8 秒保持不变，物理读取在 300.3–358.8 秒增加 2435.07 MiB。11 个样本中 8 个六核域读回 2.8992 GHz。两个域低档也曾读回 1.6704 和 1.7472 GHz，最高分别为 2.8992 和 3.1296 GHz。F1 取调频线程缓存，不能推算精确驻留时长、功耗、外壳或电池温度。原策略的 prime 请求上限 3250000 kHz，FA 的 cap_khz 为 4396800，后者是驱动上限与固件限制合并的结果，仍需核对频点表和正式回读。

## 2026-12-26 · 桌面 CPU 调频对照版

[bash hes/build-balanced-io.sh](../build-balanced-io.sh) 沿用 oAg5s6 的存储、触控、显示和启动项。参考苹果的 [QoS 指南](https://developer.apple.com/library/archive/documentation/Performance/Conceptual/power_efficiency_guidelines_osx/PrioritizeWorkAtTheTaskLevel.html)、[XNU 线程分类](https://github.com/apple-oss-distributions/xnu/blob/main/osfmk/kern/sched_prim.c)和[热状态响应](https://developer.apple.com/library/archive/documentation/Performance/Conceptual/power_efficiency_guidelines_osx/RespondToThermalStateChanges.html)。本机用骁龙 PDP SCMI 和 TSENS，以下时间与频率为本机实验参数。未替换调度器、指定线程落核或安装苹果平台控制器。

- [提交入口](../system/HesWindow.cpp)仅在正常优先级请求入队前采样当前线程。使用 [perfcontrol_class_t](../../xnu/osfmk/kern/kern_types.h) 和 [thread_get_perfcontrol_class](../../xnu/osfmk/kern/sched_prim.c)，通过异步工作线程转交的请求可能已经失去原始类别。未提升任何线程或 I/O 优先级。
- [策略](canoe_perf.h)仅在 Dock 被观察到且原启动保护期结束后启用。保留原 260 ms 触控和 1600 ms 启动请求。交互后 4 秒内，若最近 250 ms 有 UI 或 User Initiated 提交，已有 CPU 请求可保留至 2496 / 2668.8 MHz。此信号不能单独发起加速。其余时段限制驱动自身请求到 2000 / 2200 MHz，具体档位由固件表决定。
- [调频线程](../display/canoe_perf.inc)在 TSENS 达到 65°C 后撤销普通后台 CPU 加速，连续一秒不高于 60°C 才恢复，超过 25 ms 的采样缺口会重新计时。原 74°C 限制、80°C、传感器失效和存储故障保护优先。恢复只释放自己的请求，保留固件接管的档位。GPU 调频与面板刷新率不变。
- MARK OPP 只记录固件表最大值、驱动 cap 以及 cap 内超过 4 GHz 的最高超大核频点。表项不保证允许请求或实际运行。MARK DVFS 约每 10 秒报告一次工作线程采样数、后台样本、近期高优先级读样本、降低请求次数、撤销后台请求次数和峰值温度。计数按工作线程活跃采样计算，空闲停采时不代表整段时间。
- 用 `python3.14 -B hes/scripts/desktop-watchdog.py --thermal private/boot-log.HmeDJm` 复核。对照时先记录桌面静置，随后复测系统设置。不应把跑测速时的温度直接和静置温度比较。观察是否出现开窗变慢、后台作业拉长、watchdog 增多或设备读速下降。

## 2026-12-26 · VsgqZt 复测和连续大读暂存

[本机第二轮测速](../../private/boot-log.6wyzuR/meter.txt)仍为全局 UFS 计数，USB 4295240150，计时用设备的 19.2 MHz 时钟。只收到了四个有效快照，无法还原完整的 13 次查询或单独认定 7 路吞吐。

| 相邻快照的间隔 | 物理读取 | 十进制平均速率 |
| --- | --- | --- |
| 0.333179 s | 84.378 MB | 253.25 MB/s |
| 0.748040 s | 210.682 MB | 281.65 MB/s |
| 0.942549 s | 316.002 MB | 335.26 MB/s |

此前 oAg5s6 对应的三个较大间隔约 169、176、212 MB/s，后台负载和采样点不同。两次均明显低于原厂同机文件测试中 7 路 sda 统计的 1,451–1,729 MB/s。不要用缓存内的文件数据量换算总线极限，或据此单独归因 CPU 调频。[附近 5.83 秒的全局计数](../../private/boot-log.6wyzuR/meter-io.txt)共读 690.66 MiB，映射和回收各 3,183 次，累计等锁 8,834 ms、同步约 578 ms、重验约 522 ms。等锁可跨线程重叠。

对照 [Iceland 暂存路径](https://github.com/UniXNU/UniXNU-iceland/blob/ed9dc17c91cfc994d755c8bc76c2de70aed3c20d/package/IcelandUfs.cpp#L183-L230) 和 [Sheng 的一致性探测](https://github.com/UniXNU/UniXNU-sheng/blob/2840883f7901d4f23364deb09225954b1392f8d1/drivers/ShengUfs/NativeUfs.cpp#L1223-L1239)。本机保持既有 DMA、S1 映射、校验表和只读限制，不照搬跨机型的缓存属性。HES_STAGE_STREAM=1 只允许 Dock 就绪后、队列空、没有缓存前后缀、位于同一校验组内的整 56 页客户端读取，在四段空闲时借用两段已映射的 112 KiB 缓冲。至少留两段供其他需求使用。仅提交前允许退回旧路径，提交后两段都要收尾并重新校验。MARK STAGEPAIR 反映尝试与获准次数，完成数以数据路径为准。

MARK METER2 增加查询序号，突发额度 16，之后每 250 ms 恢复一次。只有同次 USB 连续 13 个快照且没有其他查询干扰时，才有依据按测试脚本区间分组。保留兼容旧 UFSMETER 的读取器。用 [test-ufs-linked.py](../scripts/test-ufs-linked.py) 和 [三卷回归脚本](test-canoe-stack.sh) 对照真实生成的内核与模拟后端。[km5OEU](../../private/ufs-active.km5OEU/release/preflight.txt) 为存储单项对照，未刷写。高位内存和异步换帧候选沿用同一存储策略，实机对照时须记录缓存、后台工作、热状态及点按时刻。


## 2026-12-26 · 8NDuel 实机分组测速与四笔双段回收

[USB 4295246653](../../private/boot-log.peYFUX/combined/meter.txt) 收到 q=4..16 共 13 次连续 METER2 查询。用户确认启动了一次桌面只读测速。按该脚本顺序、无其他查询插入的前提分组，单位 MB 为十进制。所有磁盘读量均为设备全局值，包含后台读和预读。

| 工作组 | 首读设备时间 | 物理读量 | 物理读速率 | 复读物理读量 |
| --- | ---: | ---: | ---: | ---: |
| 1 × 64 MiB | 268.752 ms | 86.348 MB | 321.29 MB/s | 0.397 MB |
| 4 × 48 MiB | 456.028 ms | 209.297 MB | 458.96 MB/s | 0.119 MB |
| 7 × 40 MiB | 683.123 ms | 305.480 MB | 447.18 MB/s | 0.537 MB |

单路物理读量约为文件大小的 1.29 倍，四路和七路约 1.04 倍。复读只有少量设备读取，不能代表设备带宽。[原厂同机 Android](../../private/stock-ufs.FbJtvE/matched.txt)使用另一套系统文件，七路同请求量且设备读量覆盖测试的记录约 1451–1729 MB/s。当前仍有明显差距。

[相邻全局计数](../../private/boot-log.peYFUX/meter-io.txt)覆盖约 5.54 秒，含整个测试和周边工作。物理读 671.07 MiB，按需 653.32 MiB，映射与回收各 2590 次。累计等锁 6359 ms，可在线程间重叠。同步 519512 µs，重验 470194 µs。D8 加入和取回均增加 1025，busy 增加 164，未完成和错误无增量。[前 120 秒](../../private/boot-log.peYFUX/comparison.txt)的每次映射或回收平均等锁由 VsgqZt 的 77.89 增至 215.56 µs，命令数由 147462 降至 126179。启动工作量不同，不能单凭每秒物理读量评价速度。

[YkNyaZ](../../private/ufs-active.YkNyaZ/release/preflight.txt) 为独立离线候选，未写入设备。构建入口为 [build-four-reads.sh](../build-four-reads.sh)，成品 SHA-256 为 `b89235e905c03c9e4bfa5094fdcf45a6035354085089ce73ffa223a5f310b906`。HES_S1_FOUR_READS 扩大单次同步处理的映射上限，从 4 段到 8 段。一次最多回收 4 笔已经完成的命令，每笔最多 2 个 PRD，每段最多 28 页。只收集就绪项，不额外等其他命令。按页失效并逐项重验后才归还，保留上下文、归属和失败隔离检查。[控制器](canoe_s1.h)复用 pending 存储，避免叠加大块栈数组。[回收路径](../display/canoe_s1.inc)稀疏记录超过四段的 MARK S1BATCH。Dv9BLD 保留四段上限。

[ASan 和 UBSan 测试](../../private/s1-four.oplK8w/diag-inplace.txt)中，3、4、5、32 笔双段读同时完成时，同步次数由 2、2、3、16 降至 1、1、2、8，逐页失效次数相同。[两版 ARM64 成品回放](../../private/ufs-active.YkNyaZ/revoke-comparison.txt)检查实际写入范围、第五笔留待后续、失效租约及同步失败隔离。[三卷回归](../../private/ufs-active.YkNyaZ/stack-final.log)通过。实机应另测首读、超四段合并频率、每次等锁、同步和校验耗时并检查故障。离线合并的比例不能直接换算成实机加速。
