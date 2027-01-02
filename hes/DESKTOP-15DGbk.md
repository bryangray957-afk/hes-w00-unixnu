# HES-W00 桌面、触控与重启记录

设备为 HES-W00（canoe），目标系统为 macOS 27.3（26C5035r），4 KiB 内核页，临时 Data，自动登录 hes。**15DGbk 和 8c78Tu 均未通过桌面验收**。GPU、触控和存储有多处改动，不能把整个差异归于某一项。

**cdSceD 和 HyCcrc 各实测一次，均未通过桌面验收。** 前一版公开源码见 [UniXNU-Honor-Win-Pad 提交 0704659](https://github.com/xiangyongjun/UniXNU-Honor-Win-Pad/commit/070465914fa5c314834aa65000eff9c53aa1f9c3)。本机新增的改动和下列私有镜像未上传。

## UztKXT 平放持续误触与事件队列 · 2026-12-26

**实机未通过。** 用户确认自开机至 00:43:13 没有操作，先看到桌面未完整显示，随后桌面持续自行乱点。为避免叠加动作，未再要求点击或拖动。没有可用的单击到应用可操作时间、拖动跟随和抬手样本。

主机 UTC+8 [操作日志](../private/hes-uzt.qYUrrs/actions.log)记录 00:33:16 仅发送一次 `UztKXT` 到 `boot_a`。自动只读探测 `super` 返回 `unknown command`，发送和写入 `boot_a` 均返回 `OKAY`，退出码 0。主机因探测失败字样在激活前停止。重查同一 fastboot 实例 `4295178472`，A 的重试数已从 0 变为 7。未重刷，00:33:59 激活 A 一次并复核 7，00:34:00 重启一次。[本次启动采集](../private/boot-log.BOSIWz/raw.jsonl)从重启前开始，先前的 `rD47tq` 只记录了 fastboot。系统 USB `4295179208` 于 00:34:34.968 枚举，EP0 从 00:34:36.712 至 00:43:56.565。设备 EA 首次提交和换帧分别为 17.618、45.885 秒。主机从系统枚举到首次见 Finder 和 Dock 的标志用了 94.1 秒。

用户确认手动结束。末批 `READ 4 [] EP0 e00002ed (0 bytes)`，27 个包，连续标记为假。00:43:56.777 端口为空，00:44:46.234 见 fastboot `4295179895`。没有跨末批或换代取差。采集不足 20 分钟，未采到 panic。FF 69 个样本，硬件、Mach、日历各前进 556.083 秒。FD 末样本系统 watchdog `0x3e9` 累计 63，未据此归因。

### 静置与停帧窗口

[分段脚本](../private/hes-uzt.qYUrrs/windows.py)及[结果](../private/hes-uzt.qYUrrs/windows.txt)按各槽独立取差。时间为主机接收批次。FB 活动包含移动，不可换算为点击次数。初次见配对时已有 267 次未确认通知，以下区间未再增加。

| 计数 | 00:36:17.725–00:37:22.767，65.042 秒 | 00:36:17.725–00:43:13.096，415.371 秒 |
| --- | ---: | ---: |
| DC 有效帧 / FB 有候选帧 | 9452 / 9452 | 60666 / 60666 |
| FB 活动 / 全抬起 / HID 错误 | 2268 / 55 / 0 | 5115 / 181 / 0 |
| DF 点数溢出 / 未确认帧 | 52 / 293 | 185 / 718 |
| DC 同步通知入口 / 返回 / SPI 错误 | 2323 / 2323 / 0 | 5296 / 5296 / 0 |
| D6 严格扫描 / 严格确认通过的触点 | 8431 / 170 | 23859 / 340 |
| D7 第 2 代入队尝试 / 丢弃 | 2322 / 0 | 5285 / 0 |
| D7 非空样本 / 样本数 | 0 / 9 | 0 / 49 |

[时间线](../private/boot-log.BOSIWz/desktop-timeline.txt)和[停帧报告](../private/boot-log.BOSIWz/watchdog.txt)显示 00:40:12.142–00:40:29.795 的 F9 提交返回保持 585，FE 换帧保持 537，WindowServer PID 106 的 BSD 返回增加 3551。其内 00:40:14.162–00:40:22.719 的 FB 新增活动 86、全抬起 3。D7 新增 87 次入队尝试，0 次丢弃，读指针 10224 → 11928，两端均空。独立采样不能逐条匹配。没有观察到队列持续满载，仍不能断言每个事件均完成分派或定位上一版的重放。

### 启动静置校准实验

[0vyHrw](../private/hes-kernel.0vyHrw/release/HES-E9-4K-OD-SMP-HWSCHED-Render-boot_a.img) 的 SHA-256 为 `e138df41d8d1aab5d6d393248e29e7ae1d300657376a392767028d1c4475cc34`。在 `UztKXT` 基础上新增默认关闭的 `HES_TOUCH_QUIET_START=1`，要求 `HES_TOUCH_STABILITY=1`。保持队列诊断，关闭合并回收。原版以 8 帧建立基线，之后绝对偏差大于阈值一半的单元停止跟踪基线。用持续偏移可以合成每帧都有候选的现象。没有采集本机原始矩阵，实机成因仍待确认。

- [Goodix::parse](package/HesGoodix.cpp) 在行列中位数校正后，将已完成 8 帧预热的矩阵合计取两段各 128 帧，学习期间不产生触点。按矩阵类型、单元和正负方向独立存峰值。仅扣除两段均出现且超过半阈值的共同幅度，剩余量按原阈值和确认规则处理。大偏移消失时不应留下反向假触点。放弃原基线时同时丢弃对应学习结果，完成后不重新学习。读帧循环开始 4 秒后还未完成则在下次整帧读取前放弃实验。启动时需平放不触摸，两段均有真实触点可能降低局部灵敏度，后发的新干扰也可能漏过。
- D5 在 FB 取样，槽 41 输出训练矩阵数、使用校准的矩阵数、原有种子帧数、全部种子被去除的帧数、剩余正向和负向种子帧数、丢弃的校准份数。种子是达到阈值的单元，尚未检查连通区域大小，正负可同时出现。完成时 `THP BUS QUIET` 打印帧数和阈值，超时为 `THP QUIET EXPIRED`。D6、D7 保持各自独立口径。
- [离线回放](tests/goodix.cpp)给两对单元持续偏移，另加 158 次孤立干扰。后 944 帧原版均活动，实验版仍有 158 帧候选、0 帧活动。同位置再按、反向信号、持续按住、拖动、抬手、取消、独立矩阵和超时均通过。两种寄存器布局的成品回放均验证静置、同位置按压和抬手。[离线测试](../private/hes-uzt.qYUrrs/offline-final.log)与[检查记录](../private/hes-uzt.qYUrrs/verify.log)已保存。等长替换 `vG9FZE` 内核，前缀及非内核 FAT 未变，压缩区余 97488 字节，未重跑整包 preflight。

## uBKouQ 静置误触与恢复后的停帧 · 2026-12-26

**桌面仍未通过验收。** 用户报告手离开后，旧点击、拖动或窗口动作陆续重放。前次采集结束于 00:04:18.253，恢复发生时没有连续记录。复核 USB 实例 `4295175998` 后另采了 [s8LTG8](../private/boot-log.s8LTG8/watchdog.txt)，主机 UTC+8 时间从 00:10:50.549 到 00:13:56.075。仅在这次采集内部取差。

用户确认平放且不触摸一分钟。按主机批次时间取 00:11:56 至 00:12:51 的内部样本，见[复查脚本](../private/hes-hid.k6CBdM/windows.py)和[分段结果](../private/hes-hid.k6CBdM/windows.txt)。

| 同槽区间 | 实测增量 |
| --- | --- |
| FB、DF、DC 00:11:56.017–00:12:47.318 | 7390 个有效帧，5597 帧有候选，4015 帧未确认，1676 次按下保护，97 次点数溢出，96 次完整读帧失败，SPI 错误 0 |
| 同一组 FB 27556–28964 | HID 活动 121，全抬手 59，通知入口和返回各 180，HID 错误与未确认返回均为 0。11 个相邻区间各有活动和抬手 |
| F9、FD、FE 00:11:59.515–00:12:50.822 | 提交返回保持 6597，换帧保持 6293，WindowServer PID 105 的 BSD 返回增加 585 次，未退出 |
| F9、FE 00:10:54.091–00:13:56.075 | 约 182 秒提交及换帧均无增长。FF 硬件、Mach、日历均前进 181.998 秒 |

静置期间确有误报。活动报告包括移动，全抬手表示这一份报告没有活动触点，两者都不能按点击次数解读。已有数据没有证明哪一层积压，也无法区分用户看到的每个动作来自旧输入还是静置误报。[HES 生成的触摸路径](package/build_goodix.py)只保留当前帧、上一组已提交的触点和重试标志。`submitReport` 返回未覆盖事件队列或桌面消费。DE 的丢弃计数属于诊断日志。

### 两个独立实验开关

开关默认关闭，均依赖 `HES_TOUCH_DIAG=1`。沿用 `uBKouQ` 的存储配置，关闭 `HES_S1_PAIR_RELEASE`。保留原有两帧确认、已按下触点的一次缺帧保护、溢出处理和抬手路径。

- `HES_TOUCH_STABILITY=1` 在 [Goodix::qualify](package/HesGoodix.cpp) 中观察未确认的候选。在最近 32 次解码中，若至少 8 次发生候选消失或位置跳变，对每个新触点独立要求连续 5 次观测，相邻两次每轴位移最多 48 像素。次数降到 2 以下或等于 2 时，后续新触点回到两帧确认，进行中的严格确认不缩短。缺帧补偿不参与新触点确认。快速点按或快速起拖有可能被延后或漏掉，需在实机评估。D6 在 FB 冻结并于槽 39 发出，依次记录总扫描、有中断的扫描、严格模式扫描、进入次数、推迟确认、严格确认通过、连续至少两次后中断。后三项按触点计数。
- `HES_HID_QUEUE_DIAG=1` 在[独立工作线程](package/HesInput.cpp)每约一秒取一次触摸接收端引用，释放触摸锁后遍历其子树。只对唯一活跃事件服务和唯一打开的事件服务用户客户端读取 [DebugState](package/HesHidQueue.h)，不用私有结构偏移，不读事件内容。D7 在槽 43 返回最近一次完整快照。`hid_sample` 为采样序号，`hid_status` 低 8 位表示状态，高 24 位为观测代次。服务、客户端、可读状态改变或计数回退均换代。其余五项为入队尝试、丢弃、队首、队尾、通知尝试。仅 `ready` 且同代、序号和设备时间递增的连续样本可作差。缺包、多个匹配、不可读或旧版日志均不推断为零活动。

`desktop-watchdog.py --timeline` 显示 D6、D7 和各自增量。默认报告在 F9 不变期间统计 D7 入队、丢弃、非空采样数和读指针变化。指针可回绕，采样相等不能证明期间从未消费，读取队列也不能证明窗口系统完成分派。复测时先标记静置一分钟，再分开记录单次点击、持续单指拖动、抬手和再次静置。比较误报、误拒、队列和桌面提交，覆盖至少 20 分钟。

### 本地镜像及离线验证

以下为构建时记录，`UztKXT` 后续实测见文首，`M9kvwz` 未刷。未重跑整包 preflight。以 `ufs-active.vG9FZE` 为底包等长替换内核，复核前缀和 FAT 中内核外字节未变。[验证摘要](../private/hes-hid.k6CBdM/verify.log)和[最终测试](../private/hes-hid.k6CBdM/offline-final.log)已保存。

| 本地镜像 | D7 诊断 | D6 加强确认 | SHA-256 |
| --- | --- | --- | --- |
| [UztKXT](../private/hes-kernel.UztKXT/release/HES-E9-4K-OD-SMP-HWSCHED-Render-boot_a.img) | 开 | 开 | `7226b9753d4b3d4dc3f8554e4fb758eb00828aeae8d58f21bf1e32725c47c7b0` |
| [M9kvwz](../private/hes-kernel.M9kvwz/release/HES-E9-4K-OD-SMP-HWSCHED-Render-boot_a.img) | 开 | 关 | `28c3346c5a8acfb56e1c9c3dd119e93c901a5dbf3c81d5681119d4dc2c010e49` |

每版 [Goodix 回放](tests/goodix.cpp)在单帧噪声之后输入 800 组 2–4 帧合成脉冲，原规则确认 800 组，加强规则确认 0 组。[触控到 HID 回放](tests/touch_delivery.py)在 7 ms 间隔下，输入 100 组四次有触点、两次空白的合成脉冲。一次缺帧保护能让原有 20 ms 检查通过。原规则产生 200 份 HID 报告，加强规则为 0。持续移动、抬手和安静后再次按下均通过。没有实机坐标或原始矩阵，合成结果不能直接当作实机降噪率。两版成品均通过校验和、IRQ、Goodix 两种寄存器布局、UFS 1536 偏移回放。队列统计键在打包的 IOHIDFamily 字符串段中存在，能否读到实际客户端和完整字典仍待实测。

## uBKouQ 实机复现，触摸无响应时菜单栏时钟仍走 · 2026-12-25 至 26 日

**未通过桌面验收。** 用户在主机 23:48 操作时觉得拖动跟手很多，但打开应用非常慢。随后报告无法触摸、时钟继续走，并确认于 00:01 做了操作。没有精确到秒的按下、抬手、点击及应用可用时刻。以下均为主机 UTC+8 批次时间。

系统 USB `4295175998` 在同一端口的三个文件分别分析。首段 [do5xsee3](../private/boot-log.do5xsee3/raw.jsonl) 从 23:41:09.609 到 23:56:09.649，旧采集进程退出。续采 [TyyZJ1](../private/boot-log.TyyZJ1/raw.jsonl) 从 23:57:20.126 到 00:01:09.635，缺约 70.48 秒。间隔 8.09 秒后另有 00:01:17.729–00:04:18.253 的[断触复测 As2mBG](../private/boot-log.As2mBG/watchdog.txt)。没有跨文件相减。

| 观察区间 | HID 活动 / 全抬起增量 | 同步通知入口 / 返回增量 | WindowServer 提交返回 / DPU 换帧增量 |
| --- | ---: | ---: | ---: |
| 首批 EP0 后 0–210 秒 | 4949 / 51 | 5000 / 5000 | 554 / 539 |
| 6–10 分钟 | 4420 / 32 | 4452 / 4452 | 1731 / 1711 |
| 10–15 分钟 | 3124 / 85 | 3209 / 3209 | 2755 / 2566 |
| 23:57:20 至 00:01:09 续采 | 3330 / 85 | 3415 / 3415 | 380 / 347 |
| 00:01:25.880–00:02:21.856 首次复测窗口 | 592 / 21 | 613 / 613 | 0 / 0 |

各列取窗口内部同槽首尾差，活动报告包含移动。23:48:34.090–53.234 收到 1055 份活动报告和 3 份抬手，23:48:31.786–51.537 FE 确认换帧 1738 → 1914。同期 [S1 锁内计时及离线对照](ufs/CANOE-MCQ.md) 显示较强存储竞争，不知道具体应用占了多少。

断触复测的关键证据如下。

- 00:01:27.048–00:02:18.316，FB 序号 21028–22436，读帧循环增加 12306 次，完整帧成功 7624 次、失败 2 次，SPI 错误为零。1639 帧候选中有 741 帧未确认。活动通知 592，HID 活动报告 592，同步通知含抬手 613 次全部返回，未确认返回和 HID 错误均未增加。00:01:36.348–41.006 单段就有 428 份活动报告。保留两帧确认和单次溢出保护。
- 覆盖上述区间的 F9 入口、获锁和返回都停在 6475，FC 尝试和延迟保持 6947 / 776，FE 编程和换帧保持 6171 / 6171。WindowServer PID 105 的 BSD 返回从 711530 到 720699，退出为零，Dock 也有调用。00:02:26.487 FE 增至 6172，随后约 56 秒未再增加，其内又有 101 份活动和 4 份抬手报告。00:03:27.215 FE 增至 6173。复测约三分钟内仅确认三次新换帧，对应主机 00:01:25.880、00:02:26.487、00:03:27.215 的采样。这种低频换帧与用户观察到的时钟更新相容，计数无法辨认屏幕内容。
- 同一首窗的 E0 只增加 1716 次映射、1716 次回收和 271 ms 累计等锁，平均每次 0.079 ms。高负载启动期的锁竞争不足以解释本次断触。首段、续采 FF 的硬件 / Mach / 日历时间增量分别为 897.037 / 897.037 / 897.038 秒和 227.805 / 227.804 / 227.805 秒。断触复测 FF 为 177.069 / 177.069 / 177.068 秒。三段有效 TSENS 样本峰值分别为 48.6°C、54.0°C 和 55.2°C，均未采到 panic。FD 全系统 `0x3e9` 计数从首段末 42 到续采末 43，未证明与断触关联。
- 首段退出文本中有 89 条 `ns=1 code=e`，对应 [XNU 持续内存压力](../xnu/bsd/sys/kern_memorystatus.h)。`hidd` 的一条 `ns=1 code=9` 对应空闲退出，后续触控仍曾可用。队列有丢弃，退出文本可能延迟。不能据此认定 `hidd` 未重启或某个进程导致断触。

[HesInput.cpp](package/HesInput.cpp) 中 `pairSeen` 只记曾经配对，`hes_hid_report` 只记 `submitReport` 返回。下一步优先查当前触摸设备下的事件服务、打开的用户客户端以及 [IOHIDEventServiceUserClient](../IOHIDFamily/IOHIDFamily/IOHIDEventServiceUserClient.cpp) 的入队、丢弃和队列消费进度。需区分驱动已脱离、事件未入队、使用者没有取走和取走后桌面未提交。没有改 Goodix 阈值或据此禁用系统内存保护。

`ufs-boot-summary.py --gui-flags` 可在 DA 槽被占用时读取 EB 和带版本标记的 FB 中的同源 GUI 标志。旧报告默认口径保留。按此选项从 USB 枚举计时，三版 `vHEsMQ`、`cSj5ll`、`uBKouQ` 首见 Finder 和 Dock 分别为 102.2、113.6、77.3 秒。`uBKouQ` 设备 EA 首次成功提交 17.866 秒、首次换帧 46.745 秒。均不能代替壁纸可见及点击到窗口可用时间。

```sh
python3.14 -B hes/scripts/ufs-boot-summary.py --gui-flags --usb-entry 4295175998 --seconds 210 private/boot-log.do5xsee3/raw.jsonl
for d in private/boot-log.{do5xsee3,TyyZJ1,As2mBG}; do
    python3.14 -B hes/scripts/desktop-watchdog.py "$d"
    python3.14 -B hes/scripts/desktop-watchdog.py --touch "$d"
    python3.14 -B hes/scripts/desktop-watchdog.py --timeline "$d"
done
```

## 触控拖动和 UFS 短等待对照 · 2026-12-25

**两版均未通过。** 用户在 `vHEsMQ` 上观察到拖动反应非常慢、壁纸未出现。在 `cSj5ll` 上拖动和应用仍慢，壁纸仍未出现。尚无具体应用从点击到窗口可用的计时。两次操作次数和时刻不相同。

### 后续现场反馈与诊断候选 · 2026-12-25

用户此前补充启动几分钟后桌面会流畅一些，但仍然迟钝并卡顿。继续运行十几分钟后，触摸又完全没有反应。此前反馈缺少对应的 USB 采集、触摸阶段计数或应用时间戳。本次复测见文首。

`uBKouQ` 已于主机 23:40:33 刷入 `boot_a` 并重启一次。用户反馈“还是老样子”，未通过桌面验收。[本次采集](../private/boot-log.do5xsee3/raw.jsonl) 使用端口 `17825792`，fastboot `4295175813`，系统 `4295175998`。原等待 `HES_CQ_WAIT=measure` 保持不变。启用默认关闭的 `HES_S1_DIAG=1` 和 `HES_TOUCH_DIAG=1`。计时定义见 [E0 分段诊断](ufs/CANOE-MCQ.md)。

DC 在 FB 同时取样，经 DF 后发送，依次为读帧循环醒来次数、短探测次数、SPI 错误、成功解码并完成处理的帧数、完整帧处理失败次数、同步通知入口和返回次数。包含抬手及取消，不记录坐标和触点 ID。停在 `baseline` 只说明基线曾就绪。观察 `desktop-watchdog.py --touch` 连续窗口中的线程进度、通知和 HID，再用 `--timeline` 分别对照 F9/FE 和存储各阶段。仅凭空闲时没有下发 HID 或送显，不能判定断触。

### 原等待与短轮询对照

两版共用 `vG9FZE` 底包、Goodix 两帧确认和单次溢出保护。生成的 `display/HesProbe.cpp` 仅 `HES_CQ_WAIT` 不同。两次仅写 `boot_a`，重激活 A 槽后重试计数 0 → 7，各重启一次。fastboot 尝试读取 `super` 返回 `unknown command`，随后 `boot_a` 发送和写入均为 `OKAY`。`5ndw0bsv` 在发送时断线，`z4xravo8` 在查询型号时断线，两者均无写入记录。

以下取每次系统 USB 枚举起 **210 秒** 内的完整批次。每个计数取本组最后一份样本，组间时刻不同。EA 行使用设备自身计时，Finder 和 Dock 行使用主机首次收到完整批次的时刻。USB 轮询、丢包及文本排队会影响后者。首次换帧不能说明壁纸已经显示。

| 指标 | 原等待 `vHEsMQ` | 短轮询 `cSj5ll` |
| --- | ---: | ---: |
| 本地记录与系统 USB 实例 | [9e98qe1l](../private/boot-log.9e98qe1l/ufs-210s.txt) · `4295173277` | [07zw1d7a](../private/boot-log.07zw1d7a/ufs-210s.txt) · `4295173844` |
| 重启时间（UTC+8） | 22:52:16 | 22:58:17 |
| EA 首次成功提交 / 首次换帧（秒） | 18.672 / 47.091 | 18.376 / 47.164 |
| 首次看到 Finder 和 Dock（秒） | 110.0 | 116.1 |
| E1 计时次数 / 平均实际等待（µs） | 548726 / 14.74 | 617113 / 1.12 |
| E1 至少 44 µs / 回退次数 | 3380 / 0 | 1 / 0 |
| E2 物理读取 / 需求读取（MiB/s） | 34.56 / 31.34 | 37.12 / 34.02 |
| F6 等 S1 锁 / 安装 / 撤销（累计毫秒） | 423135 / 32420 / 75204 | 884831 / 35610 / 81199 |
| F9 入口 / 返回 | 126 / 126 | 211 / 211 |
| FE 编程 / 换帧确认 | 126 / 126 | 206 / 206 |
| FD WindowServer 退出 / 全系统看门狗 0x3e9 | 0 / 16 | 0 / 7 |
| FB 触点帧 / 活动报告 / 全抬起报告 / 错误 | 1939 / 336 / 16 / 0 | 2703 / 1140 / 53 / 0 |
| DF 溢出 / 未确认 / 频率限制 | 17 / 1425 / 193 | 23 / 1013 / 601 |
| DF 活动通知 / 返回时尚未确认 | 336 / 0 | 1142 / 2 |
| PDP 有效样本中的 TSENS 峰值 | 48.6 °C | 49.0 °C |

### 能定位到哪一层

- [Hephaestus 的 UFS 等待实现](../reference/UniXNU-Hephaestus/devices/baldur/package/BaldurUfs/NativeUfs.cpp)提供短轮询和中断休眠的对照思路。HES 只对 1 和 4 µs 的 CQ 等待试用计数器轮询，要求 19.2 MHz，最多读 512 次，保留原 44 µs 和 1 ms 休眠。E1 实测短等待明显缩短，首次换帧只差 73 ms。单独改变这段等待未解决拖动、壁纸和应用慢的问题。两次均只有一轮实测，不能把吞吐量和看门狗计数的差异归因于该开关。
- `vHEsMQ` 在 22:55:26.130 至 22:55:33.534 的连续 FB/DF 样本间有 55 份活动通知、55 份活动报告和 1 份全抬起报告。邻近的 22:55:24 至 22:55:31 之间 F9 仅多 1 次返回，FE 换帧确认总数保持 107。采样边界错开，不能逐帧计算触控到显示的延迟。其后 22:55:33.534 至 22:55:40.730 的 164 帧候选触点与未确认增量相等，没有新增活动通知。无手指在屏证据时，不能把这些候选都算作漏触。
- 两版都采到 `MARK THP SKIP SINGLE OVERFLOW` 和 `REJECT a`。仅在已有一个确认触点时跳过一帧点簇溢出，重复异常仍取消。DF 的未确认在 Goodix 解码后计数，`touch_unacked` 在通知返回时采样，允许之后补报。FB 活动报告含移动，不能当作独立按下次数。HID 接收成功也不保证桌面已消费事件。
- F6 等锁是多个调用线程各自等待时间之和。安装和撤销阶段由同一把锁串行保护，时间包含调度影响。下一步优先分拆 [S1 映射与回收](display/canoe_s1.inc)持锁时间，分别采样页表更新、上下文核验及 `syncAsid` 同步，保留所有权核验、同步失效、回滚和异常隔离。另需记录应用名、点击与窗口可用时刻。没有进程归属证据时不把全系统 I/O 或 0x3e9 归给壁纸服务。

```sh
python3.14 -B hes/scripts/ufs-boot-summary.py --usb-entry 4295173277 --seconds 210 private/boot-log.9e98qe1l/raw.jsonl
python3.14 -B hes/scripts/ufs-boot-summary.py --usb-entry 4295173844 --seconds 210 private/boot-log.07zw1d7a/raw.jsonl
for d in private/boot-log.{9e98qe1l,07zw1d7a}; do
    python3.14 -B hes/scripts/desktop-watchdog.py --timeline "$d"
    python3.14 -B hes/scripts/desktop-watchdog.py --touch "$d"
    python3.14 -B hes/scripts/clock-report.py "$d"
done
```

`--timeline` 的 `delta_from_seq` 指向同类槽上一个样本。E2 每 32 次传输一份，E1、F6、F9、FE 每 128 次传输一份。缺包、换设备、计数回退或 E1 模式、频率变化时不计算跨段差值。`--touch` 只对相邻 FB 及其紧随的 DF 做差。

## 触控开关与桌面计时实测 · 2026-12-25

**关闭 Goodix 后，用户仍感觉桌面慢。** 无触控版的 Dock 可见、时钟有变化，最初黑色的壁纸稍后显示。用户估计菜单栏走一分钟，现实要过一分多钟到两分钟。此前两版没有直接记录日历时间增量，不能用 USB 轮询次数换算时间。下表按主机本地时间 UTC+8 记录，窗口从各自第一批 EP0 数据算起。

| 指标 | Goodix `aeX6G8` | 关闭触控 `g7D0GN` |
| --- | --- | --- |
| 镜像与采集 | [hw1KXU](../private/boot-log.hw1KXU/candidate.json)，USB `4295170126` | [dRMhLw](../private/boot-log.dRMhLw/candidate.json)，USB `4295170830` |
| 重启、系统 USB 出现、断开 | 22:00:39、22:01:14、22:03:28 | 22:10:56、22:11:31、22:14:29 |
| 有数据的时间跨度 | 131.64 秒 | 176.03 秒 |
| 最后一次 F9 进入／获锁／返回 | 53／53／53 | 85／85／85 |
| 最后一次 EB 成功／错误 | 54／0（末批不完整） | 85／0 |
| 最后一次 FC 尝试／延迟 | 51／0 | 91／12 |
| 最后一次 FD 所见 WS PID、变化次数、BSD 返回、退出 | 106、1、41969、0 | 106、1、48932、0 |
| 最后一次 FD 所见系统看门狗 0x3e9／其他 | 0／0（126.8 秒） | 10／0（164.9 秒） |
| FB 样本与最后阶段 | 19 份，已建立基线 | 25 份，全部未编入 |
| FB 触点帧／有活动触点报告／全部抬起报告／上报错误 | 374／207／9／0 | 0／0／0／0 |
| 完整 PDP 记录中的 TSENS 峰值 | 43.2°C | 47.1°C |

`hw1KXU` 在 22:03:06.786 采到配对且触点为零，22:03:16.213 采到 331 帧触点、207 份活动报告、9 份全部抬起报告，22:03:24.414 触点增至 374，后三项未变。用户确认期间有按住或滑动，桌面出现卡住或触控无响应，之后手动回 fastboot。`REJECT a` 对应 `BadPoints`。重复移动会计入活动报告，无法据此计算按下次数或推断静置误报。断开后仍有约 257 秒才重新见到 fastboot，缺少卡顿全程的 USB 数据。

`dRMhLw` 的 [刷写记录](../private/boot-log.dRMhLw/flash.log)显示 `boot_a` 写入和 A 槽激活成功，重试次数 0 → 7。fastboot 自动读取 `super` 不受支持，未写入该分区。用户确认 USB 线仍连着时主机已经看不到设备。两版均有 `EP0 e00002ed`，断开前均未收到 panic。两次采集的共同窗口为 131.64 秒，期间最后一次 FD 的全系统 0x3e9 计数分别是 0 和 5。无触控版完整窗口内可重组的同类退出文本只有 `DockControls` 一条，队列丢弃峰值 17136，不能把全系统计数归给 Dock 或 WindowServer。

### 计时与换帧诊断

`HES_KERNEL_ONLY=1 HES_GOODIX=1 bash hes/build-rmy-control.sh` 构建的 [Xo4i8v](../private/hes-kernel.Xo4i8v/release/HES-E9-4K-OD-SMP-HWSCHED-Render-boot_a.img) 采用原 Goodix 策略，压缩区余 99320 字节。以下两个槽均让 panic 优先，每 128 次传输最多各占用一个原本可发送排队文本的位置。未开启像素探针或屏幕叠加。

- `FE` 在第 14 槽，按顺序采样主屏同步查询、硬件边沿通知、软件计时返回、非启动缓冲编程、确认换帧、返回启动缓冲、显示直通路径失效次数。七个值独立读取。没有新提交时，换帧计数可以不变。即使换帧成功，前后像素也可能相同。
- `FF` 在第 15 槽，用 `clock_get_calendar_absolute_and_microtime` 取得同一时刻的日历与 Mach 时间，以前后两次 `CNTVCT_EL0` 的中点作为原始计数，读取耗时大于 1 ms 时放弃。两份实测旧镜像的运行 CPU 设备树频率均为 19.2 MHz，启动参数均为 `timebase-hz=24000000`。源码按 5/4 换算，仍需实测运行时速率。`clock-report.py` 以 Mac 每批读取起止的单调时钟计算时间范围，至少比较 30 秒，单独提示日历相对 Mach 的突变。若三种时间均正常，需继续比较菜单栏刷新与提交、换帧。

```sh
python3.14 -B hes/scripts/desktop-watchdog.py private/boot-log.{hw1KXU,dRMhLw}
python3.14 -B hes/scripts/desktop-watchdog.py --timeline private/boot-log.dRMhLw
python3.14 -B hes/scripts/present-report.py private/boot-log.{hw1KXU,dRMhLw}
python3.14 -B hes/scripts/clock-report.py private/boot-log.{hw1KXU,dRMhLw}
```

## FB 和 FD 双配置启动镜像 · 2026-12-25

两份候选已分别实测，文件名相同，须按目录区分。各自目录有 `SHA256SUMS` 和 `kernel-repack.json`。

| 触控 | 已有底包 | 新镜像，均为 40902656 字节 | 压缩区剩余字节 |
| --- | --- | --- | ---: |
| Goodix | `vG9FZE` | [aeX6G8](../private/hes-kernel.aeX6G8/release/HES-E9-4K-OD-SMP-HWSCHED-Render-boot_a.img) | 106096 |
| 关闭 | `gqlsQq` | [g7D0GN](../private/hes-kernel.g7D0GN/release/HES-E9-4K-OD-SMP-HWSCHED-Render-boot_a.img) | 129488 |

[打包脚本](scripts/pack-kernel-control.py)要求原版已有预检记录、镜像校验正确、内核等长且连续存放。它只替换 FAT 中的内核，再压缩并从成品回读，拒绝覆盖旧输出。与各自底包相比，引导前缀和 FAT 中除内核以外的所有字节保持一致。未重新准备登录卷或执行全量 `preflight-e9.py`。

两份成品的启动参数、Android 头、shim、GPU 插件和信任缓存一致。设备树除随机种子外一致。相对固件前缀起点，压缩流前仅 `0x6e010` 的 FFS 头校验和、`0x6e014` 的文件长度、`0x6e018..19` 的节长度变化。两份头校验均正确，文件长度分别为 383060 和 382991，节长均比文件长度少 24。LZMA 均从 450608 开始，结束偏移分别为 833620 和 833551，剩余均为 `0xff`。解压后的 2211848 字节仅在 RSDS 标识内偏移 225984 至 225991 不同。两版并非字节级单变量对照。

以下复检可直接重跑，两版均已通过。ARM64 UFS 各回放 1536 个偏移，带触控版还运行了 Goodix 和 FB 阶段回放。下一次采集要记录实际镜像目录与 USB 实例，观察 `goodix_stage`、手势和 HID 计数，再将相邻 F9、FD 与画面变化对齐。

```sh
for out in private/hes-kernel.{aeX6G8,g7D0GN}; do
    (cd "$out/release" && shasum -a 256 -c SHA256SUMS) || exit 1
    private/shim-test/bin/python -B hes/scripts/test-hes-irq.py "$out" || exit 1
    python3.14 -B hes/scripts/test-ufs-image.py "$out" || exit 1
done
```

## Goodix 启动阶段与双配置内核 · 2026-12-25

`pspXYZ`、`bJtkpX` 的 FB 计数全零，旧包没有记录触控配置。本轮给 [FB 采样](usb/cb3_243.h)增加 [Goodix 启动阶段](package/HesTouchBoard.cpp)，保留原来的触控启动条件、过滤策略、HID 计数和 USB 采样频率。预链接内核已用于上节的离线打包。桌面停帧、黑壁纸和实际触控响应尚未验收。

| 配置 | 本机输出 | 字节数 |
| --- | --- | ---: |
| RMY，含 Goodix | [aeX6G8/kernel.macho](../private/hes-kernel.aeX6G8/kernel.macho) | 142966784 |
| 同配置，关闭 Goodix | [g7D0GN/kernel.macho](../private/hes-kernel.g7D0GN/kernel.macho) | 142917632 |

```sh
HES_KERNEL_ONLY=1 HES_GOODIX=1 bash hes/build-rmy-control.sh
HES_KERNEL_ONLY=1 bash hes/build-no-touch-control.sh
python3.14 -B hes/scripts/test-goodix-image.py private/hes-kernel.aeX6G8
private/shim-test/bin/python -B hes/scripts/test-goodix-linked.py private/hes-kernel.aeX6G8/kernel.macho
for out in private/hes-kernel.{aeX6G8,g7D0GN}; do
    private/shim-test/bin/python -B hes/scripts/test-hes-irq.py "$out/kernel.macho" || exit 1
done
PYTHON=python3.14 bash hes/test-offline.sh --sources
```

重新构建会生成新目录，回放时用构建输出的实际路径。两份内核均核对了 4096 字节页和段对齐，未解析引用和桩函数均为 0。各通过 40 个 DPU 场景、214 个显示目标、221 个以太网目标、F9/FB/FD 链接和 IRQ 回放。带触控版的内核构建现已自动检查 Goodix 调用链，修复了检查脚本仅接受 `d121-work` 布局的问题。旧版 `vG9FZE` 仍通过该检查。ARM64 模拟覆盖两种帧布局、四种 AFE 组合、启动失败、重复请求、等待桌面和提交、HID 加载失败退出。扩展离线套件通过，两份旧 `events.txt` 重放逐字节一致。

**下次采集**使用同版 [watch190.py](scripts/watch190.py)。每 128 个传输序号的第 36 号槽沿用 FB 包，`live[3]` 低 16 位为 GUI 标志，高字节 `0xa1` 表示 v1，中间的阶段字节最高位置位表示线程未能启动或已退出。每个阶段只记录到达的里程碑，采样可能跳过中间阶段，也无法证明线程仍在推进。

| [present-report.py](scripts/present-report.py) 输出 | 判读 |
| --- | --- |
| `unknown` / `off` | 前者缺少阶段信息，后者明确未编入 Goodix |
| `linked` / `starting` | 已编入驱动 / 已请求启动线程 |
| `wait-desktop` / `wait-submit` | 等待显示与桌面条件 / 等待符合条件的提交。RMY 对照保留等待新提交的策略 |
| `hid-init` / `controller-init` | 已开始初始化 HID / 已开始初始化触控控制器 |
| `reading` / `first-frame` / `baseline` | 已进入读帧循环 / 已见有效帧 / 已建立过基线。结合 `hid_paired`、`hid_down`、`hid_up` 和实际手势判断 |
| `/stopped` 后缀 | 对照同一次启动的 `THP` 文本查最后阶段，退出位本身不说明原因 |

`present-report.py` 按整个 EP0 序列检查缺口，再按每类包的 128 间隔分段。[desktop-watchdog.py](scripts/desktop-watchdog.py) 对 F9 不变区间补充 FB 计数。FD 必须紧邻对应的 F9，缺少配对时跳过窗口比较。即便 PID 数值相同，只要 WS 的 PID 变化次数或退出数发生变化，也跳过 BSD 返回数比较。全系统看门狗计数独立处理。下方两份旧采集的窗口和计数未变，仍为 `goodix=unknown`、`FD unavailable`。

## 桌面提交与看门狗回放 · 2026-12-25

12 月 24 日的 `fdbp2r`、`vG9FZE` 和 `gqlsQq` 均已有成品预检记录。前后两份不含 Goodix，中间一份含 Goodix。以下两次 USB 采集没有可核实的镜像对应关系，两次 FB 触点和 HID 按下、抬起计数均为 0，无法据此判断触控开关的影响。

在项目根目录运行下列命令只读回放，不写入报告文件。两份记录从各自首次 EP0 样本开始，取共同的 224.17 秒。表中列出 Dock 已有调用时连续多次 F9 不变的区间，时间按主机收包计算。

```sh
python3.14 -B hes/scripts/desktop-watchdog.py private/boot-log.{pspXYZ,bJtkpX}
python3.14 -B hes/scripts/present-report.py private/boot-log.{pspXYZ,bJtkpX}
```

| 采集 | 接收区间 | WS 进入、获锁、返回 | FC 尝试、延后 | Dock 调用 | 其他 GPU 提交 | 窗口内看门狗退出文本 | 队列丢弃峰值 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| pspXYZ | 170.8–190.4 s | 93/93/93 | 103/16 | 6844 → 7282 | 450 → 870 | 11 | 17486 |
| bJtkpX | 153.6–194.3 s | 75/75/75 | 77/7 | 7187 → 7866 | 927 → 3493 | 23 | 17490 |

两段内等待围栏的进入和返回数均相等，提交后来分别增至 99 和 93。区间内其他任务仍有进展，无法判定屏幕停刷、内核死锁或看门狗导致停顿。退出数统计整个共同窗口收到的完整 `sig=9 ns=20 code=3e9` 文本。排队延迟和丢失会影响统计，丢弃计数覆盖所有类型。单独回放 `bJtkpX` 全长 228.77 秒时丢弃峰值为 17501。

**下一次采集**可用 [FD 补丁](patches/xnu/hes-desktop-watchdog.patch)与同版本 `watch190.py`。出现相关活动后，每 128 个传输序号在 F9 后一个位置采样 FD，panic 优先。FD 包记录 WS 最近 PID、PID 变化次数（含首次出现）、BSD 调用返回数、最近调用号、WS 退出数，以及全系统看门狗 SIGKILL 的 0x3e9 和其他码累计次数。不记录调用参数。字段独立采样，BSD 路径不覆盖 Mach 陷阱和延续执行路径。若 F9 不变而同一 PID 的 BSD 返回数增长，说明 WS 仍有线程走过该路径。若两者都不变，仍需观察是否有输入和实际画面变化。旧采集显示 `FD unavailable`，不能当作零次退出。

**早先的无触控验证**使用 `HES_KERNEL_ONLY=1 bash hes/build-no-touch-control.sh`，经 `build-hes16.sh` 直接进入内核构建及预链接，跳过登录卷准备和打包。产物为 4 KiB 页的 `kernel.macho`，未解析引用与桩函数均为 0。40 个 DPU 模拟场景、214 个显示目标、221 个以太网目标、F9/FD 符号与无触控配置检查通过。用 `private/shim-test/bin/python -B hes/scripts/test-hes-irq.py "$out/kernel.macho"` 回放，12.186 ms 继续、15 ms 触发原超时处理，IRQ 边界通过。`$out` 为本次构建打印的 `private/hes-kernel.*` 路径，单份约 152 MiB。早先的临时产物已清理，未生成启动镜像，未刷机。双配置内核与 FD 实机记录见上文。

```sh
for script in hes/scripts/test-{desktop-watchdog,present-report,boot-events,login-display-report,watch190,ws-activity}.py; do
    python3.14 -B "$script" || exit 1
done
for d in private/boot-log.{pspXYZ,bJtkpX}; do
    python3.14 -B hes/scripts/boot-events.py < "$d/raw.jsonl" | cmp - "$d/events.txt" || exit 1
done
```

六项定向测试和两份旧事件文件逐字节对比均通过。报告直接读取 `raw.jsonl`，保留重复采样，按 USB 实例隔离。缺包、时钟异常或计数回退时不跨缺口比较。

## h7Y92Z 实机与触控误报

[刷写和采集](../private/boot-log.qcPDaB)确认 A 槽写入成功，USB 系统实例在 39.42 秒出现，47.473 秒断开。照片可见 Dock 与诊断条，S 约 117、F 约 115、E 为 0。用户确认 H 持续增长，无人触摸时 T 也增长，实际触控不可用，壁纸仍未显示。此时屏幕能刷新，不能从 T 推断有真实手指或 HID 正常。此前“未采到触点”的判断不适用于本轮。

在两类矩阵中注入相邻 +350 和 −350 的偏移，原解码器将它们合并成一个触点。修正后只连接同方向偏移，连续 20 帧异号干扰无触点，正负两种同向信号都可按下和抬起。此模拟只验证一种误报机制，未取得本次实机的原始矩阵。

解包去除临时副本签名后，8c78Tu 的 NativeMetal 与 v5 一致，h7Y92Z 与 v7 一致，两版初始 Data 相同。旧版曾有闪烁、中央黑块和 panic，不能直接用作稳定版。对照构建保留心跳、CPU 双缓冲、超时设置与触控修正，只选择不同的插件。观察时先静置 10 秒记录 T，再按住滑动并抬手，核对 T 是否只在按住时增加，同时记录壁纸、Dock 和窗口区域。

- [0ThpkI](../private/ufs-active.0ThpkI/release/HES-E9-4K-OD-SMP-HWSCHED-Render-boot_a.img)，HES_RENDER_VERSION=7，预检通过，[已刷入 boot_a 并重启](../private/boot-log.alylkw/flash.log)。[150 秒采集](../private/boot-log.alylkw/live.txt)中第 11.431 秒 fastboot 断开，未见系统 USB。用户确认触摸又无响应，T 持续增长，壁纸仍黑。此轮未确认 Dock 和闪烁。SHA-256 `335287e10a5bc0652c49cd69cdf88c294617b5fbaca2979803bee387672eed8c`。
- [0r1q48](../private/ufs-active.0r1q48/release/HES-E9-4K-OD-SMP-HWSCHED-Render-boot_a.img)，HES_RENDER_VERSION=5，预检通过，[已刷入 boot_a](../private/boot-log.tUv6YQ/flash.log)。[本轮记录](../private/boot-log.tUv6YQ/timeline.txt)中诊断线程已启动，WindowServer 成功提交 21 次，错误 0，初次采集仅见 THP WAIT，后续见下方补采。SHA-256 `5235e6b6459a9845e3d200942f3dc031b5519b1c6d8fe29806d6bedd75f7aba0`。

### 0r1q48 实机补采

用户确认触摸已有响应，壁纸仍缺失，画面闪烁且 Dock 不可见。[同一 USB 实例 4295051577 补采](../private/boot-log.HX46CF/timeline.txt)见 HID 活动触点报告成功，未验证空闲误报与抬手。WindowServer 成功提交计数在补采可见样本中保持 478，错误 0。Finder、Dock 启动位均已置位，无法据此确认进程仍在运行。

[帧记录](../private/boot-log.HX46CF/frames.txt)中第 64、80、96、112 帧底部各 3200 个源采样点均为黑色，三块区域每帧复制差异 0/8320。先排查合成源与写入覆盖。事件有积压，不能直接对齐到用户观察闪烁的时刻。下一对照为 0ThpkI，保留触控修正和诊断条，换回 v7。

### 0ThpkI 实机与 HID 诊断

0ThpkI 与 0r1q48 的 kernel.macho SHA-256 均为 `d3cc9aa3c227207437bb4e209cd8f6c8dd82510a3cdd598f67c4af541e606cec`。同一解码器在两次启动中的触控表现不同，不能据此判定 v7 导致触控失效。两版均未恢复壁纸。

新增第二行诊断（从 ouPTun 起），沿用第一行低六位计数。N 为最近一次工作循环的解码触点数，P 为曾观察到配对（1 不保证当前仍连接），A 为观察到配对后成功提交的活动 HID 报告累计数，U 为配对后成功提交的全部抬手报告累计数，R 为报告返回错误累计数。只统计数量，不记录坐标。空闲 10 秒，按住滑动再抬手，比较前后两行。N 持续非零且 T 增长可查原始基线，N 回零而 U 不增加需结合之前有无 A 增长检查释放路径。A 和 U 正常仍不能证明桌面接收。

### ouPTun 断触与桌面续采

[启动记录](../private/boot-log.rZXkL3)显示 37.39 秒出现系统 USB，150 秒采集结束时仍返回数据，最后一条为 THP EDGE LATCH，MOUNT dropped=12071。照片显示 N=2、P=1、U=77、R=0，拍摄时是否有手指接触未知。用户反馈曾可操作，滑动断续，随后卡住。[后续观察](../private/boot-log.AseBbT)看到端口断开和 Fastboot 重新枚举。用户确认卡住后手动返回 Fastboot，本轮无自动重启证据，卡住原因未明。

下次从 Fastboot 开始采集 1800 秒。已进入桌面且 USB 端口未变时，可执行 `bash hes/scripts/record-boot.sh ${ANDROID_SERIAL} 1800 private/boot-log.rZXkL3/raw.jsonl`。第三个参数只恢复端口，不能校验桌面设备序列号或找回已丢弃的记录。检查新目录 live.txt 与 raw.jsonl 中的实例号和 tick 是否推进。

GT81u3 实验版仅在上一帧为单指、同一强信号位置仍有至少 75% 阈值且相邻同极性信号存在时保留一帧位置。连续弱帧或空白立即释放。两类矩阵、正负信号模拟均通过。没有卡住时的矩阵，尚不能确认实机原因。

### GT81u3 静置时反复按下与抬手

[GT81u3 刷写与采集](../private/boot-log.iFr9eg)中系统 USB 在 79.337 秒出现，82.567 秒断开，此前 EP0 返回 e00002ed。未取得卡住时的桌面日志。实机 H、T 继续增长，S、F 停止，N=0、P=1、A≈4605、U≈3176、R=0。用户报告不碰屏幕 10 秒 A、U 增量约 200。HID 提交成功不能证明桌面处理事件。静置误报与停帧同时存在，因果关系未确定。

j6dOP5 在 500 ms 内提交六次全部抬手后，对新按下要求同 ID 在起点各轴 96 像素内维持至少 20 ms，采样间隔超过 40 ms 则重新确认。空闲一秒后恢复，抬手不延迟。20 Hz 单帧脉冲模拟触发保护后连续 1000 次未发布，稳定按压、抬手和空闲恢复通过。保护期间极短点按可能被忽略。实测先静置 10 秒对照 T、A、U，再滑动观察 S、F 和 E。T 位于过滤前，仍增长不能单独判定过滤失败。

### eh0o9g 行列去噪与触点确认

实验镜像从 GT81u3 的实机现象出发，j6dOP5 未刷入。参考 [OPPO HBP](https://github.com/GuangYiDing/OPPO-Pad-Mini-macOS-Release/blob/2cae5f8ce1618bdc926a9f8b203f816f00e581e6/board/opd2515/package/Opd2515TouchHbp.h#L319) 的行列中位数和 [YLP T174](https://github.com/ydog0654/honor-ylp-linux/blob/fb56a4a5f44667ef90a6d225fc17c6a3d5def5bc/kernel/0001-linux.patch#L13369) 的逐触点确认。HES 仍用两类独立的 8 帧基线。对 28×44 有符号差值先扣行、再扣列中位数。新 ID 连续两次在各轴 96 像素内才上报，已确认的 ID 首次缺失保留上次位置，第二次缺失释放。替代 GT81u3 的单帧弱信号保留，避免叠加。传输失败仍走取消路径，保留原有空闲超时、Iceland 限频和高频抬手保护。两次成功解码可能读到相同控制器帧，未验证硬件帧序号。很短的轻点可能被忽略，单次空帧后停报可能延迟抬手。

启动标记 THP CMR TWO SCANS。静置 10 秒记录两行计数增量，再单指持续滑动、抬手。N、T 在去噪后、连续确认前，A、U 在 HID 提交成功后。若静置 A、U 稳定，移动时 A 增长且结束时 U 增加一次，仍需单独确认实际桌面响应和 S、F。停帧和黑壁纸原因未确定。模拟测试见 [goodix.cpp](tests/goodix.cpp)，链接内核回放见 [test-goodix-linked.py](scripts/test-goodix-linked.py)。

## 桌面停帧排查 · 2026-12-23

[Ub36HZ 回放](../private/boot-log.QSpEWO/display-review.txt)中，tick 16682 至 19574，成功提交保持 1，错误保持 0，DMA wide_batches 从 18037 增至 26217。两次 EP0 报错后都有新样本。tick 16682 的成功计数早于收到 EXEC WindowServer（17581），事件接收时间不能当作执行时间。[SrI8VA 回放](../private/boot-log.nWhnnI/display-review.txt)也未采到 Finder、Dock 启动事件。两份记录均无法覆盖照片所示的停帧阶段。

下轮需在 USB 断开后仍可观察内核定时器、WindowServer 提交、显示换帧和触点计数，区分系统停顿、画面停刷和输入故障。

### 屏幕诊断条

[h7Y92Z 本地镜像](../private/ufs-active.h7Y92Z/release/HES-E9-4K-OD-SMP-HWSCHED-Render-boot_a.img)，SHA-256 `2cb82f1a8b602814ce8d2d7d35ea4e754ca67de0928d83b88e6b13513386ba29`。与 Ub36HZ 比较，启动参数仅新增 `hes-heart=1`。完整离线测试（含 38 个 DPU 场景）和[成品预检](../private/ufs-active.h7Y92Z/release/preflight.txt)通过，已刷入 boot_a。

用 `HES_HEART=1 HES_ICELAND_CA=0 bash hes/build-quiet-desktop.sh` 构建。启动参数 `hes-heart=1` 让独立内核线程每秒更新一次屏幕下方的数字。仅在 DPU 初始化和线程启动成功后启用，首次切换到 CPU 缓冲后才可见。为避免写入应用表面，诊断期间关闭直接扫描，改用常驻 BGRA 双缓冲。这会增加复制负载，也可能改变停帧的复现条件。每项显示低六位十进制数。

| 标记 | 计数含义 |
| --- | --- |
| H | 诊断线程执行次数，约每秒一次 |
| S | WindowServer 提交成功次数 |
| F | DPU 确认切换到非启动缓冲的次数 |
| E | WindowServer 提交错误次数 |
| T | Goodix 有活动触点的有效帧数，不能证明 HID 已送达 |

停住时连续观察 10 秒，中间按住并滑动一次。H 在变表明此线程仍能运行且面板可见更新。T 增长、界面无响应时，继续查 HID 投递与桌面事件处理。S 增长而 F 停住时查显示提交与换帧。静止桌面本身可能没有新提交。全部不变也可能是面板停止刷新或显示路径回退，不能单凭静止画面判定内核死锁。

## SrI8VA 实机：桌面可渲染，出现中断超时 panic 与 USB 日志断连 · 2026-12-23

用户先自行刷入 SrI8VA 后拍到桌面：Dock、顶部通知、Keyboard Setup Assistant 对话框均已画出，背景为纯黑（壁纸未渲染）；随后屏幕叠加橙色的 `HES LATE PANIC` 文本和蓝色条带，用户反馈触屏无反应。

- 照片中 panic 文本的 handler 地址 `0xfffffff00bae7584` 对照本版 `kernel.macho` 符号为 `_maintenance_ack_ipi + 0x8`，type 3 为该路径的 `DBG_INTR_TYPE_IPI`，即 `Processing of an interrupt (type = 3, handler address = ..., vector = 0) timed out`。DEVELOPMENT 的 iPhoneOS 内核把中断处理器时长门限设为 12000 ticks（500 µs）；`hes-irq-trace=1` 目前只放宽 `INT_MASK_BASE`，`INT_MASK_FROM_HANDLER` 仍直接 panic。`maintenance_ack_ipi` 在中断屏蔽下调用 `smr_ack_ipi`（可能 `waitq_wakeup64_all`）和 `ledger_tab_settle_ack_ipi`，桌面负载下超过 500 µs 触发误报。8c78Tu 的 panic 是另一条路径（禁止抢占 7.160 ms）。
- 主机随后在 fastboot 找到平板（`slot-retry-count:a=0`，`unbootable=no`），19:36 重新刷入同一 SrI8VA 镜像并启动，用 [record-boot.sh](scripts/record-boot.sh) 采集到 [boot-log.nWhnnI](../private/boot-log.nWhnnI)。系统 USB 对象 4295047405 从 tick 0 记录到 tick 13221（`READ 4 [] EP0 e00002ed` 后 `88.183s USB []`），主机 USB 树中也找不到平板。此前 tick 9595 已执行 WindowServer，tick 9637 见 `MARK WS FIRST METHOD`，tick 9953 见 `MARK WS submit rc=0`，但 tick 12944 的 `WS PATH` 仍为 `1 1 1 1 1 0 0`（仅 1 次提交），随后即断连。用户随后看到屏幕中央显示 `Verifying "safari"`，背景黑、触屏无反应，系统仍在运行但 USB 日志通道消失。该 USB 断连此前在 rBGygY 会话也出现过，未定位原因。
- 因为日志在桌面阶段前中断，本版 `F9` 提交计数、帧记录、THP 阶段均未采到；壁纸缺失和触控无响应目前只有用户目视结果，不能据此归因到 GPU 合成或 HID。
- 19:53 照片：右上角两条通知（`Software Update`、`App Background Activity`/"true"）图标、圆角、阴影和文字均正常，背景仍是均匀深色、无壁纸；与 19:29 panic 照片不同，这张里顶部菜单栏时钟和状态图标不可见。主机当时 `fastboot devices`、`adb devices` 和 USB 树均无平板，无法确认当前运行的是 SrI8VA 还是已刷 Ub36HZ。

## Ub36HZ 实机：桌面已完整渲染，USB 日志仍在 WindowServer 启动点断开 · 2026-12-23

- 19:57 用户全屏照片：Finder 菜单、右上角时钟（`Fri 18 Dec 9:29 AM`）和状态图标、Finder 回收站窗口、Dock 全部画出，中央停在 Keyboard Setup Assistant，背景仍是纯黑无壁纸。用户 20:18 最终更正为“时钟不会走，触摸无反应”。照片只能证明至少一帧桌面已显示，不能确认持续刷新。照片早于 19:59 刷写，镜像版本待确认。
- 19:59:58 用 fastboot 把 Ub36HZ 刷入 `boot_a`（[flash.log](../private/boot-log.QSpEWO/flash.log)，A 槽重试 0→7，`unbootable=no`），采集到 [boot-log.QSpEWO](../private/boot-log.QSpEWO)（`HES_ADAPTIVE_USB=1`）。USB 实例 4295048996 的记录：tick 17568 `MARK USB SETUP_PENDING`、17581 EXEC WindowServer、17596 loginwindow、17611 `MARK USB REARM RESET`、17863 `MARK WS FIRST METHOD`、17878 `MARK WS SUBMIT BEGIN`、18164 `MARK WS submit rc=0`、18479 `WS PATH 1 1 1 1 1 0 0`；随后 tick 18843/19129 出现 `EP0 e00002ed`，主机 89.126 秒见 `USB []`。断开前最后一次 D9 快照 `panic: False`，没有 panic 文本记录；壁纸与 THP 阶段仍未采到。20:20:44 平板再次出现在 fastboot（`slot-retry-count:a=0`），无法从日志区分 panic 自动进 fastboot 还是手动操作。
- 20:21:39 只执行 `fastboot reboot` 后 4 秒设备仍回到 fastboot（未清 IMEM 重启原因）；20:23:48 重刷同镜像后启动。本次不启动任何 EP0 读取，只用 ioreg 观察 USB：`0x1209:1` 在 20:24:23（+35 秒）出现，20:24:49（+61 秒）消失，随后 90 秒未再出现，也未回到 fastboot；当前主机 USB 树已无平板。原因待查（二次 USB 会话未起或被拔线）。

## Ub36HZ 候选：延迟中断屏蔽门限 8 ms · 2026-12-23

[本地镜像](../private/ufs-active.Ub36HZ/release/HES-E9-4K-OD-SMP-HWSCHED-Render-boot_a.img)，SHA-256 `d31ec7780812698b5ffd8e85c2a857680a6e8fdec9a6899a698bfbd70382e512`，40,902,656 字节，[预检](../private/ufs-active.Ub36HZ/release/preflight.txt)通过，19:59 已刷写。

- 与 SrI8VA 解包比对：`kernel.macho`、`.gpuaddon`、`.trustcache`、`scratch-data.img` 逐字节相同；内核参数只新增 `ml-timeout-interrupt-masked-b=8000000000`（8 ms，XNU 自带 machine timeout 后段覆盖，作用于 `bsd_init` 之后的 `interrupt_masked_timeout`）。`hes-d88-manifest.py` 的 `HES_QUIET_BOOT` 块写入并断言该参数；早段仍保留 500 µs 采样点。
- 目的：避开照片中 `maintenance_ack_ipi` 超过 500 µs 的 panic，争取维持桌面并让 USB 日志采集到桌面阶段。注意 `hes_irq_observe` 仅在 `limit == 12000` 时放宽普通屏蔽段，改门限后 8–35.5 ms 的普通屏蔽段会直接 panic；实机此前普通屏蔽峰值约 1.3 ms。
- 实机看：是否还会出现 `HES LATE PANIC`；USB 通道能维持多久；`F9` WindowServer 提交计数是否持续增长；帧记录中壁纸何时出现、中央/右侧/Dock 是否完整；`THP` 各阶段与触控点击；`Verifying "safari"` 是否自行结束。

## SrI8VA 候选：仅去掉 CA 节流参数 · 2026-12-23

[本地镜像](../private/ufs-active.SrI8VA/release/HES-E9-4K-OD-SMP-HWSCHED-Render-boot_a.img)，SHA-256 `a89318d7352745190ca154d3aecbab0b0f8bb65da52b7d5afb74775599abb1a1`，40,902,656 字节，[预检](../private/ufs-active.SrI8VA/release/preflight.txt)通过，未刷写。

- 与 VFUQIq 解包逐字节对比：`kernel.macho`、`.gpuaddon`、`.trustcache`、`scratch-data.img` 摘要相同；内核参数只少 `ca-triple-buffer=1`、`ca-free-wakeup=1`、`ci-mps=0` 三项。构建时设 `HES_ICELAND_CA=0`，其它环境与 VFUQIq 相同。
- 目的：VFUQIq 中 WindowServer 提交停在 37 次（约 97.5 秒后 `F9` 不再变化），而 8c78Tu（没有这三项参数）的 WindowServer 持续提交到 500 次以上。本次只去掉参数，检验 WindowServer 停摆是否来自 NativeMetal 的 CA 节流/提前唤醒钩子。`HES_AIR_PACK=1` 仍保留，v7 插件、preempt-trace 与全部内核、显示、触控代码不变。
- 实机看：`F9` 的 WindowServer 提交计数是否超过 37 并继续增长；帧记录是否仍全黑或出现桌面内容；中央黑块、闪烁与 Dock 是否变化；触控与温度。若恢复可见桌面（即使仍是 8c78Tu 的缺块状态），CA 参数是停摆的直接诱因；若仍停在 30 余次，则排除这三项参数，下一步查 v6 插件的 fast-chain 寄存器修正与 v7 纹理标记插桩。

## VFUQIq 实机仍黑屏 · 2026-12-23

[本地镜像](../private/ufs-active.VFUQIq/release/HES-E9-4K-OD-SMP-HWSCHED-Render-boot_a.img)沿用 HyCcrc 显示配置，自动登录 hes，临时 Data。[刷写日志](../private/boot-log.akJGe1/flash.log)记录只写入 `boot_a`，A 槽重试 6 → 7，`slot-unbootable:a=no`，重启一次。fastboot 自动读取 super 信息不受支持，未写入 super。用户确认仍黑屏。BBDNaH 已由此版替代。

- [本次 USB](../private/boot-log.akJGe1/raw.jsonl) 在重启后 34.65 秒出现，约 214.15 秒断开。断开前未收到 panic。重启命令后约 263.7 秒，同一台平板再次出现在 fastboot，未执行第二次刷写。无法从日志区分手动和自动重启。以下时刻从系统 USB 出现算起，按主机接收时间统计。
- [启动与温度](../private/boot-log.akJGe1/ufs.txt) 在 15.8 秒见 WindowServer 和 loginwindow，46.2 秒见画面传输和换帧完成，99.7 秒见 Finder 和 Dock，均比 HyCcrc 晚。TSENS 采样峰值 56.7°C，末次 perf_sets=0。采样中 UFS、S1 和 MCQ 错误数均为零，持久化写入页为零。芯片采样无法判断机身温度。
- [提交记录](../private/boot-log.akJGe1/timeline.txt) 在 99.74 至 174.82 秒连续 12 次 F9 均为 `37 37 37 37 37 0 0`。进入、获锁和返回各 37 次，显式围栏等待和返回各 37 次，所监测的直接送显调用数为零。未见这些路径积压。其他客户端累计 3312 次提交。应查 WindowServer 后续为何缺少新提交，现有计数无法排除其他等待。
- [帧记录](../private/boot-log.akJGe1/frames.txt) 的 31～33 帧，网格和中央采样全黑，源摘要均为 `04e95245`。第 32 帧仅 84/3317760 个非黑像素，位于左上角。三帧写入追踪覆盖不完整，第 32 帧有复制后复查失败记录，不能据此排除同步问题。
- [触控记录](../private/boot-log.akJGe1/events.txt) 见配对前后 HID 按下、混合、抬起报告返回成功，出现一次正文校验重读成功标记。标记仅按类别首次记录，触点来源和桌面响应未确认。

### VFUQIq 离线验证

镜像 40,902,656 字节。[SHA-256 清单](../private/ufs-active.VFUQIq/release/SHA256SUMS)和[成品预检](../private/ufs-active.VFUQIq/release/preflight.txt)通过。已通过扩展离线测试、触控上报回放、显示交接和成品 ARM64 Goodix/UFS 回放。复查命令为 `python3.14 -B hes/scripts/test-ufs-image.py private/ufs-active.VFUQIq`。

- [HID 回放](tests/touch_delivery.py)复现先按住、后配对、没有新帧时漏报。修正后由工作循环读取最新触点，已松手的旧点击不会补发。测试还覆盖重复配对、失败重试和多指抬起。主机模拟了设备注册和报告接收，不能证明桌面收到点击。
- [Goodix 回放](tests/goodix.cpp)复现校验失败或触点簇超限后，按住的手指被重新学成空白基线。现在仍取消异常帧的触点，保留已完成的基线。连续两次拒绝、硬件复位或传输失败时重新建立基线。日志只确认见过这两类拒绝，未记录当时的真实手势。
- [WindowServer 计数](gpu/ws_activity.py)用 F9 记录提交入口、首次获锁、返回、等待围栏的进出和送显调用的进出。各项独立采样，需连续对照。旧版提交停在 34 次的原因仍待确认。调频与噪声过滤见下方离线修改。

## HyCcrc 实机 · 2026-12-23

同一台 canoe 在本地时间 17 时 00 分 42 秒[重启](../private/boot-log.PigKFK/flash.log)。仅写入 `boot_a`，A 槽重试 0 → 7，`slot-unbootable:a=no`。fastboot 自动探测 `super` 的读取不受支持。没有改动 B 槽或持久化 Data。用户持续看到黑屏并报告机身发烫，本轮提前结束。[Mac 端口日志](../private/boot-log.PigKFK/usb-host.txt)在 17 时 10 分 56 秒记录断开。采集端 `KeyboardInterrupt` 来自主机主动停止。用户随后确认已手动重启回安卓，未再刷写。

下面的时刻从[系统 USB 出现](../private/boot-log.PigKFK/raw.jsonl)算起，约在主机发出重启后 34.8 秒。按主机接收时间统计，事件队列有延迟，不同来源不作精确相减。

| 证据 | 结果 |
| --- | --- |
| [启动与 UFS](../private/boot-log.PigKFK/ufs-200.txt) | 10.1 秒见 WindowServer 和 loginwindow，41.0 秒记录到首次传输和换帧完成，75.7 秒见 Finder 和 Dock。设备时钟从首次成功提交到首次传输为 24.332 秒。前 199.5 秒物理读取平均 30.53 MiB/s，需求读取 26.85 MiB/s，G5 双通道。这是启动负载的平均值，不能用于估计顺序读取上限。 |
| [合成与复制](../private/boot-log.PigKFK/frames.txt) | 第 1 帧走 RGBA16 直扫，源缓冲被复用后切换到双槽复制。第 31、32、33 帧 Surface 为 2、3、2，队列 0 写入围栏分别为 `26`、`29`、`2a`（十六进制），各自完成值相同。源摘要都为 `04e95245`，网格 0/1440，中央 0/1024，复制差异为 0。第 32 帧全屏非黑仅 84/3317760，位于左上角。未获得第 95～97 帧，不能用本轮判定此前闪烁已解决。 |
| [提交与温度](../private/boot-log.PigKFK/ufs-full.txt) | 80.78 至 573.64 秒，连续 84 份完整采样均为 `ws_ok=34 ws_error=0`。另有非 WindowServer 提交，峰值 4863。尚不清楚是客户端停止发起、调用卡在返回前，还是其他等待。95 份完整 PDP 样本中最高 84.1°C，出现在 65.90 秒。前十份请求模式 2，至模式 0 已有 864 次成功 SET。断开前末批不完整，其中温度字段为 51.3°C。TSENS 读数不能代替电池或外壳测温，最近一次档位回读也不能代替频率实测。 |
| [Goodix](../private/boot-log.PigKFK/events.txt) | GPI 通道启动。版本选择第二布局，帧地址 `0x10474`，AFE 原始输出应答成功。记录到 GPIO 锁存、类型 10 矩阵、基线。首次触点在关键记录 282，HID 配对在 328。随后 3310 字节读取分别遇到触点输出异常和正文校验失败。旧驱动只记录初次触点及每类首次错误，不能推出持续错误率或实际点击成功。 |
| [进程与内存](../private/boot-log.PigKFK/timeline.txt) | 约 403 秒首次收到 Jetsam 空闲退出，去重后 792 个 PID，其中 AirPlayXPCHelper 170、trustd 121。临时 Data 驻留页最高一次采样为 540686，后来回落至 435978。队列累计丢弃峰值 75815。空闲退出出现晚于黑帧，无法据此认定泄漏或解释最初黑屏。 |
| [异常](../private/boot-log.PigKFK/irq.txt) | 普通中断屏蔽一次超过记录门限，峰值 1009.54 微秒，恢复点在 `_waitq_wakeup64_nthreads_locked+0x1d0`。无本轮 panic 记录，已采样的 UFS、S1 和 MCQ 错误计数为 0。 |

### 采集后的离线修改

- [调频](ufs/canoe_perf.h) 移除等待 Dock 期间单次读盘触发最高档的逻辑。按原厂 5 ms 窗口和 64/128 滞回统计命令。达到 80°C 或温度缺失时撤销本驱动加速请求，至少 1 秒后且降至 72°C 及以下才允许重新请求。温度分段参考 [Iceland](../iceland/package/power/IcelandCpuFreqProbe.cpp)，这里只处理 UFS 关联的 CPU 请求，未接管充电、整机温控或 GPU 电源策略。
- [触摸](package/HesTouchFilter.h) 复用 [Iceland 的噪声过滤](../iceland/package/touch/IcelandTouchNoise.h)，只在过滤器入口转换编号和坐标。7 个及以上同时触点会触发过滤与 120 ms 冷却，可能影响真实多指输入。移动报告限速，按下、换指和抬起独立处理。新增 `THP REPORT` 区分提交前是否见过配对、实际活动数、抬起数及报告返回码。HID 接收成功仍需要目视确认系统响应。
- [Goodix](package/HesGoodix.cpp) 仅在帧头通过而正文校验失败时完整重读，共用既有的两次传输上限。成功恢复记 `THP CHECKSUM RECOVERED`，连错仍取消触点。以上改动均未写入平板。

## cdSceD 实机 · 2026-12-23

[刷写记录](../private/boot-log.pdHW42/flash.log)显示同一台 canoe 处于 bootloader fastboot。16 时 53 分仅写入 `boot_a`，发送和写入均返回 OKAY。重新激活 A 槽后，重试次数从 6 恢复到 7，`slot-unbootable:a` 为 `no`。主机发出一次重启。fastboot 自动探测 `super` 时只读命令不受支持。没有写入 `super`、`boot_b` 或持久化 Data。

用户约一分钟时确认看到苹果标志或进度条。[主机 USB 记录](../private/boot-log.pdHW42/usb-host.txt)显示重启后约 1.96 秒，原端口创建设备失败，代码 `0xe00002bc`。此时没有识别出系统日志设备，不能据此认定平板已崩溃。采集以[本轮原始记录](../private/boot-log.pdHW42/raw.jsonl)为准，不将 8c78Tu 的画面样本计入本轮。

## Iceland 显示对照与故障判读 · 2026-12-23

用户确认 `cdSceD` 持续停在进度条。第一次观察结束与[补采](../private/boot-log.pdHW42/resume/events.txt)之间存在间隔。[端口记录](../private/boot-log.pdHW42/resume/usb-host-full.txt)覆盖到手动返回 fastboot，未见有效的系统日志接口。`HyCcrc` 也曾出现同一主机创建设备错误，后续成功枚举。两次结果还无法把进度条停滞归因于这组图形设置。

| 用途 | boot_a 与预检 | SHA-256 |
| --- | --- | --- |
| 主测版 | [cdSceD](../private/ufs-active.cdSceD/release/HES-E9-4K-OD-SMP-HWSCHED-Render-boot_a.img) · [预检](../private/ufs-active.cdSceD/release/preflight.txt) | `548d924432bfe3f3c4f421deadedaa709be8d7894dea558c10741ba910a5d36d` |
| 对照版 | [HyCcrc](../private/ufs-active.HyCcrc/release/HES-E9-4K-OD-SMP-HWSCHED-Render-boot_a.img) · [预检](../private/ufs-active.HyCcrc/release/preflight.txt) | `39a99a8d8aa72645d636843da3b86fd010f70833571dd2d2c65c106548873876` |

两版均使用同一个 32 KiB 线程栈内核、HES HWSCHED、GPU 插件包、信任缓存和临时 Data。解包逐字节比较后，除了 `/chosen/random-seed`，设备树只差 `/chosen/text-fixups`。引导配置仅差下面三项参数。固件前缀中的压缩段解开后只有 RSDS 调试标识的 8 个字节不同。两版保留 `hes-hid-only=1` 和 `hes-preempt-trace=1`。5 至不足 10 ms 的禁止抢占只记录，10 ms 仍触发保护，这会影响重启表现。对应临界区的耗时还没有实机定位。

### 复用范围

- [Iceland 的 OPD2513 记录](https://github.com/zhangxucheng018/UniXNU-iceland/blob/ed9dc17c91cfc994d755c8bc76c2de70aed3c20d/porting.toml#L165-L174)和 HES 同为 SM8850P、Adreno 840、芯片号 `0x44050a31`。该记录验证了 WindowServer 和安装进度画面，仍列有交互桌面调优和 PR #69 回归排查。不能据此推断 HES 的 Dock 已可用。
- 主测版按 [Iceland board.toml](https://github.com/zhangxucheng018/UniXNU-iceland/blob/ed9dc17c91cfc994d755c8bc76c2de70aed3c20d/board.toml#L118-L121) 同时应用 BGRA 和图层更新区域两处修改，已在本地 26C5035r 的 `.03` 子缓存核对两处原指令。第二处涉及背景失效区域处理，不能据此认定已解决 [upo4xS](DRIVERS.md) 的 `texture != nil`。同时与 [v15 回执](https://github.com/zhangxucheng018/UniXNU-iceland/blob/ed9dc17c91cfc994d755c8bc76c2de70aed3c20d/evidence/full-6subsys-v15-boot.log#L469) 对齐 19 项通用图形参数，对照版已含 16 项。新增 `fb-gpu=1`、`fb-bgra=1` 和 `gpu-bundle-system=1`。以实际纹理格式和送显路径判定效果。仅出现启动参数无法确认系统使用了该路径。
- 两版都用本机 NativeMetal V7。主测版通过系统扩展目录临时呈现相同插件，保留 HES 的主屏 DPU 和同步逻辑，复用已发布的 presenter。保留荣耀固件、1440 × 2304 面板和 Goodix SPI。OPD2513 的 `0x18e000` 在 HES 是 DP，HES 原厂描述的 DSI 地址为 `0x18f000` 和 `0x190000`。未移植 OPD2513 的面板写入、触摸或 GMU 固件。
- [构建适配](gpu/prepare.py)以 Iceland 的 15 个 A840 板级源文件为起点。对照实际暂存目录，命令数据库的两个文件、板级头文件、HFI 头文件、CP 初始化、中断和计时器共 7 个文件与参考完全一致。其余 8 个文件涉及初始化、GMU、HFI、供电、上下文和命令环适配。对比[两机固件摘要](gpu-firmware.sha256)与 [Iceland 固件清单](https://github.com/zhangxucheng018/UniXNU-iceland/blob/ed9dc17c91cfc994d755c8bc76c2de70aed3c20d/package/build-iceland-adreno840.py#L20-L25)，SQE、AQE 一致，GMU、ZAP 有差异。文件数量不表示性能或功能完成度。

### 本次实际修正和复验

1. **写入等待**。在旧代码注入“首次等待就绪，随后出现写入 9”，第 6 帧执行一次查询、零次重试并开始复制。旧代码第 95～97 帧甚至未进入该查询。新版[逐帧查询](display/surface_probe.inc)会等对应双队列目标并重新取样。写入中、锁忙或私有副本复制期间状态改变就延后，保留旧画面。512 次模拟请求覆盖晚提交、恢复、复制中写入和重试。第 95～97 帧的写入号来自模拟注入，旧 USB 日志未记录这些围栏。
2. **渲染状态**。[主机回放](tests/air_tiles.mm)在内联及分组状态下各跑 72 次小图层和全屏切换，检查裁剪、写掩码、混合、片元程序长度、BGRA、sRGB 和半浮点导入。每条路径只读包命中 236 次，可写查找 0 次。成品 8 个插件归档流完整，两个库的 312 条缓存可读。固定依赖重新应用补丁后，193 个暂存源码文件与当前构建输入一致。这些结果没有执行平板 GPU 的像素绘制。
3. **触控启动**。[原厂回放](tests/goodix_stock.py)和[成品回放](scripts/test-goodix-linked.py)对照版本、描述符、命令和帧寄存器。版本位于 `0x10014`，描述符位于 `0x10070`。支持帧和命令地址组合 `0x1058c / 0x10174`、`0x10474 / 0x10274`。身份或描述符不匹配时不发送启动命令。尝试 `B5 01`，等 200 ms 后请求 `A5 00` 和 `90 01`。后两者要求匹配回显和 `80` 应答。模拟通过，仍可能无触控或误触。
4. **存储和重启**。两版均通过 64 项异步任务、S1、MCQ、76,146 次混合完成回放，以及 548 µs 中断、7.160 ms 禁止抢占和阈值边界测试。保留原有临时 Data 模式。没有新的实机吞吐和开机时间。

### 下次实机如何判定

| 观察 | 可以判断的范围 |
| --- | --- |
| `HOLD` 包含初查后出现的写入 | 遇到了延迟送显的条件。需结合后续同帧 `FLOW` 和 `TAP` 判断是否等到完成 |
| `FLOW`、`TAP` 连续三帧均能匹配，记录的写入均完成，源明暗交替而副本采样相同 | 优先查合成、目标和混合。每帧记录匿名 Surface 标识、双队列写入和完成值、恢复代次、非黑点与摘要。记录不全时不下完成结论 |
| `RT` 和 `MIX` 匹配同一 Surface、队列、围栏 | 可检查首层命令的显式渲染目标状态、裁剪和混合。状态组、间接绘制以及最终像素仍需独立核对 |
| `GPU VIEW` 和 `TEX` | 区分插件目录呈现、直接导入、经中间缓冲导入和纹理创建失败。事件有限流，缺失事件无法证明每次导入都成功 |
| `THP BUS AFE`、`THP FRAME`、`THP BASELINE`、`THP CONTACT` | 分清命令确认、有效矩阵、基线及触点。实机还要能点击 Finder、拖动和抬起 |
| 桌面可见 | 同时检查中央黑块、闪烁、壁纸、右侧菜单、桌面图标和 Dock。进程启动和非黑点计数均不能代替目视确认 |

以下命令只读取本机镜像和旧日志。在断线、缺分片及新 USB 实例测试中，报告不会用不完整的第 96 帧推出写入完成。

```sh
PYTHON=python3.14 bash hes/test-offline.sh --sources
python3.14 -B hes/scripts/test-iceland-display.py --images private/ufs-active.cdSceD private/ufs-active.HyCcrc
python3.14 -B hes/scripts/frame-report.py < private/boot-log.eZYy3T/events.txt
python3.14 -B hes/scripts/login-display-report.py < private/boot-log.eZYy3T/events.txt
```

## 8c78Tu 实机 · 2026-12-23

[镜像摘要](../private/ufs-active.8c78Tu/release/SHA256SUMS)中 boot_a 的 SHA-256 为 `2aadc59073de758a88a4453a965ea7697a5203f9cabd048326fcd72328219a21`，40,902,656 字节。[刷写记录](../private/boot-log.eZYy3T/flash.log)显示仅写 boot_a，重新激活 A 槽后重试次数由 6 恢复到 7，unbootable 为 no，主机发送了一次 reboot。未向 super、boot_b 或持久化 Data 写入。

**第一次启动**。苹果标志和进度条后能看到 Finder 菜单、壁纸和中央黑色矩形，四角有台阶。用户反馈闪烁、触摸无反应，照片下沿未见 Dock。重启命令后 34.78 秒出现系统 USB，38.09 秒消失。[Mac 端记录](../private/boot-log.eZYy3T/usb-host.txt)显示主机阻止该次设备匹配，未发布接口。这 3.3 秒不能用作崩溃时间。

照片中的 `HES LATE PANIC` 报告 `preemption disable timeout exceeded`。用本版绘字字模对照两份文字，起止为 5,726,576,231 和 5,726,752,906，相差 176,675 个 XNU 时间单位。按 24 MHz 换算为 7.361 ms，扣除中断后屏显 7.160 ms，超过 5 ms。与 CgALUF 的 500 µs 中断屏蔽超时分属[禁止抢占](../xnu/osfmk/arm/preemption_disable.c#L360)和中断屏蔽两条路径。本版 `FIRST CALLER` 为 `fffffff00c4214d8`，回退一条指令为 `kern_timeout_try_panic` 内的 `bl _panic`。这个地址只能定位[报告者](../xnu/osfmk/kern/timeout.c#L310)，尚不能定位在哪个函数开始禁止抢占，也不能把黑块和 panic 直接关联。

**自动重启后**。相对主机第一次 reboot 的 313.78 秒，出现另一个 USB 实例 4295039214。[原始记录](../private/boot-log.eZYy3T/raw.jsonl)和[事件](../private/boot-log.eZYy3T/events.txt)的本次有效载荷来自这个实例。用户再次看到中央黑块或闪烁，触摸无响应。

- 第 95、96、97 次送显的源画面非黑点依次为 1216、6、1216（共 1440 点）。三次中央区域均为 0/1024，源与拷贝在抽样点上没有差异。第 96 次顶部左、右和底部的非黑点为 215、0、0。第 112 次变为 2560、2560、3200。底部有像素不能证明 Dock 已画出。槽号 1、0、1 指 DPU 目标页，不能直接当作源 IOSurface 标识。
- 触控已经到 `ROUTE 5 6 0 0`、`GPI 6 0 0 2` 和 `IRQ`。随后是 `HEADER INVALID`、`FAIL phase=3 spi=0`、`BAD FRAME` 和 `PAIRED`。对照 [ThpSession](package/HesThp.h) 可知 SPI 提交返回成功而帧解码失败。HID 配对无法替代有效触点。当前记录不能区分总线返回恒定值、协议偏移、帧长度或校验和不匹配。
- 启动计时与读盘见 [200 秒对照](ufs/CANOE-MCQ.md#8c78tu-自动重启)。不能将离线着色器入口覆盖率或 GPU 命令完成当作实际像素正确的证明。

### 第二次启动的证据边界

用户进一步确认 Dock、桌面图标和右侧菜单都缺失。对照[源帧记录](../private/boot-log.eZYy3T/frames.txt#L256)，第 95～97 帧已有明暗交替。[第 111～113 帧](../private/boot-log.eZYy3T/frames.txt#L286)各有 1216 个全屏非黑点，中央仍全部为黑，副本抽样差异为零。第 112 帧右上角虽有 2560 个非黑点，亮度跳变数为 0。纯色背景也会计为非黑。进程在运行、底部有像素和已完成送显均不能证明用户看到了 Dock。显示拷贝上游已经有问题，仍需查明具体哪个图层或缓冲区出现错误。

[触控事件](../private/boot-log.eZYy3T/events.txt#L640)依次为 IRQ 注册、无效帧头、完整帧解析失败、坏帧和配对。没有可验证的有效触点。自动重启后记录的中断屏蔽峰值另属一条诊断路径，不能据此给首次重启的 7.160 ms 临界区归因。

## Fbmf6M 离线验证 · 2026-12-23

[成品](../private/ufs-active.Fbmf6M/release/HES-E9-4K-OD-SMP-HWSCHED-Render-boot_a.img) 为 40,902,656 字节，SHA-256 为 `4f8f8998198822386988c5be7e831c21929a3ad103d1edcc48e491deb0f50f39`。[成品检查](../private/ufs-active.Fbmf6M/release/preflight.txt)已通过，保留同目录原厂 boot_a。该候选版没有写入设备。

| 范围 | 复现与处理 | 实机仍需确认 |
| --- | --- | --- |
| GPU | 使用上一版着色器路径重放小图层切回 1440 × 2304 的场景，第二次绘制仍读到模拟图层的 768 × 640 裁剪。修正 [Gen8 寄存器选择](gpu/hes-a840-render.patch)，覆盖窗口裁剪、数组大小、LRZ、MRT 和渲染状态。合成器保持系统选择的格式，预置只读 AIR 包 | 模拟图层尺寸不代表照片中矩形的真实像素尺寸。要核实中央黑块、闪烁、左右菜单、图标、Dock 和壁纸是否全部恢复 |
| 触控 | [原厂回放](tests/goodix_stock.py)核对供电复位、SPI 双向时序、GPI 事件、16 种发送尾长和两种矩阵顺序。[驱动](package/HesGoodix.cpp)从 `0x10014` 读取 28 字节版本，按校验结果选择 `0x10474` 或 `0x1058c`。镜像内代码在模拟 SPI 和 HID 下通过版本拒绝、基线、按下、抬起与坏帧取消 | 分开检查中断边沿、锁存、低电平和完整帧拒绝原因。实际触点需要与菜单点击和拖动反馈对应 |
| 禁止抢占 | 从两份成品解出内核，回放总计 176675 ticks、净计 171840 ticks。旧版走 5 ms 超时，新版在显式开启 [hes-preempt-trace](patches/xnu/hes-preempt-trace.patch) 时记录首次现场并继续运行。关闭开关、定制阈值或净时长达到 10 ms 时保留原有处理 | 这是诊断性放宽，未缩短原临界区。下次要用 F8 的调用地址和同一份镜像符号定位，单凭报告函数无法断言谁耗时 |

离线验证覆盖两条状态提交路径，各 36 次混合图层切换、13 个内核 × 5 种目标，每条路径只读包命中 180 次，可写查找 0 次。[命令环测试](scripts/test-gen8-ring.py)对 Iceland 和 HES 各跑 540 个用例，并单独模拟固件调度失败和完成通知。两种环的生成源码与整理前一致。ARM64 内核回放和 GPU 命令测试均未驱动真实硬件。

可在本机工作区根目录用保留的成品重复以下检查。

```sh
private/shim-test/bin/python -B hes/scripts/test-hes-irq.py private/ufs-active.8c78Tu
private/shim-test/bin/python -B hes/scripts/test-hes-irq.py private/ufs-active.Fbmf6M
python3.14 -B hes/scripts/test-ufs-image.py private/ufs-active.Fbmf6M
```

## 两次启动分开看

| 启动 | 人眼观察和日志 | 判断 |
| --- | --- | --- |
| 3a8KqC | [采集](../private/boot-log.uvK3Ga/events.txt)一直到重启后约 464.5 秒。菜单缺块、闪烁，Dock 不可见，触摸无响应 | 32 KiB 线程栈覆盖了上一版报告的栈深。采集期间未收到 panic，不能推断已解决后续重启 |
| 15DGbk 首次 | [只写 boot_a](../private/boot-log.l4UFNG/flash.log)，A 槽重试从 6 恢复到 7。苹果标志和进度条后黑屏，菜单先显示，壁纸很晚出现。中央固定矩形闪烁，Dock 不可见，触摸无响应，随后用户看到自动重启 | 首次启动期间系统 USB 未枚举。未收到当次 panic，不能据此判断是栈、AMFI、内存、看门狗还是硬件复位 |
| 15DGbk 自动重启 | [USB 4295032667](../private/boot-log.l4UFNG/events.txt)在首次 fastboot 断开约 328.6 秒后出现。用户报告整屏闪烁。Finder 和 Dock 均已启动 | [续采](../private/boot-log.l4UFNG/resume/live.txt)仍是同一 USB 实例。两段有效数据相隔约 94 秒，最后断开由用户拔线，不能计为第二次崩溃 |

fastboot 自动读取 super 的请求被设备拒绝，随后 boot_a 的发送、写入、重新激活和重启均成功。没有写入 super、boot_b 或持久化 Data。[旧版摘要](../private/ufs-active.3a8KqC/release/SHA256SUMS)和[本版摘要](../private/ufs-active.15DGbk/release/SHA256SUMS)分别保留。不要用 15DGbk 首次启动的时间作为自动重启的起点。

## 苹果标志消失后为何长时间黑屏

[3a8KqC 画面](../private/boot-log.uvK3Ga/frames.txt)的第 32 和 64 次复制仅有 347 和 348 个非黑像素，第 128 次有 3,317,717 个。[15DGbk 自动重启画面](../private/boot-log.l4UFNG/frames.txt)更清楚地记录了过程。

| 复制序号 | 送显前非黑像素，共 3,317,760 个 | 实际能确认的内容 |
| --- | ---: | --- |
| 2、3 | 23,688 | 中间图形与进度条的包围盒在 (486,1060) 到 (953,2103) |
| 4 到 8 | 0 | 源 RGB 为零，全屏 alpha 有值。早期图形被后续黑帧覆盖 |
| 16、32 | 84 | 仅左上角 (13,10) 到 (23,27) 有可见内容 |
| 64、128、256 | 355,256 | 约 10.7% 有内容，三个时点的 GPU 提交序号和硬件完成序号相符，未采到致命中断或复位 |
| 512 | 仅区域采样 | 左上、右上、底部中间抽样点都有颜色。无法确认 Dock 可见，也无法确认中央完好 |

15DGbk 第一次 FP16 直扫后，生产端复用当前页，驱动从第二次提交起保持 BGRA 后台双缓冲。所记录的区域样本复制前后差值均为零，未见换帧失败。部分黑色已经存在于输入画面。早期样本以偶数帧为主，在两缓冲交替过程中可能漏掉另一帧，且原先没有中央采样。显示控制器提交成功不能证明面板每个像素都正确。

Dock 设置为底部，自动隐藏关闭。自动重启后的 Dock PID 为 557，末次采到 8372 次系统调用，不能由进程存在推断图标已画出。设备计时中，WindowServer 首次提交到首次画面传输的间隔由 24.558 秒变为 22.417 秒。主机接收时序和存储数据见 [UFS 对照](ufs/CANOE-MCQ.md#3a8kqc-与-15dgbk)。

## Goodix 触控

[上版](../private/boot-log.uvK3Ga/timeline.txt)已配对 HID，但 `THP FAIL phase=2 spi=-110`，没有有效接触点。15DGbk 在 [自动重启后](../private/boot-log.l4UFNG/timeline.txt)报告 `THP BUS SE2 1 20202864 0 927c00`、`THP BUS DOMAIN 0 0 0 0`、`THP BUS FIFO 0 41 0 0`、`THP SPI FAIL`，随后才有 `THP PAIRED`。SPI 控制器报告 FIFO 禁用，DMA 在进入地址域配置前失败，退回 FIFO 后未得到有效帧。当前日志未区分寄存器映射、通道占用、内存分配和路由前置检查。系统支持触摸输入也需要先收到来自实际触控芯片的有效数据。

参考 [Linux GENI SPI](https://github.com/torvalds/linux/blob/master/drivers/spi/spi-geni-qcom.c)、[Linux GPI](https://github.com/torvalds/linux/blob/master/drivers/dma/qcom/gpi.c)、[UniXNU 输入适配](https://unixnu.com/porting/input)、[Iceland](../iceland/package/touch/IcelandTouchProbe.cpp)、[Sheng](../sheng/package/TouchProbe.cpp) 和 [SM8850 Pudding](../private/sm8850-ref/daisukiKaffuChino-UniXNU-pudding/scripts/pudding_touch.c)。HES 的芯片、供电和引脚取自[板级设备树核对](tests/live.py)，使用 QUP1 SE2，GPI 与 QUP 分别为 SID 0xb6、0xa3。两个流共用一个与 UFS、USB 分开的 32 KiB 数据区。没有套用其他平板的面板指令、触控固件或存储地址域。

## 其余 32 个着色器

先前的 241 是两个库能直接按普通键装入缓存的入口数。旧编译报告有些成功项用了临时合成的函数常量，不能拿来代表系统实际传入的参数。此次按两个 26C5035r 库的 MTLB 目录逐项对照，以唯一入口计数。

| 框架 | 最初可直接缓存 | 补上图块入口 | 补上需要参数的入口 | 唯一入口 | 成品中程序数 |
| --- | ---: | ---: | ---: | ---: | ---: |
| QuartzCore | 218 | 13 | 9 | 240 / 240 | 231 个普通键、18 个参数组合、3 个线程组尺寸键，共 252 |
| SkyLight | 23 | 0 | 10 | 33 / 33 | 23 个普通键、37 个参数组合，共 60 |
| 合计 | 241 | 13 | 19 | **273 / 273** | **312** |

[编译结果](../private/gpu/hes-a840-render-v5/air-cache-52fb007271b02043.json)中所有项均从原库编译，失败数和使用合成常量数均为 0。[显卡补丁](gpu/hes-a840-render.patch)通过[独立构建](scripts/hes_metal.py)叠加到本地 NativeMetal 的 HES Gen8 改动，不覆盖原工作树。适用芯片为 A840 `0x44050a31`，缓存格式为 NMAIRPK1，程序版本为 `v39hes2`。

| 类型 | 入口 |
| --- | --- |
| QuartzCore 图块，共 13 个 | `tile_downsample_{1,2,4,8}`、`tile_simd_blur_{5,7,11,15,19,23,27}`、`tile_average_luma`、`tile_average_luma_quad` |
| QuartzCore 函数常量，共 9 个 | `backdrop_capture_compute_tile_{lph,lpf}`、`fixed_vert_{lph,lpf}_{spc,gen}`、`fixed_frag_{lph_cph,lph_cpf,lpf_cpf}` |
| SkyLight 函数常量，共 10 个 | `ShadowHorizontalBlurFragment`、`ShadowVerticalBlurFragment`、`ShadowVerticalBlurRGBAFragment`、`UberCompositeVertex`、`UberCompositeFragment`、`UberResampleLanczosFragmentBGRA`、`UberResampleLanczosFragmentYCbCr`、`BlurComposite`、`StyledDebugFillFragment`、`ShadowCompositeFragment` |

- **图块执行**按 [Metal 图块调度](https://developer.apple.com/documentation/metal/mtlrendercommandencoder/dispatchthreadspertile%28_%3A%29)和 [imageblock 布局](https://developer.apple.com/documentation/metal/mtlrenderpassdescriptor/imageblocksamplelength)处理。绘制先保存颜色，按每图块一组启动计算，随后以 LOAD 恢复绘制和原绑定。处理越界读取和写入、2×2 排列、SIMD32 相邻通道移位和亮度规约。额外预编译 downsample_4 的 16×16、downsample_8 和 average_luma_quad 的 8×8。
- **图块路径**只接单采样二维颜色目标 0，支持 BGRA8Unorm、RGBA8Unorm、RGBA16Float 和 RGBA32Float。拒绝多目标、无后备内存、输入输出重叠和未经支持的布局。全局 `supportsTileShaders` 和 `supportsImageBlocks` 仍为否。只按能力位选路径的系统组件可能不调用这组入口。
- **函数常量**按 MTLB 反射的必需项、索引和 BOOL 或 UChar 类型制作 55 组预热值，保留可选项的未定义状态。预热值来自离线选择，实机没有传回这些值。匹配完整键才可复用。未匹配的组合仍需现场编译。显式设置 `NM_AIR_HARVEST_FC_LOG` 才会记录可重建的成功编译项，默认关闭。
- **缓存同步**方面，A840 的图块计算恢复绘制时曾发出颜色缓存失效而缺少同一段内的清理。按 [Mesa Turnip 的 tu6_emit_flushes](../upstream/.cache/mesa-work/src/freedreno/vulkan/tu_cmd_buffer.cc#L358)将颜色和深度清理与对应失效配对。保持原有等待次数。UBWC 写经 CACHE_CLEAN、等待内存写入和空闲、失效、等待空闲后才供下一个使用者读取。保留 Core Animation 要求的提交等待。
- [编译器和 Metal 回放](scripts/test-air-tiles.py)复用同一套编译器对象。上游原测试在改动前后都有 6 项失败。修复了未接上的参数记录调用。另 5 项更新了检查依据，分别覆盖字节访存的 1/4/4/2 字节长度、混合纹理与两个只读缓冲槽、16M 与当前 64M 元素预算边界、只读 SSBO 与 64 位写指针、乘法实际指令。旧版把函数名中的 imul24 也算成了窄乘法。保留错误路径和越界用例。
- [驱动回放](tests/air_tiles.mm)关闭即时编译，运行全部 55 组参数，并对 13 个图块入口各测 5 种画面。两种 1440×2304 格式的网格均为 45×72，另测 97×65、33×32 和 1×1。每例验证三次绘制和两次计算交错、两处读写依赖和组尺寸。共 65 组，195 次绘制和 130 次计算。[缓存回读](tests/air_seed.cpp)覆盖两种读取方式、每种 8 线程和错误参数拒绝。主机生成 PM4 命令，未在 GPU 上执行像素运算。

## 8c78Tu 的改动和实机判定

| 现象 | 本次改动 | 下次采集看什么 |
| --- | --- | --- |
| 中央黑块、整屏闪烁和 Dock 缺失 | [DPU 逻辑](display/HesDpuPolicy.h)保留跨 2 至 7 个周期的有效边沿，不补发连续换帧。[相邻帧采样](display/HesSourceSample.h)同时看三个连续提交，在全屏取 1440 个点，在中央再取 1024 个点，仅回传统计量 | `TRIO` 的 `s` 记录槽位，`grid` 和 `mid` 是源画面非黑点数，`diff` 是复制前后不同的点数。若中间一帧源统计周期性下降，先查合成和资源复用。源稳定且复制有差异时先查复制。都稳定仍闪时查换帧和面板时序。抽样会漏掉小区域 |
| 触摸无反应 | [GPI](package/HesGpi.h)从 5 个候选中选空闲通道对。不能独占时只用 SE2 DMA。若硬件禁用 FIFO，不再强制退回 FIFO。[地址域](package/HesGpiDomain.h)按空闲路由、所有权和交接状态配置 CB4，允许 12 个物理页不连续。两个矩阵类型分别维护基线并使用最后一个有效块 | 对照 `THP BUS DOMAIN`、`ROUTE`、`GPI` 或 `SE_DMA`、`MATRIX`、`THP FRAME`、`BASELINE`、`CONTACT` 逐段定位。出现有效接触点后才判断 HID 和桌面响应 |
| 可能在桌面后重启 | [PMIC 定时器](patches/xnu/hes-pmic-health.patch)仅对 APID 609 读取返回的 `0x1109` 重新核对签名与所有者，最多隔 250 ms 重试两次。超时、拒绝和写事务不重试。[故障输出](patches/xnu/hes-panic-scanout.patch)同时写入已确认的后台 BGRA 扫描页 | 对照 `PMIC n`、`rc`、`retry`、`peak_ms`、panic 文字和 USB 实例。仅凭数分钟后重启不能确认是定时器。保留早先观察到的 AMFI 与 zone map 故障，须有同一次启动的记录才能归因 |
| 启动慢 | [UFS 更新](ufs/CANOE-MCQ.md#15dgbk-之后的离线改动)减少描述符临时映射，合并符合条件的双片读取，改进中断启用和错误记录 | 用同一 USB 实例前 200 秒的需求读取、实际读取、描述符耗时和桌面里程碑对照。临时 Data 每次冷启动均需重建 |

触控路径参考 [Linux GPI](https://github.com/torvalds/linux/blob/master/drivers/dma/qcom/gpi.c#L1966-L1977)和 [ARM SMMU](https://github.com/torvalds/linux/blob/master/drivers/iommu/arm/arm-smmu/arm-smmu.h#L121-L124)。[原厂 Goodix 回放](tests/goodix_stock.py)用 Stock-117 的 THESCI1500 库验证两种矩阵顺序、转置、校验和后续帧长度。GPI 回放覆盖 600 次传输、11 类事件错误及 SE DMA 分支。定时器错误位参考 [Linux SPMI](https://github.com/torvalds/linux/blob/master/drivers/spmi/spmi-pmic-arb.c#L286-L313)。上述验证没有访问平板。

旧版本和其他机型的差异见[驱动记录](DRIVERS.md)和[显卡开发记录](gpu/README.md)。
