# HES-W00 显示、电源和日用外设

## pFsyM0 实机记录 · 2027-01-02

01:54（UTC+8）从已确认的原厂 .117 进 Fastboot，只写入 `boot_a`。启动次数从 6 恢复到 7，仍在 A 槽。[回读](../private/ufs-active.pFsyM0/linked.txt)和[启动日志](../private/boot-log.rt362o4o/boot/live.txt)。Mac 首次识别用时约 39 秒，平板 `USBSPEED 5 4`，两端均为 5 Gb/s。Dock 和 Finder 已启动。

- 编号已恢复。内核 `UNIT 1 1 1` 表示本机记录存在、系统属性已发布、两者相等。用户确认「本机与定位」与系统「关于本机」都能显示。原始编号不进入日志或文档。定位保持关闭。
- Android 传感器列表确认 BMI3x0、加速度计与陀螺仪。平板 macOS 收到两个设备标识，但用户手动检测两路均无新样本。首组 `MOTION 7 0 0 0 0 4`，`IMUEVENT 40 6 12 0 0 0 0 0`。当时有配置和其他事件，未计到三轴样本、解析失败或 HID 发布失败。`SENSOPEN 2 0 0 0 1 0 0 0` 记录一次动态库查找失败，未确定与采样问题有关。
- 初始背灯读回 1,800 mV，灯具查询仍有空回复。风扇目标 7,000 rpm 时有 6,996、7,151 rpm 反馈。面板 `DFPSOK a5 3c` 与 `DFPSOK 3c a5` 已同时出现。此镜像早于同毫秒轮询预算修正。

## YGn1MX 实机记录 · 2027-01-02

00:20（UTC+8）只写入 A 槽启动镜像。启动次数从 6 恢复为 7，槽位没变。保持 16 KiB 逻辑页、临时 Data、硬解和动态刷新率。见[成品回读](../private/ufs-active.YGn1MX/release/preflight.txt)和[本次启动](../private/boot-log.7crq03uo/boot/live.txt)。

- Finder 和 Dock 已启动。USB 首连和稍后的重连都协商到 5 Gb/s。仅据此不能验收 10 Gb/s、OTG 主机或显示器出图。
- 用户确认播放了视频。[播放后采样](../private/boot-log.7crq03uo/follow14/boot/live.txt)中 Iris 收到 456 帧输入，硬件返回 456 帧。VideoToolbox 输入、交回各 455 帧，解码丢帧、主机错误及固件错误均为零。统计覆盖本次开机的所有播放器，不能推算特定网页的显示帧率。
- 桌面「蓝牙设备」有条目。用户随后更正，可能看错了，系统设置和独立窗口均未确认发现自己的配件。[追加记录](../private/boot-log.7crq03uo/bt14/boot/live.txt)中一条完整 BTCLASSIC 为 24 次发起、22 次完成、1 次取消、0 个经典查询结果。后续 BTSCAN 记到 25 次发起，低功耗报告 2866 个。界面按框架来源分类，两组计数不能互相替代。还没有配对和音频验收。
- 加速度和陀螺仪已发现标识。MOTION 两路交付数均为零，IMUEVENT 记到 208 条配置和 72 次拒收，尚不清楚拒收类型。传感器不是定位服务。用户选择保持定位关闭，不调整临时普通账户和系统授权。
- 用户照片显示「本机与定位」型号 HES-W00 和芯片 Qualcomm Snapdragon 8 Elite Gen 5。接显示器期间已报 E60A000C，提示检测到外屏但未确认扫描时序，外屏无信号。[角色和复位回放](usb/README.md)记录了旧版可复现路径。
- 两处界面都看不到编号。镜像里已有配对设备编号，系统早期生成 UUID 可阻止稍后发布编号。保留平台兼容标识，诊断只记存在和匹配状态。配对编号未与包装序列号比对。
- 背灯供电有读回，灯具查询仍返回空列表。振动器两侧各有 2 次成功请求。风扇目标 7000 rpm，有 6867 和 6902 rpm 等真实反馈。

## Qs8sRT、qWxOkF 和 F5YoQz 的交叉验证

- [Qs8sRT](../private/boot-log.1kr63hwh/boot/live.txt) 补回 s8D7On 漏掉的两个 APFS 卷标记后进入桌面。用户确认左右有振动，背灯未亮。硬解曾输出帧，随后出现固件错误。
- [qWxOkF](../private/boot-log.2x9dufoy/) 进入桌面后显示 D9010502，随后黑屏重启。无法据此确定重启原因。
- [F5YoQz](../private/boot-log.i8bd3oin/boot/live.txt) 冷启动 5 Gb/s，风扇实测有效，面板 60 和 165 Hz 双向切换。USB 离线片收到校验回执。外屏检测到 HPD，DPTRACE 停在 WCD 开关选路，尚未读到接收端 AUX 响应。后续版本调整选路，待复验。

## H1yw8V 实机记录 · 2027-01-01

17:37（UTC+8）从原厂 .117 只写入 boot_a，未改槽位。[主机记录](../private/boot-log.iyimu20s/link.txt)中 Fastboot 为 5 Gb/s，重启后尚未枚举。平板进入桌面，文件传输工具显示 `E6080117`，停在新训练的 PIPE 执行全局复位后的 DEVCTRLHLT 或通道确认。与前版接管前的 `C0108000` 不同。

桌面「蓝牙设备」可以关、开。系统设置仍不能关，看不到用户的配对配件。截图中 10 条低功耗设备、经典 0，界面显示“系统未开始查询”，仅凭此不能认定控制器没有执行查询。离线已从成品核对 .117 板级射频表，运行时应答、经典蓝牙发现和 LTPS 切换尚无本版主机日志。[完整审计跟踪](AUDIT-61b17e2.md)。

## HES-W00 原厂 .117 与日用驱动

2026-12-31，按[原机绑定](../private/hes-android/stock-117/bindings.txt)与[模块索引](../private/hes-android/stock-117/active.tsv)定位硬件。645 个 Android 模块包括 Linux 核心设施、内存管理和调试模块。同一块硬件往往绑定多个驱动。下文以 macOS 可用功能为验收单位。

| 功能 | 直接依据 | 当前边界 |
| --- | --- | --- |
| 启动、UFS、A840 | [qPMvlc 故障分析](BALDUR.md#16-kib-实机故障和修复)，[I4W1fB 回放](../private/boot-log.j0mt3_m3/I4W1fB-final.log) | 4 KiB 映射和 16 KiB 逻辑页分开计算。8eERIU 已由用户确认进桌面，越过 qPMvlc 的启动崩溃点。保持 unixnu 分区原样 |
| 关机、普通重启 | [最终回调](daily/HesSystemPower.inc)、[固件能力探测](daily/HesSystemPower.h)、[ARM64 回放](scripts/test-system-power-linked.py) | 8eERIU 拔线关机后再次进入桌面。后续版将关机与重启分别交给 PSCI，待实机断电验证 |
| 实时时钟 | [.117 只读 RTC](daily/HesRtc.cpp)、[启动日历](daily/HesCoreTime.c) | 仅首次初始化日历时读共享内存和硬件计数。失败仍用打包时间作为初始值，后续系统校时优先。无 RTC 或 SDAM 写入 |
| 电量 | [.117 电量计参数提取](daily/battery.py)、[驱动](daily/HesBattery.inc)、[原厂函数回放](tests/battery-stock.py) | 主表 80 字节的基础注册应答不能证明 SOC 有效。收到固定占位后进行基础注册，有可用 RTC 时同步时间，再发 48 字节型号。只有 0x104 主表通知才可发 8020 字节 QBG 配置。8eERIU 照片中「电量与功率」连续显示 98%，9328 至 9335 mAh。菜单栏显示、放电跟踪仍待确认。无充电控制或校准写入 |
| 蓝牙 | [原系统组件](daily/bluetooth.py)、[M6 选择](patches/xnu/hes-stock-bluetooth.patch) | [CEytWe](#ceytwe-蓝牙开关和发现) 曾在系统页看到设备。YGn1MX 两个入口仍未确认找到配件。开关、配对、重连和音频需分别验收 |
| 无线局域网 | [连接状态](daily/HesWifiCurrent.inc)、[扫描结果](daily/HesWifiScan.inc) | 用户确认 Wi-Fi 已可用。扫描按进程和查询类型分开，更新后保留原自动连接。16 KiB 版待复验 |
| 触控、按键和显示 | [触控过滤](package/HesTouchFilter.h)、[亮度](daily/HesBacklight.cpp) | 旧版实测横屏、滑停、按键亮屏和手动亮度可用。16 KiB 版待复验 |
| USB 3 设备 | [双向文件传输及边界](usb/README.md)、[端点](usb/HesBulk.h) | F5YoQz 和 YGn1MX 实测 5 Gb/s，启用 32 KiB 文件传输块。F5YoQz 接收视频有校验回执。10 Gb/s 待实测，详见[端口切换](usb/README.md#显示器拔插与-gen-2) |
| OTG 主机 | [角色切换](usb/HesRoleCore.h)、[主机控制器](usb/HesHost.cpp)、[地址空间](usb/HesHostPages.h) | 由固件上报角色。AppleUSBXHCI 使用独立 [IOMapper](usb/HesHostMapper.inc)，按每次 IODMACommand 绑定已固定的物理页，隔离页表和保护页。需真实外设验证主机枚举及双向重插 |
| 外接显示器 | [DP 全链路](dp/README.md)、[显示服务](dp/build.py)、[热插拔](dp/HesLink.inc) | C/E 四通道，D/F 双通道与 USB 3 共用。单路 SST、HBR2，按训练、EDID 和转接器限制发布模式。8eERIU 在安卓可用的同一条线没有画面，YMGwz6 能检测到外屏，CEytWe 在 USB 交还通道时退出。后续按 .117 分开独占和共享通道。[已修正先到的显示通知与引脚解析](dp/README.md#hes-w00-单线转-hdmi-或-dp)，出画面、扩展、镜像待实机确认 |
| 内置主麦克风 | [音频图](daily/microphone.py)、[输入 HAL](daily/microphone_hal.py) | 首次请求输入时启动 AMIC1 至 ADSP 单声道 48 kHz 采集，停止后清缓冲。尚未在平板上录音或验证音质 |
| 扬声器 | [FS192x 与 ADSP](daily/HesAudioWorker.inc) | 两颗功放在 I²C 24 的 0x50、0x51。HAL 注册或 PCM 计数增长不能证明双声道可闻 |
| 运动传感器 | [BMI3x0 注册](daily/sensors.py)、[传输](daily/HesMotion.cpp)、[HID](package/HesMotionHid.inc) | YGn1MX 已识别两路标识，手动检测仍无样本。HID 只接收校验通过的完整向量。不记录坐标，不改变自动旋转和手动亮度 |
| 左右振动器 | [原厂波形和双路绑定](daily/haptics.py)、[驱动](daily/HesHaptics.cpp)、[手动 HID](package/HesHapticHid.inc) | Qs8sRT 用户确认有振动。YGn1MX 两侧都收到请求，驱动成功计数不能代替实际触感 |
| 显示器音频 | [DP 音频](dp/HesDpSound.inc)、[DSP](daily/HesDpaWorker.inc)、[输出 HAL](daily/HesDpaHal.inc) | 按显示器声明的能力提供 48 kHz 双声道，传输按需启停。待确认真实显示器有声和断开后恢复扬声器 |
| Wi-Fi 定位 | [启动项](scripts/hes_location.py)、[临时 Data](scripts/hes-location.h) | 仅在临时系统恢复原版 locationd，检查 airportd 和 CoreLocationAgent。沿用系统定位开关和应用权限。未读取位置。参见[荣耀规格](https://www.honor.com/cn/shop/product/10086641215167.html)与[Apple 定位说明](https://support.apple.com/zh-cn/guide/mac-help/mh35873/27/mac/27)。没有本机独立 GNSS 的证据 |
| 机身灯效 | [.117 登记](daily/rgb.py)、[指令](daily/HesRgbWire.h)、[控制面板](daily/HesLighting.m) | YGn1MX 供电有读回，三个 QRTR 端口注册完成，灯具 ID 返回空列表，尚未点亮 |
| 涡轮风扇 | [板级连线](daily/chassis.py)、[控制](daily/HesFan.h)、[SPMI](daily/HesChassis.inc) | F5YoQz 用户确认工作。YGn1MX 仍有真实转速反馈，保留温度、停机和过速保护 |

[8eERIU 成品](../private/ufs-active.8eERIU/release)已通过[镜像回读](../private/ufs-active.8eERIU/release/preflight.txt)和[链接后二进制回放](../private/ufs-active.8eERIU/linked.txt)。[只写 boot_a](../private/boot-log.SzXhmNQn/flash.log)，未改槽位、M6 或持久分区。摄像头、手写笔、磁吸键盘和自动亮度不纳入本轮。启动后[电脑枚举](../private/boot-log.SzXhmNQn/host-detail.log)记下 480 Mbps，Mac 首次未放行配件。旧版已验证的触控、UFS、Wi-Fi 和 USB 2 数据通路还需在新页大小下复验。

### tjMR35 之后的恢复与验证

**实机基线（2027-01-01）。** tjMR35 的短按熄屏恢复，用户仍未感到振动。USB 文件传输显示 `C0108000`，本次没有可用的串口采集。蓝牙窗口照片显示经典 0、低功耗 9，经典查询未完成。系统设置阻止关闭蓝牙，提示需要有线输入设备。尚未确认独立窗口的关闭按钮能否完成断开与重开。单凭这张照片不能判定 UART 线程已经退出。原厂 .117 在当前扩展坞上枚举为 `super-speed`，最高能力为 `super-speed-plus`，两者需分开记录。

**下一版改动。** 下面列的是源码与离线回放结果，实机状态以每次启动记录为准。

- [射频参数](daily/hamilton.py)根据本机设备树选用 `hmtnv20.b2e` 和 `hn_bt_rf_hes_an00`。对照原厂蓝牙 HAL 的 [ARM64 调整函数](tests/bt-rf.py)验证 252 项设置，实际变更 243 字节，仅影响标签 36、83、87、217、220。地址标签保持独立。在内存中组装下载数据，保留原厂文件。板级参数遗漏可确认，尚不能认定为经典搜索空白的唯一原因。
- [UART 工作线程](daily/HesBtRecovery.inc)保留同一个串口、映射和中断。首次切速时版本回复丢失，先在 3.2 Mbps 再问一次。启动资源忙时有界重试，运行中错帧或超时先隔离链路并通知系统，下一次开机请求才恢复。控制器已确认换成其他地址时保持隔离。[扫描队列](daily/HesBtLive.inc)丢弃旧会话已应答但没有额度的事务。未应答的私有命令继续等到原期限，迟到的完成事件不会交给新客户端。[地址状态](daily/HesBtScan.h)以完成事件为准。
- 对照 CEytWe 和 tjMR35 实际镜像中的 H4 发送逻辑，常用查询指令在回放中一致，部分事件掩码输入存在区别。恢复 CEytWe 的系统原值透传，保留只读诊断。Baldur 的 [查询与事件解析](../UniXNU-baldur/package/BaldurWireless/wuji_bt_proto.c)和 Sheng 的 [统计](../sheng/drivers/QcaBluetooth/src/qbt_core.c)也分别统计经典与低功耗回报。无额外键盘报告的实体按键改以 Consumer 用途登记。
- [USB 接管](usb/stock243.h)在时钟建立时仅允许复读已停机且只有 DSTS 链路位变化的状态，要求两次读数都保留 HALT。检测到地址、端点、事件环或 DMA 仍被使用时继续拒绝。不能从旧代码 `C0108000` 反推具体哪一位发生变化。
- [DFPS](display/HesDpu.cpp)仅在 TE 确认时更新最近档位。M0JBft 曾实测 165 与 60 Hz 双向切换。刷新率不是实际帧数。新版本「电量与功率」显示最近确认的档位、切换次数和视频流程计数。仅有启动档时显示等待确认。
- [QcomIris](video/build.py)使用本地对象库的 `3944d594`，保留 Sheng 当前工作树。线性 NV12/P010 布局、AV1 TD 和 macOS 表面释放路径使用[单独的主机回放](tests/video-iris.py)。上游 VtHost 旧测试要求线性缓冲带压缩标记，与实现及 session 测试相反。仅在临时目录中更正此断言、补充 macOS 测试，不改上游。需要 Safari 持续播放及输出帧增加才能确认修复。
- [音频](daily/HesAudioWorker.inc)在分配音频环之前允许等待迟到的 ADSP。功放只重试复位之前的资源忙或已确认的地址 NACK，硬件写失败保持停机。注册音频服务时不重做已建立的图。[振动](daily/HesHaptics.cpp)独立补发已识别一侧的 HID 注册。线程创建失败后可再启动。
- [QRTR](daily/HesSensorRoutes.h)仅在 HELLO 之前分组注册运动和灯效端口，保留 TFTP 所需六个位置，失败清理当前组。[多 SUID](daily/HesRgb.h)去重后逐个查询真实灯具列表，未确认前不发颜色指令。灯光供电配置若写入结果不明，仅重读确认。[风扇](daily/HesFan.h)将 SPMI 取锁失败与真实转速分开。连续两次忙仍关断，只有纯锁忙、已确认断电且完整静止窗口通过时才能恢复。失速、过速和断电失败仍锁存。

验收时核对 `BTBOARD 46 243 1`、`BTRECOVER`（状态、启动次数、自动重试、恢复、上次错误、运行中退出）和 `BTCLASSIC` 的前四项（查询、完成、取消、结果）。`PANELRATE` 是最近确认档、降档、升档、最近回退原因、原档恢复次数和启动档。`VTFLOW` 的前五项是收到、硬件输入、有效输出、交回系统和丢帧的累计值。日志不收集附近设备的名称与地址。

### M0JBft 到 tjMR35 的实机核对

M0JBft [首次启动](../private/boot-log.DmgEFMc1/boot/live.txt)和[再次采集](../private/boot-log.DmgEFMc1/rejoin2/live.txt)都能读到 USB 事件。用户确认触摸可用，短按后画面会停顿，耳机配对时蓝牙列表空白，背灯和左右振动都没有实际效果。tjMR35 在原有 16 KiB、视频硬解和 DFPS 上增加以下区分。成品检查只能验证代码在镜像中。

| 项目 | 记录的含义 | 实机验收 |
| --- | --- | --- |
| 蓝牙 | `BTCLASSIC` 前四列为经典查询、完成、取消、结果。后续标出查询范围、时长、模式、结果掩码、过滤和取名情况。[H4 处理](daily/HesBtHealth.h)分开统计经典查询和 LE 广播。M0JBft 曾有 30 次经典查询、24 次完成、6 次取消、0 条结果。 | 在配件配对时，系统设置能显示该配件，开关可关闭并重新开启。LE 广播数包含重复包。 |
| LTPS 与熄屏 | [HD224](display/HesDfps.h)逐包保留进度，等已发命令完成后继续。在确认 TE 期间可执行背光命令。`DFPSOK` 表示确认的刷新率切换。[KEYLAT](display/HesDailyIO.inc) 用十六进制记录熄屏标志、处理按键请求至确认目标亮度的毫秒数、尝试次数。 | 分别验证 60 与 165 Hz 的往返、熄屏和唤醒。计时不含按住按键的时间。 |
| 背灯 | [L1B_E0](daily/HesSensorRail.h) 的 `RGBRAIL 0 1800 5` 表示电源请求完成。还要看 `SENSORPD`、`RGBQUERY`、`RGBLINK` 和应答。 | 常亮实际点亮，关闭后熄灭。 |
| 风扇 | `FANCTRL` 保留最初故障、部件、偏移、步骤、期望值、读回值和关断错误。`FAN` 第四列才是测速，负值表示无有效读数。 | 等正常使用触发调速，检查有效转速与停转，不要求人为加热。 |
| 振动 | [双路驱动](daily/HesHaptics.cpp) 的 `HAPTICPROBE` 和 `HAPTICPLAY` 四列为侧别（0 右、1 左）、阶段、芯片编号和详情。播放阶段 4 为 RAM 装载失败，5 为启动失败，6 或 7 为读回或停机失败，8 为未观察到 RAM 播放，9 为取消。阶段 0 且详情 7 表示观察到播放。 | 左右各点一次，各自应有明确触感。识别出 0x9380、写入 GO 或观察到播放状态都不能代替触感确认。 |

### Hamilton 与原系统蓝牙

[i96QAL 实机](../private/boot-log.XmSgatxA/boot/live.txt) 的 `BTHCI 7 7 3 64633 64633 1 0 0` 说明已收发 7 对命令和应答，最后的 `0xfc79` 被控制器拒绝。26C5035r 系统服务在默认无外接控制器的路径中选择了 Broadcom 芯片。只在平板 M6 模式的 [系统蓝牙服务配置](patches/xnu/hes-hamilton-uart.patch)中指定 `BT_HCI_TRANSPORT=H4BC:POSIX`，保留原有串口与退出回调。普通 `H4` 在这一版系统中缺少退出回调。若服务已有传输配置或启动参数已有明确的进程环境规则，保留原设置。系统文件和配对存储均不做修改。

[原程序回放](tests/bt-stock-transport.py) 使用只读系统镜像中的 arm64e 切片。另用构造的地址记录执行本机命令组装分支，核对 0x200b 的地址类型、0x200c 与 0x2042 的重复过滤参数、0x2005 的地址指针。各分支在调用发送函数前停止，不把模拟顺序当作实机顺序。默认和显式两次选择得到相同的串口及协议表，显式路径在复位后避开厂商版本查询分支。[进程作用域测试](tests/bt-profile.py)覆盖重名程序、BlueTool、已有环境、非 M6 和参数空间不足。与 `HES_BT_STOCK_REPLAY=1` 一起构建可复现实验。实机须核实 `BTHCI` 的实际应答、`BTSCAN` 的扫描成功及设备报告，并验证系统开关、发现与配对。

### GUNeI2 蓝牙报告

用户确认开关能打开，但附近设备空白，关闭时弹出改用 USB 输入设备的提醒。照片末组显示 HCI 463 次命令和 463 次应答，超时 0。13 次经典查询中 8 次完成、5 次取消，经典报告为 0。LE 报告 1001 条，586 条可连接，555 条还声明可发现。入队 1002，因拥塞丢弃 0，系统已读串口 38905 字节。计数器随时更新，事件和广播条目口径不同，均含重复记录。广播不等于可配对设备。

触摸沿用分离的 Digitizer 描述符，HES 构建中将其传输类型改为真实的 SPI。没有添加虚构的键盘或鼠标。独立[蓝牙设备窗口](daily/HesBluetoothPanel.m)只在用户打开时经 CoreBluetooth 和 IOBluetooth 搜索，12 秒后停止，保留最多 256 行，退出即丢弃。不向 USB 日志发送设备身份。配对交给系统配对助理。切换开关使用可用的系统偏好接口，关闭前检查本机触控服务并由用户确认，等待系统返回状态。旧的「蓝牙状态」继续提供驱动计数。两个入口均不直接访问串口。仍需分别验证系统设置、窗口、实际配对、重连和音频。

### VbH8Qh 蓝牙报告

2027-01-01，平板「蓝牙状态」照片显示 HCI 发出 336 条命令、应答 336 条、超时 0。经典查询 10 次，LE 扫描 87 次，合计接受 97 次。经典报告 0，LE 报告从 720 增到 725，临时地址确认 1/1。`fd3c / 01` 在可正常发现设备的 CEytWe 上也出现过。现有记录无法证明这些广播来自处于配对模式的设备。

[报告计数](daily/HesBtHealth.h)分别记录可连接广播、其中带有限或通用可发现标志的广播、经典查询完成与取消次数。[状态脚本](scripts/guest-bluetooth.command)和 [USB 记录](scripts/daily-report.py)的 `BTDELIVERY` 还列出入队的 LE 事件数、拥塞丢弃数、系统成功读取的串口总字节数。一条事件可含多份报告，系统读取包括其他 HCI 数据。设备名、地址、广告内容均不写日志。观察这些计数时还需对照系统设置的列表。

### CEytWe 蓝牙开关和发现

2027-01-01 01:20（UTC+8），用户确认系统设置能开启蓝牙并显示附近设备。[启动记录](../private/boot-log.0qaxjeub/boot/live.txt)中 `BTRX 78 15 0 0 0 0` 包含 15 个 LE 广播事件，不能按 15 台设备解读。`BTHCI 102 102 2 8204 64828 1 0 0` 的最近一次失败为厂商指令 `0xfd3c/0x01`。此时开关及发现可用，保留真实返回值。配对、重连与音频需要分别确认。

### JKT5Ej 蓝牙扫描失败

[实机记录](../private/boot-log.Pbv4qOiS/boot/live.txt)显示 `BTHCI 1533 1533 33 8204 8204 18 0 0`、`BTSCAN 2 24 0 2 24 8204 18 0 0`。系统可以反复打开串口，最后一次拒绝为 `0x200c / 0x12`，对应 LE 开始扫描时的参数错误。没有发现报告，用户确认开关仍不可用。[再次连到平板时](../private/boot-log.Pbv4qOiS/resume/live.txt)，`BTSCAN 0 54 0 0 54 8204 18 0 0` 表明这一轮 54 次 LE 扫描均被拒绝。旧记录没有扫描参数，无法认定每次都由缺少随机地址引起。

[系统服务对照](../sheng/drivers/QcaBluetooth/tools/native_macos27.py)和 [Core 5.4，卷 4 E 7.8.11](https://www.bluetooth.com/wp-content/uploads/Files/Specification/HTML/Core-54/out/en/host-controller-interface/host-controller-interface-functional-specification.html)表明，应先检查随机地址顺序。[H4 调度](daily/HesBtLive.inc)只在确认过复位、参数成功、地址类型为 1 或 3、系统没有先设地址且控制器可收命令时，暂存一次扫描请求并发出真实的 `0x2005`。等控制器确认和命令额度返回后发出原请求。若地址命令明确失败，仍交还真实扫描结果。若应答丢失则停止重放。系统自己设置的地址优先，不记录地址和设备名称。

用 [BTADDR](scripts/daily-report.py) 查看地址类型、重复过滤、系统设置成功数、补发数、确认数、状态、LE 启动成功数、放弃数和本轮首次错误。最后一项为 `opcode << 8 | status`。[回放](tests/bt-discovery.cpp)检查拆包、跨环、无效应答、额度另发、重复开关、拒绝及超时。验收需另看 `BTSCAN` 中真实设备报告和系统开关。

### GwMhwh 实机与修正

用户确认已进桌面，重新接线后 Mac 仍未收到平板系统的 USB 日志。下表按平板照片和用户反馈记录，不能用缺失的 USB 数据补推风扇和灯具状态。

| 功能 | GwMhwh 实机 | 下一版的判断依据 |
| --- | --- | --- |
| USB | 桌面控制程序显示 `C02D8000` | 见[复位后的检查](usb/README.md#复位后的检查)。先确认系统重新枚举，再看协商速率。 |
| 蓝牙 | 桌面脚本可执行。控制器启动，bluetoothd 和 BlueTool 启动计数 1 / 0，串口、HCI 和扫描均为零 | [双切片检查](daily/bluetooth.py)核对两个系统程序匹配 BLTH 的分支，确认 UART 值 3。系统程序还有针对虚拟机跳过芯片初始化的路径。HES 日用版只对 bluetoothd 选择实体设备配置，系统程序及签名未变。`BTHW` 计数表示系统服务读取过此配置。后续分别查 `BTTTY`、`BTHCI`、`BTSCAN` 和实际配对。 |
| 机身灯 | 面板已展开，查询无灯具 ID。用户确认常亮不亮 | 原厂 .117 的默认传感器名单未列出 `honor_rgb_light`。先按原厂请求默认实例，收到同名空列表后再请求该名称的所有实例。仅使用唯一有效 ID。面板显示目录、灯光配置读取和空回复计数，未发现灯具时不发送点灯命令。 |
| 风扇 | 没有转速记录，用户也未留意 | [风扇反馈](daily/HesFan.h)只保留有效转速峰值，沿用原采样与温控。桌面「灯效控制」可看目标、实测及本次开机峰值。转速过期时当前值标记未更新，历史峰值仍可查询。零目标、指令成功都不能单独证明转动。 |

[面板测试](tests/haptic-panel.m)覆盖首次等待、停转、反馈过期、历史峰值及旧版读取长度。[风扇测试](tests/fan.cpp)检查失速与超速值不会写入有效峰值。无需人工升温验证。

### xJwuO0 实机与修正

[启动记录](../private/boot-log.P7iODpHF/boot/live.txt)及[第二段](../private/boot-log.P7iODpHF/peripheral/live.txt)按同一轮启动合并。蓝牙和背灯均由用户确认仍不可用。本节的修正指随后修改的源码，离线回放只验证对应路径。

| 功能 | xJwuO0 实机记录 | 修改及下一次判断依据 |
| --- | --- | --- |
| 蓝牙 | `BTTLV 3200000 1154 42`，`BTID 1 1 9`，`BTSVC 1 1 0`，TTY 已注册但打开和 HCI 计数均为 0 | [系统镜像核对](daily/bluetooth.py)从 26C5035r 的 bluetoothd 和 BlueTool 两种 ARM 切片读取 UART 选择值，均为 3。设备树和 IOService 旧值为 1。两处统一为 3。系统可执行文件、签名和启动任务保持原样。看 BTTTY、BTHCI、BTSCAN 逐层判断。扫描报告可能重复，配对要另验。 |
| 机身灯和运动 | `RGBLINK 7 1 1 4 20 0 9 0 1`，灯具 ID 为空。加速度和陀螺仪已发现，无完整读数 | [生成器](daily/sensors.py)写全路径，原目录遍历仅查短前缀，两个目录都返回成功和 0 条。[回放](tests/sensor-directory.cpp)经真实 FastRPC 枚举并逐项打开 8 项配置和 87 项注册表，含 4 个灯光和 29 个 BMI 分组。SENSORFS 是调用、命中、缺失、写入、两个非空目录及两类文件读取次数。RGBQUERY 是查询所得空列表、失败数和最近两种错误。只在查到对应设备后允许点灯。 |
| 风扇 | `FANROUTE 2 5 0 0 1 0`。未启动 PWM | [原厂回放](tests/fan-stock.py)用本机 spmi-pmic-arb.ko 对照 1024 种组合。相同外设编号采用最后一个属于 AP 的写通道，IRQ 映射不授予写权限。两次选择不一致、通道变化或芯片类型不匹配都停用。继续看 FAN 的实际 RPM。 |
| USB 与外屏 | 电脑 USB 2 日志可读，`TYPEC 0 0 0 528 32` 仍未识别角色 | 详见[端口初始化](usb/README.md#hes-端口初始化)。没有从调试连接推断 USB 3、OTG 或显示器成功。 |
| 拔线关机 | `PSCI 65537 3 1` | 固件声明支持关机、重启，回调已持有。仍需保存临时文件后拔线验证。 |

xJwuO0 双击「蓝牙状态」提示没有访问权限。[桌面安装器](scripts/hes-user-idle.h)原先漏列诊断脚本，按普通配置文件安装。GwMhwh 将它与灯效、USB、电量脚本一起按用户 501、组 20、权限 0700 安装。普通配置仍是 0644。[安装回放](scripts/test-guest-commands.py)核对实际生成内容、文件模式和脚本语法，模拟核对所属用户和组。此权限只影响诊断入口，不会改变蓝牙服务或隐私设置。

可在仓库根目录运行 `python3.14 -B hes/scripts/daily-report.py private/boot-log.P7iODpHF/{boot,peripheral}/live.txt` 复核。不记录控制器地址或广播内容。

### 拔线关机

用户确认 8eERIU 未接线时点关机仍回桌面。XNU 的 `reboot_kernel` 已将 `RB_HALT` 分到 `HOST_REBOOT_HALT`，随后由 `halt_all_cpus(false)` 进入平台关机通知。旧版没有为 `PE_halt_restart` 安装最终回调。如果平台返回，ARM64 路径会停在循环中。此时看门狗可能复位，旧版没有末段日志可确认复位来源。

[日用服务](daily/HesServices.cpp)参照 [BaldurArmCpu](../UniXNU-baldur/package/BaldurArmCpu/ArmCpu.cpp) 的安装时序，核对 `/psci/method` 为 `smc`，再读取版本。0.2 使用基础调用，1.0 起分别询问两项功能。系统关机与 UPS 延迟关机只用 `SYSTEM_OFF`，普通重启只用 `SYSTEM_RESET`。[PSCI 调用定义](https://github.com/torvalds/linux/blob/master/include/uapi/linux/psci.h)与本机 Fastboot 重启使用的调用号一致。已有平台回调优先。拒绝断电不触发重启，不写启动目标，不改变槽位。电源键熄屏、空闲 C4 及经用户确认的 Fastboot 入口保留各自的流程。

`MARK DAILY PSCI` 的三个十进制值依次为版本、支持位图和本驱动是否持有回调。位 0 为断电，位 1 为重启。`HESPowerOffReady` 和 `HESRestartReady` 只表示已接好对应入口。实机验收需先保存临时文件，拔线点「关机」，等待至少一分钟，确认没有自己回到桌面或 Fastboot，再用电源键开机。若仍自行启动，先核对准备关机时的 `MARK FB PREP`、固件能力和下一次启动原因，勿以普通重启成功代替关机结果。

### 8eERIU 之后的诊断

- 「蓝牙状态」仅读取本次开机的计数。先看 Hamilton 初始化和系统服务，再看串口打开与 HCI 应答。BTHCI 记录发送、应答、复位、最近命令、最近失败及 2 秒超时。BTSCAN 分开记录经典查询、普通及扩展低功耗扫描启动、应答和报告数量。报告可能重复。记录里不保存地址、名称、密钥或原始报文。参见[完整 H4 回放](tests/bt-health.py)和 [Baldur 启动逻辑](../UniXNU-baldur/package/BaldurWireless/wuji_bt.cpp)。
- 初始登记使用 3200000。Hamilton ROM 先用 115200，切速确认后设备树、实体控制器与 TTY 公布实际档位。实物 UART 已确认的速率看 BTTLV。保留 macOS 系统签名服务。
- RGBLINK 记录三个本地端口、注册表、灯光查询、应答、异常包、RPC 和 TFTP 进度。[原厂 ARM64 回放](tests/rgb-stock.py)核对注册查询、灯光查询、常亮及动画请求。仅本机用户可发固定结构的请求。检查错误及延迟事件见[灯效回放](tests/rgb.cpp)。
- FANROUTE 依次记录失败引脚、检查阶段、类型、子型号、失败次数和是否继续等待。无风扇请求、转速反馈异常和引脚归属冲突单独处理。照片中的 6.418 至 7.245 W 是 USB 输入功率，包含充电。37.4 °C 为芯片测点，不能据此推断电池温度或风扇转速。

### 灯效、振动与风扇

- 桌面「灯效控制.command」提供常亮、呼吸、流光、彩虹、区域、颜色、循环次数和全部关闭。动作由 ADSP 处理。熄屏后关闭当前灯效，亮屏不重放。面板不会自行开灯。灯效供电与风扇使用不同 PMIC 的 GPIO11。
- 先等 `honor_rgb_light` 的真实 SUID。优先使用控制器清单。仅在没有清单时使用 .117 的应用灯编号 1000–1005，错误清单不会退回六区默认值。[原厂编码回放](tests/rgb-stock.py)比对 30 个动作的 1,347 字节。面板区分控制器清单与本机固定配置，迟到的清单会更新可选区域。区域编号不能代替实际灯珠位置。
- 同一个窗口底部有「试振左侧」和「试振右侧」。[HID 客户端](daily/HesFeedback.h)只选取名称、位置、用途、I²C 和内建标记均匹配的单个 HES 控制器，单次发出 50% 请求，驱动将本次增益寄存器设为 16，波形约 15 ms。总线或时钟忙时，左右各最多探测三次，已复位、读到不符芯片或用户请求失败时不重放。界面只报告提交状态。[模拟 HID](tests/haptic-panel.m)未从电脑向实物发送指令。
- 桌面「电量与功率.command」分列电量、USB 输入、芯片最高测点、风扇目标转速、PWM 和最近测速。绝不将充电输入当作平板耗电。电量固定占位、温度过期、转速未获得时均不能当成实测值。
- 目前按 SoC 测点连续三次达到 54.5 °C 或一次达到 65 °C 申请散热，连续 12 次低于 48.5 °C 退出。这是待验证的本版策略。转速目标为 7,000、9,800 和 12,400 RPM。原有 CPU、GPU 限温保护保留。档位来自 .117 范围内的本地选择。测速使用独立短窗口，两次无效、停转或超限时停止本驱动调速并保留错误。不接管原本正在运行的风扇。
- [原厂回放](tests/fan-stock.py)按请求周期 40,000 ns 核对四种 LPG 子类型的 328 组寄存器序列。[本地回归](tests/fan.cpp)覆盖转速、无效时序、所有权检查与供电失败。引脚功能与 PWM 定义另对照上游 [SPMI GPIO](https://github.com/torvalds/linux/blob/master/drivers/pinctrl/qcom/pinctrl-spmi-gpio.c) 和 [LPG](https://github.com/torvalds/linux/blob/master/drivers/leds/rgb/leds-qcom-lpg.c)。
- 电脑用 [daily-report.py](scripts/daily-report.py) 看数值记录。`RGB` 区分 PD、SUID、清单来源、待处理掩码和应答数。`FAN` 区分目标、测得 RPM 和异常。日志不记录灯效颜色、个人文件路径或位置。

### 灯效、音频与供电切换的离线复核

- [灯效回放](tests/rgb.cpp)覆盖 63 种非空选区、常亮和彩虹、正常应答、熄屏和强制关闭的 378 种组合。真实清单迟到时撤销已失效的区域。停止指令和清单变化都在发送前复核。风扇在调度间断超过 720 微秒时舍弃跨越间断的脉冲，余下部分至少采到两个完整周期才估算转速。只在采样完整时判定无转动。
- [电池工作线程](daily/HesBattery.inc)把 UCSI 的连接代次、供电模式和方向独立于 USB 数据角色看待，丢弃换线时的跨接样本。两次 ONLINE 均有效且一致，才能发布电源状态。扩展坞方向切换、延迟回包、缺失末次回包和短重试均有[回放](tests/battery-worker.cpp)。不发送充电策略、工厂校准或未经证实的整组服务就绪消息。
- [内置音频](daily/HesAudioWorker.inc)中，功放未就绪时仍允许系统请求录音。按需录音只释放本次所申请的 MACRO、DCODEC 和 TX 时钟。播放图失败按相反顺序退出。DSP 明确拒绝映射才能换地址重试，超时或资源归属不明时隔离。覆盖[建图、超时和释放失败](tests/audio-route.cpp)。外屏使用独立的 DMA 区间。
- [蓝牙 H4 接收](daily/HesBtInput.h)参照 [Baldur](../UniXNU-baldur/scripts/build-baldur-qca-bluetooth.py)保留控制流量的做法，按 UART 分段重组完整帧。接收压力大时只允许丢弃完整的 LE 广播事件，避免把半包交给系统。`BTRX` 单列广播丢弃和其他拥塞。[切分和饱和回放](tests/bt-input.cpp)不能证明系统蓝牙服务已经识别控制器。

### RTC 和电量计的时序

[旧实机记录](D60.md#L663)里的 PMK8850 数值是硬件计数。HES 的原厂 `rtc-pm8xxx.ko` 在 `honor_rtc_time_daemon_init` 读取全局 SMEM 项 135，在 `honor_rtc_time_daemon_read_time` 将其偏移 16 字节处的 64 位值与计数相加。两份 HES 设备树都未声明可写 RTC 或 NVMEM 偏移单元。参考 [Sheng 的时钟注册](../sheng/package/BoardClock.cpp)、[Linux PMK8350 寄存器](https://github.com/torvalds/linux/blob/master/drivers/rtc/rtc-pm8xxx.c)和 [SMEM 布局](https://github.com/torvalds/linux/blob/master/drivers/soc/qcom/smem.c)。

- [板级读数](daily/HesRtc.h)要求全局项恰好 488 字节、RTC 计数前后偏移相同，且匹配实机 APID 78 和写所有者 4。仅通过 EE0 观察通道读 `0x6146` 和 `0x6148–0x614b`。不创建共享项，不访问 SDAM 偏移，不写校准区。日历有意限定在打包时间至其后 366 天之间，拒绝时沿用旧版临时时间。系统校时仍可覆盖。
- `RTC` 日志第一项为来源或回退原因，第二项为电量计时间应答。只有有效读数与系统日历相差不超过两秒时才发 OEM `0x32`。时间和型号的应答均无事务号。时间请求已发且超时，此次启动停止后续配置。若偏移不可用，跳过时间设置，沿用型号及 QBG 检测路径。未收主表事件不下发 QBG 曲线。没有电流、电压或充电策略设置。
- [ARM64 对照](tests/rtc-stock.py)在替代 SMEM 和 PMIC 的内存模型上运行 .117 原厂函数，核对 18 组时间和完整 532 字节消息。[本地测试](tests/boardrtc.cpp)覆盖缓存区、非缓存区、错位、回绕和无效时间。偏移实际存在与否及电量变化仍待实机确认。

下方按各历史构建保留当时的证据。

## 日用外设集成

当时已刷 [qUmCwZ 均衡版](../HANDOFF.md#qumcwz-均衡版已刷入)。保留 [sdYszu v13](../HANDOFF.md#sdyszu-v13-已刷入) 的双网络自动连接、Wi-Fi 刷新、蓝牙提前登记和 HES .117 电量计基础注册。沿用 M6 外置包。下方各表按原构建记录保留。

### qUmCwZ

* [熄屏触摸](package/HesDaily.h)不再请求唤醒。手指一直按住时，亮屏后也要先完全抬起才能重新送出触摸。保留物理键路径。开机换帧不能代替熄屏后的实际使用验证。
* [菜单栏初始偏好](scripts/hes-menu-defaults.h)在登录前仅替换临时 Data 上与 M6 原始字节、所有者及权限一致的文件。包含控制中心的 Wi-Fi、电池显示和电量百分比选项。电池图标仍需要有效的系统电源服务。
* [电量计注册](daily/HesBattery.inc)只对 GLINK 未能入队的请求重试，最多 500 ms。成功入队后不重复发送。[实机回包](../private/boot-log.txDkO5/desktop/live.txt)已有 `QBG 1 1 80`，表示基础注册收到成功应答。随后仍出现 5000、2000、4000 组合和 4,000,000 µV 固定值。独立电压通道为 4,429,000 µV。继续拒绝占位电量，未按电压换算百分比。

### MqCR5H 运行与外设修正

下列基线取自 [MqCR5H](../private/boot-log.pgedo8ht/live.txt) 和两段续采。xJ1Zsu 使用同一份 M6sKO1 外置数据，只更换 boot_a。

| 项目 | MqCR5H 证据 | xJ1Zsu 改动和验收 |
| --- | --- | --- |
| 亮屏触控 | [连续区间](../HANDOFF.md#mqcr5h-触控停止上报)内传感器在更新，HID 没有新报告。无 SPI 错误和队列丢弃 | [背光](display/HesDailyIO.inc)区分请求、发出 0x51 和确认。480 ms 后仍未触发零亮度时撤销触摸拦截。已触发但未确认时等非零亮度完成。[首个唤醒手势](package/HesInput.cpp)只请求一次唤醒，整次抑制，抬手后接受新点按。原有触点仍会抬起 |
| 亮度 | QxiaAZ 移除自动亮度，用户确认手动亮度稳定。旧包有四次 DBVWAIT | [系统亮度接口](daily/HesSystemLight.inc)只接收手动位置与过渡。用 SYSTEMLIGHT、FADE、DBV 对照请求与实际完成，失败命令不能重放。 |
| Wi-Fi | [首连成功](../private/boot-log.pgedo8ht/live.txt#L1328)，[收发峰值](../private/boot-log.pgedo8ht/live.txt#L3105)为 41,215 / 3,733 kb/s。约 909 秒后[收到有电状态的断开请求](../private/boot-log.pgedo8ht/live.txt#L10383)，未确认发起者 | [BootLink](daily/HesJoin.h)仅对预置首连过滤首次 500 ms 内成组的断开请求，不再限定开机 45 秒内。主动断开若被过滤，半秒后可再断开。切换网络和关 Wi-Fi 仍立即执行，关后重开可恢复托管配置。JOIN 7 为过滤，8 为受理，9 为重新关联 |
| 蓝牙 | [BTID 3 5 9](../private/boot-log.pgedo8ht/live.txt#L1250)。补丁和配置分别传输 1,154 和 42 段，复位完成，随后无有效版本或地址 | 本机 .117 的 PatchDLManager 使用新版 NVM。按 [Hamilton](daily/HesHamilton.h) 校验标签并改 RAM 副本。3.2 Mbaud 下只清标签 27 数据第二字节的最低位，保留第一字节。只有发布控制器后才报就绪。发现和配对单独验收 |
| 扬声器 | [SOUND -16 20739 65536](../private/boot-log.pgedo8ht/live.txt#L977)为读取首颗 FS192x 地址 0x51 的寄存器 3 失败。音量键可调不表示 PCM 已播放 | 按 .117 qup_i2c4 的 GPIO72、73 配置 [I²C 上拉](daily/HesFs.h)，校验属主和回读，禁止重复写。AMPBUS 记录错误、IRQ 和 SDA、SCL、SDZ 电平位。保留两颗功放、时钟和保护检查。不自动播放测试声 |
| 电量 | [48 字节主表](../private/boot-log.pgedo8ht/live.txt#L1092)仍报 50% 和 4,000 mAh，计数大于满充。备用表同为 4,000 mAh | 原厂启用的 BXCZGA 设计为 10,000 mAh，不能代替实际电量。继续[拒绝占位表](daily/HesBattery.h)，不改充电与校准参数 |
| 开机 | [外置包读取 17,273 ms](../private/boot-log.pgedo8ht/live.txt#L168)，IOMedia 18,918 ms | [外置只读区域](system/external_ram.inc)按缓冲余量合并，单次最多 14 页。保留边界、完整性和所有权检查。普通读取上限不变。[实机](../private/boot-log.sq1om6rq/live.txt#L121)为 1,094 次、读取 3,195 ms、摘要 48 ms、IOMedia 4,835 ms |

[TOUCHGATE](display/HesDailyIO.inc) 三个十六进制数依次为是否拦截、原因、上次确认的 DBV。原因 1 请求熄屏，2 取消尚未送出的熄屏，3 非零亮度确认，4 未发出熄屏时超时撤销。THP WAKE 只记录唤醒手势开始。旧包没有这两项，主机复现不能单独证明实机触发了同一路径。[回放](tests/daily-io.cpp)覆盖总线持续占用、仅发选页、零亮度已发未确认、按住唤醒和真实熄屏。结合[实际 HID 生产代码测试](tests/touch_delivery.py)与[按 USB 实例统计](scripts/daily-report.py)复查。

### 两次喂狗中断与外设验证

**重启。** [两轮记录与时间线](../HANDOFF.md#2nn5mn-意外重启调查)指向 PMIC 看门狗服务中止，复位源尚未确认。[Linux SPMI 驱动](https://github.com/torvalds/linux/blob/master/drivers/spmi/spmi-pmic-arb.c#L489-L504)会保护访问序列。HES 采用[非阻塞互斥](patches/xnu/hes-pmic-observer.patch)，避免按键观察器和喂狗并行访问总线。只在已有成功记录且读出 0x46 或 0x47 寄存器异常时，才对这两类异常完整复查。总线忙和原有的读丢弃也可复查。上限两次，间隔 250 ms。保留映射、属主、寄存器整组比对以及硬件超时与复位策略。不会重放写入或重试拒绝、超时。运行 `python3.14 -B hes/scripts/test-pmic-d99.py` 可复现瞬态、持续异常和并发用例。

**亮度。** 2nn5mn 的 [SYSTEMLIGHT -2](../private/boot-log.0joj3kw8/live.txt#L1028) 表明系统写请求未获驱动接受。核对本地 26C5035r 系统服务已有权限后，[系统控制](daily/HesSystemLight.inc)只接收已支持的显示命令。LIGHTOWNER 记录调用方权限类别，1 为本地或管理员，2 为系统亮度权限，3 为显示参数权限。QSH 样本有效后再发布 [Sheng 光感 HID](../sheng/package/ShengAlsHidService.cpp)。[自动亮度](package/HesBrightness.h)保留 16.16 精度，提亮和调暗曲线基准 540、840 ms。限制每次成功写入的变化量，忙时实际时间可以更长。只有显示总线忙时才将重试缩到 4 ms。DBV 和 FADE 的原始数字为十六进制，分别报告亮度、档位、尝试计数和过渡步数、最大差值、忙次数。

**网络。** [2nn5mn 首轮自动连接](../private/boot-log.0joj3kw8/live.txt#L1109)后记录到[断开请求](../private/boot-log.0joj3kw8/live.txt#L1383)，[第二轮](../private/boot-log.0joj3kw8/live.txt#L9101)同样如此。参考 [Sheng](../sheng/package/WifiNet.cpp#L240)，[启动保护](daily/HesJoin.h)仅在首次自动连接的前 45 秒合并一次 500 ms 内的解关联与取消认证请求。关网、换网直接执行。若启动期间手动断开恰好是第一组请求，也可能需要再断开一次。日志不记录网络名称或口令。

**电池和蓝牙。** 2nn5mn 成功收到 532 字节主表响应，有效载荷 48 字节，SOC 5000。旧解析把偏移 40 的 425496 误当作剩余容量。备用表也给出 50% 和 4000 mAh。两者均拒绝发布。GAUGERAW0/1 各保留六个有符号字段，不记录填充区，不写充电参数。蓝牙补丁及 NVM 已传输，复位成功后阶段 9 失败。[新版解析](daily/HesHamilton.h)按 H4 长度组帧，检查完成事件操作码与状态。BTID 报告版本和地址读取结果以及所处阶段，不打印地址。只在本机固件、复位与版本都确认且未报控制器错误时允许回退到已加载的本机 NVM 地址。配对和扬声器播放须另验。

用 [daily-report.py](scripts/daily-report.py) 按枚举分开统计。旧日志没有寄存器值，后续 `MARK PMIC READ` 只记录异常寄存器编号、值和计数。未见下一次成功不等于已证实硬件复位，须结合采集时长与设备状态。

### 系统控制与断线恢复

**上版实测。** [7JWsck 的两次启动](../private/boot-log.b3jhtlv9/live.txt)都在 5 GHz 上完成过关联。第一次在开机约 129 秒接通，约 172 秒回到空闲。第二次约 131 秒接通，约 139 秒回到空闲。第一次只有两个有效的流量采样，最高接收 18,288 kb/s，不能当成跑分。两次都出现了电量备用表 50%、蓝牙阶段 8 失败、音频 -16。环境光已有 2,697 和 5,049 次采样。复查命令只显示数值，时间取相邻的 VM 采样。

```sh
python3.14 -B hes/scripts/daily-report.py private/boot-log.b3jhtlv9/{,daily/}live.txt
```

| 部分 | 改动 | 实机判断 |
| --- | --- | --- |
| 桌面 | 日用启动包不再装自制状态菜单、启动项或「平板控制」。沿用 M6sKO1 时，[挂载助手](scripts/retire-controls.h)在临时 Data 上核对原应用 3 个文件的所有者、目录结构和摘要，匹配后移除。保留原外置包 | 登录后无自制菜单或桌面应用。系统控制中心、系统设置和实体键单独验收 |
| 亮度 | [系统接口](daily/HesSystemLight.inc)接收手动亮度和过渡时间。[曲线](package/HesBrightness.h)在 17 个面板值间插值。最低手动过渡 72 ms，熄屏和恢复即时。 | `SYSTEMLIGHT 1` 代表已注册，`2` 和请求数代表收到写入，-1 表示未注册，-2 表示权限不足。长按音量键调音量。 |
| 无线 | [Sheng 的重复电源请求处理](../sheng/package/WifiNet.cpp)避免 SET ON 清掉已建立的连接。取消因空闲直接断线的旧判断。预存网络意外掉线后按 2、4、8 秒退避，持续稳定 60 秒恢复次数。手动断开、关网或选其他网络优先 | `JOIN` 事件 1 电源操作，2 系统请求断开，3 丢失连接，4 关联完成，5 恢复尝试，6 任务启动失败。结合 `NET 6`、`RATE` 和实际网页判断 |
| 电池 | 依据 .117 的 OEM 消息发送一次链路就绪通知，再读主表属性 7。设计容量 10,000 mAh，满充容量、当前电量分开读。拒用 4,000 mAh 占位电池，真实的 50% 可以显示。未取得可靠值前暂不发布电池。未修改充电控制 | `GAUGERX` 依次为通知和请求返回码、消息长度、字段长度、原始电量、计数、满充。对照 `PACK`、`GAUGE`、`BAT` 和系统菜单。45 秒无新有效读数标记过期 |
| 蓝牙和声音 | [Hamilton](daily/HesBtTransfer.inc)按本机固件模式传输，分段解析 HCI 事件，验证切速及最后确认，限制串口阻塞。音频保留保护，记录功放最后一次操作 | 核对 `BTSTEP`、`BTTLV`、`BTACK` 后再验收发现与连接。音频 -16 时读 `AMP`。未验证实际播放 |
| 开机 | [外置读取](display/batch.inc)走系统卷同一套已核对范围的读路径。保留范围、只读和完整摘要校验。只在 DMA 完成后批量复制到普通内存 | `EXT ms` 记录分配、读取和摘要耗时，首读为微秒。7JWsck 两次 `IOWAIT match IOMedia` 分别为 33,646 和 33,455 ms，需结合窗口服务和桌面启动点对照 |

离线验证用 `bash hes/scripts/test-daily.sh`。以 M6sKO1 打包时沿用本机私有工作目录和对应环境变量，额外检查应用清理。保留整包回读、成品 ARM64 回放和显示测试，未跑三卷回归。下方历史版本中的自制面板仅对应旧构建。

### 7JWsck 实机排障

HLH6Hq 实机恢复内置 Goodix，用户确认能上网，仍有菜单边缘裁切和一次卡死。上一版只有无线驱动状态 20，缺少网络吞吐量。下列改动复用 M6sKO1 的外置初始卷。私有配置只保存在本机，日志不需要网络名称、地址、密钥或包内容。

**Wi-Fi。** [收发适配](daily/net_port.py)将本地 [Sheng 9214e84 的 WifiNet](../sheng/package/WifiNet.cpp) 和 [ShengEthernet](../sheng/package/ShengEthernet.cpp) 中的收发代码应用到 Iceland ed9dc17 的 HES 副本，保留 HES 的无线启动、en0 和预存网络逻辑。使用 Ath12kWifi aa9a1b0 的校验结果，接收预分配改为 64 包，单批上限 128。发送仅在队列从空变为非空时请求唤醒。按传输层要求上报 TCP/UDP 校验能力，保留发出 IPv4 包头的软件校验。保留 BPF 的 ARP、DHCP 处理。

HES 没有覆盖 createOutputQueue。[主机回放](tests/net-port.py)复现旧控制器把临时缓冲不足转换成 1，即 Darwin 的 EPERM。现在向上返回 ENOBUFS、ENOMEM 或 EINVAL，成功和失败都只移交或释放一次。收到的有效数据在交给系统后主动更新接口统计。修正计数也可能改变系统显示的速度，提速幅度需在相同 AP、相同任务下测量。

[菜单](daily/HesStatus.m)展开后每秒更新一次。实时速率按 en0 的字节差和实际毫秒计算，断开、计数回绕和长时间无采样会丢弃对应区间。发送链路是驱动报告的无线速率。两项都不能直接当成宽带上限。

| USB 记录 | 数值含义 |
| --- | --- |
| MARK DAILY WIFI | 驱动阶段、会话位图（1 控制会话、2 已扫描、4 关联）、自动连接阶段 |
| MARK DAILY NET | 站点阶段（6 已连）、结果、频率 MHz、信号 dBm、发送链路每单位 0.1 Mb/s、带宽枚举、空间流数、PHY 枚举 |
| MARK DAILY RATE | 最近一次有效间隔收发 kb/s、累计接收错误与分配失败、发送入队拒绝、批次数、最大批量。活动时每 5 秒抽样一次，静置每 30 秒一次 |
| MARK DAILY BAT / GAUGE | 电量或状态码、充电状态、USB。主表百分之一百分点、后备容量、主表满电容量。-1 表示相应字段缺失 |
| MARK DAILY RPC / ALS | 旧包的传感器 FastRPC 与光感采样计数。手动模式取消采样后不再输出。 |
| MARK DAILY AUDIO / BTSTEP | 播放阶段、HAL 服务、已完成周期。蓝牙控制器、错误阶段、初始化位置 |

**显示与外设。** [SkyLight 布局](scripts/hes_screen.py)借用 OPPO 的圆角判断，短边除以 15，原生 96 点，720 档 48 点，左右 31 点。保留实体摄像头位置、手动缩放和原有触点映射。100 组[指令回放](scripts/test-menu-height.py)只验证布局计算。对照实体圆角仍需看实机。光感按 .117 的 dsp-iova-format=1 和 OPD2515 将 DSP 会话编号放在位 56，保留现有地址区，回包按请求上下文匹配。音频在启动 DSP 之前注册 adsp_apps，首轮轮询之前注册 IPCRTR 与 FastRPC。放音仍等 DSP 和扬声器检查通过。

**卡住。** [旧版首发 SIGBUS](../private/boot-log.j2p776p0/daily/live.txt#L2500)对应 KERN_MEMORY_ERROR。后续[重复退出栈](../private/boot-log.j2p776p0/stall/live.txt#L115)用同版 26C5035r 的 dyld 缓存核对，slide 为 0x142c0000。去除偏移后 0x1828dff34 位于 WSSystemCanCompositeWithMetal，0x1828382fc 进入 activate_compositor_default，0x182a8fcac 在 WSInitialize。首次故障的内存对象和重新初始化失败的原因仍要分开核实。新内核只保存最近 128 个 VM 事件的数值标记，在 WindowServer 异常时输出同线程最近三项，最新在前，0 表示无可用记录。对照 XNU bsd/sys/kdebug_triage.h 的 vm_subsys_error_codes，结合 MARK WS METAL、OPEN、CLOSE 和 WS PATH 确定中断阶段。原始异常和设备保护保持不变。

### 内置触控、音量键与菜单栏

Goodix 驱动留在内核。触控和 USB 共用固件交接的资源状态，ARM64 命令行共 1024 字节，包含结尾符号。uohQqu 基础参数为 843 字节，原来的后续记录最长 196 字节。十位随机标签和四位内存槽号可导致固件跳过 `ret183` 与 `mod183`，使触控挂接检查返回 `0x20`，USB 在检查保留状态时返回 3。实际两次故障都没有 USB 记录，仍须上机验证。

[缩短字段名](scripts/hes_handoff.py)仅影响日用版的七个内部参数，保留所有寄存器值、校验条件与资源保护。最长 1013 字节。[主机回放](scripts/test-handoff.py)使用生成的引导源码，模拟硬件输入与内存，分别验证原版和新版的空间判断。成品还核对内核读取字段、真实参数和装入后的菜单布局。外置 Data 包内容不变。容器有剩余空间，40,902,656 字节属于当前布局，不能据此推断设备最大可启动尺寸。

[菜单边距](scripts/hes_screen.py)参考本地 OPPO Pad Mini 55fb074 的 MenuBarAgent 与 AppKit，在同版 26C5035r 的两侧把 20 点调整为 31 点。保留去除软件药丸的两项改动。原始指令在 OS 和 SystemOS 两个镜像中[只读核对](scripts/test-hes-screen.py)。未引入其他屏幕的物理半径、触摸坐标变换或登录缩放。

[平板状态](daily/HesStatus.m)在图形会话里启动。T 为 Goodix 阶段，低七位 6 表示控制器初始化，7 读取，8 收到首帧，9 完成基线，最高位表示工作线程退出。G 为控制器错误，001 到 004 对应寄存器映射、串行控制器、供电、配置，1xx 表示传输域阶段。F 为累计帧数。USB 为启动工作线程返回值，FFFFFFFE 表示未开始，FFFFFFFF 表示尚未返回。桌面启动 40 秒后若仍未校准，短暂显示不拦截点击的窗口，校准完成即隐藏。仅显示计数和状态，未记录触点位置、标识、网络名称或密码。

### 外置固件容量评估

用 .117 文件按 4 MiB 独立 LZMA 块、preset 6 测量。ADSP 和设备树合计 10,996,430 字节，KIWI 五个文件 2,997,105 字节，蓝牙两个文件 183,596 字节。合计约 13.52 MiB，未计 APFS 元数据、块边界与打包填充。实际 boot 节省量须重新打包测量。当前固定预留 56 MiB，单删文件不会改变输出长度。

M6sKO1 已部署[外置临时 Data 初始镜像](#albajf-外置-data-初始镜像)。内核从 unixnu 读取并验证初始镜像，各外设只读来宾文件。个人配置也在该镜像内，禁止公开。使用相同外置内容开发驱动时，本机运行 `bash hes/build-daily.sh --reuse-m6`，保持 boot 长度 40,902,656 字节。

默认直接启动构建以用户复测能进桌面的 [aLbAJf](../private/ufs-active.aLbAJf/release/SHA256SUMS) 为基线。运行 `bash hes/build-daily.sh` 构建通用版，`bash hes/build-daily.sh --reuse-xfk3xm` 从本机已校验的私人包沿用预存网络和蓝牙身份。私人版不要分享。`--yk` 保留旧对照路径，`--boot-menu` 单独构建菜单版。以上命令均不刷机。

使用当前外设驱动重新链接内核，按 [原包对照检查](scripts/test-yk-daily.py) 校验启动入口、内核参数和设备树。保留固定刷新、三缓冲请求、异步 GPU 提交及受保护直出，继续停用提前唤醒、实验中断与分段计时。原版 38 MiB 的载荷区扩展至 56 MiB，新增外设 DMA 保留区。原版实机结果不能替代新版启动验收。

[01AUJA](../HANDOFF.md#01auja-同尺寸实测) 仅供对照启动体积。其「平板控制」保留界面，未打包无线、蓝牙、音频和自动亮度所需的固件与服务。以下外设验收使用完整日用版。

[KWrlIi 签名版](../HANDOFF.md#kwrlii-签名版)以 HES-W00 的 .117 固件和 26C5035r 系统为目标。0S1IAQ 和 OR40nZ 均在 BL2 解析 AVB 时返回 fastboot。KWrlIi 和不含新增外设的 6fCxsS 均出现循环重启，[已恢复原厂并核对日志](../HANDOFF.md#恢复与对照)。[In8xg3](../HANDOFF.md#in8xg3-入口诊断)仅供入口诊断，不包含本节的外设。下面列出日用镜像已集成的功能和实测方法，[待确认项](../TODO.md#当前问题与验收顺序)仍需在设备上逐项核对。以下入口均不依赖登录时自动切换分辨率。

### 桌面「平板控制」

| 功能 | 操作和预期 |
| --- | --- |
| 无线网络 | 私人版开机等待连接服务，搜索可见、名称完全匹配且受保护的接入点。使用 WPA2 个人模式，混合网络须允许 WPA2。隐藏网络和仅 WPA3 的网络不适用。最长等待约 180 秒，其中服务可用后最多约 75 秒，最多提交 3 次连接。手动操作优先，口令错误或模式不支持时停止。重启从镜像重新载入原配置 |
| 联网状态 | [面板](daily/HesControls.m)显示「正在查找预存网络」「正在自动连接」「已关联，等待 IP」「已连接，已获取 IP」等阶段。关联后核对 en0 已启用且有可用地址。地址就绪后仍需分别验证 DNS 和网页访问 |
| 亮度与光感 | 使用系统亮度滑块。QxiaAZ 仅记录光感数据，不再发布光感 HID。后续构建同时取消采样和专用传感器 FastRPC。 |
| 熄屏与唤醒 | 按键就绪后短按电源键，使用电源键唤醒。熄屏时触摸被拦截，亮屏后须先松手。HD224 DCS 亮度归零仍保留触控和处理器运行，未实现深度休眠。 |
| 音量和播放 | 短按音量键调节一级，单键按住约 0.46 秒后每 140 毫秒重复调音量。两键一起按没有亮度操作。熄屏时先唤醒。面板的扬声器音量及静音只作用于已选为默认输出的内建声卡。输出为 48 kHz 双声道。先验证低音量与停播，未接入麦克风 |
| 电量和蓝牙 | 电池读数来自只读服务，核对百分比、充电状态与温度。充电控制及快充未调整。蓝牙栏反映控制器启动阶段，配对和耳机路由需要独立验证 |

### 实现和排障

- 触控先于无线和音频使用共享电源控制器。日志 `MARK DAILY TOUCH` 的首个数值为 7 时已开始读屏，8 是首帧，9 是基线完成。最高位 0x80 表示线程退出。连续 1 秒没有首帧但已经完成供电时，允许无线继续启动。物理键仍由显示工作循环单独处理。
- [设备映射](daily/HesRoutes.h)在存储与 USB 共用的锁内登记及回读，保留启动、USB 和触控位置。只允许现有无线、音频和传感器的 9 个固定匹配值。`MARK DAILY ROUTE` 依次为槽、流编号和结果。1 表示安装或复用，2 表示释放，负值表示拒绝。未知变化仍会导致检查失败。
- 对照本机 .117 的 `adsp_battery_update_work`、`hihonor_oem_glink_oem_get_prop` 和 [honor-ylp-linux](../honor-ylp-linux/kernel/0001-linux.patch#L20234) 的只读查询。主电量计回复为 532 字节，有效载荷 48 字节，按 .117 的 `adsp_battery.ko`，有效载荷偏移 4 为百分之一百分点，20 为满充容量，32 为剩余容量。SW27k6 的原始回复对应 50%、4000 和 2000 mAh，仍属占位组合。旧包打印的 40 和 44 两处数值不可用于计算容量。超时、格式错误或数值异常时，使用同一轮有效的 BATTMGR 采样。`MARK DAILY GAUGE` 依次为主表、备用表和主表满充容量，缺失分别用 -1、-1、0 表示。无充电控制写入。
- 无线通过 ShengEthernet 在 `en0` 上提供网络。新菜单通过 HES 驱动和系统网口读数显示状态。斜线表示未关联，感叹号表示已经关联但还没有可用地址，普通图标表示已获得 IP。可点击打开「平板控制」。DNS 与网页访问须独立验证。

- [服务启动](daily/HesServices.cpp)避开显示工作循环，先检查 ADT 中预留的 DMA 区间与固件，再启动对应设备。音频和光感使用 `0xafd00000..0xafd70000`，无线使用 `0xb0000000..0xb8000000`，区间不含右端。沿用 3ydom0 显示策略，移除 aLbAJf 实验中断、提前唤醒与 SPAN。USB EP0 中断恢复最多尝试两次重新枚举。
- [无线](daily/ath12k.py)基于 Sheng、Iceland 及固定版本的 Linux ath12k。KIWI 走 PCIe 0，使用本机板级固件。连接服务由 launchd 启动。[自动入网](daily/HesJoin.inc)使用 `/private/var/firmware/kiwi/hes-join.bin`，私有文件权限为 root:wheel 0600。里面含网络名和等同入网凭据的派生密钥，镜像不能分享。[蓝牙](daily/bluetooth.py)复用 Sheng QcaBluetooth，Hamilton 走 QUP3 SE5 与 H4 UART，个人版写入本机控制器地址。Wi-Fi 和蓝牙共用供电，分别记录初始化结果。
- [物理键与自动亮度](package/HesDaily.h)结合原厂 PON、GPIO、HD224 和 STK6B9x，命令经[显示工作循环](display/HesDailyIO.inc)提交。[电池服务](daily/HesBattery.inc)使用 Iceland 的 SOCCP GLINK 通道及[本机属性映射](daily/HesBattery.h)，只发查询。有效采样约每 10 秒更新一次，45 秒未更新标为失效，未推算剩余时间。
- [音频链路](daily/HesAudioWorker.inc)接入 Sheng CoreAudio HAL、AudioReach 和原厂 FS19v4 双功放，功放地址为 0x51 和 0x50。出现总线错误、硬件保护或数据超时时停止输出。模拟回放可核对声道、静音和缓冲区，不能证明扬声器已经发声。
- USB 日志过滤 `MARK DAILY`。正常应见 `RAM 1 1 0` 和 `FW 7 1 1`，FW 的低三位依次对应 ADSP、Wi-Fi 和蓝牙。再看 WLAN、BT、DSP、LIGHT 及 HAL。SOUND 20 表示声卡发布，21 表示开始输出，22 表示收到首个完成通知，23 表示停止。BAT 正常时依次为百分比、状态和 USB 标记。异常时保留首个负值和时间，不采集网络身份或密钥。

### 离线构建与校验

在依赖和原厂固件已就绪的本项目根目录使用 [build-daily.sh](build-daily.sh)。默认构建不带个人配置。`--personal` 在终端隐藏输入网络资料，`--stock SERIAL` 通过 ADB 只读获取对应原厂设备的蓝牙地址。命令不会写入平板或切换启动模式。不要将口令放在参数或环境变量中。

[模拟测试](scripts/test-daily.sh)覆盖开机自动连接、按键、光感、亮度命令、电量、音频和 USB。成品再做 [ARM64 回放](scripts/test-daily-linked.sh)与[解包检查](scripts/finish-daily.py)，从实际 boot 镜像只读核对临时 Data、权限、启动策略和应用签名。[固件解压器回放](tests/packed_sdk.c)对照 64 KiB 临时空间逐块检查结果。清理时只删除本轮校验匹配的中间件，保留成品、恢复镜像、校验清单和简短报告。

[日用构建](scripts/package-daily.sh)保留 Android v4 原始镜像和 SHA256SUMS，完成回放、解包检查和文件校验后结束。默认不生成或调用开发密钥。原始镜像仅完成离线验证，不能据此判断整分区一致性或设备接受情况。历史完整开发签名包仍可用下方工具单独复核。

### 启动分区核对

[build-daily.sh](build-daily.sh) 加 `--boot-menu` 可启用 [xfK3XM](../HANDOFF.md#xfk3xm-日用引导菜单) 的启动提示。默认构建保留静默启动。菜单版显示早期绿白标记和固件输出，倒计时 3 秒后自动启动 macOS。显示和 UFS 仍使用原日用配置。可与原有个人配置选项配合使用。

[原始载荷检查](scripts/preflight-e9.py)只覆盖构建输入。旧目录的 `verified` 或 `SHA256SUMS` 不能证明写入后 96 MiB 全部一致。[Dk0upx 回退](../HANDOFF.md#dk0upx-回退核对)已实测短镜像留下前一版的 AVB 信息。

用 [hes_avb.py](scripts/hes_avb.py) 的 `--verify` 复核项目开发版完整文件。若已获授权并独立读得设备上全部 100,663,296 字节的 SHA-256，追加 `--readback-sha256 "$BOOT_A_SHA256"` 做对比。工具全程离线，不接触设备。缺少读回时只记录本地核验通过。摘要不一致时停止启动测试，保留证据。原厂恢复包另按原厂备份摘要核对。

### KBL 错误计数和 A 槽重试

HES-W00 上的两种计数可以分别核对。[xfK3XM 同槽复测](../private/boot-log.8I0Ue9/retry.log)时，KBL 的 `help` 将 `clear errorcount` 标为清除 KBL 自有计数。首次已返回 `KBL-owned errorcount cleared and verified`，无需再发一次。随即读回 `slot-retry-count:a` 仍为 0。只有重新激活当前 A 槽后才读到 7，符合 [AOSP 的槽位说明](https://source.android.com/docs/core/architecture/bootloader/updating)。本次未用旧脚本的 B → A 流程。

主机通过 `adb shell -T` 分别执行 KBL 命令，连接结束后仍能用 fastboot 查询。该次启动由主机明确发出一次 `fastboot reboot`，未测试交互式 `exit` 会不会重启。切换到 KBL 的 USB 枚举是 `18d1:d0d1`，计算开机时间从实际重启后断开开始。

## 早期分项试验记录

最近的[桌面、触控与崩溃记录](DESKTOP-15DGbk.md)涵盖 3a8KqC、15DGbk 和 8c78Tu 实机结果，以及 Fbmf6M 离线验证，附[只读 UFS 数据](ufs/CANOE-MCQ.md#8c78tu-自动重启)。[开发指南](PORT.md)列出依赖、测试和未完成项。下文按开发阶段保留独立驱动和早期试验的记录。

在项目根目录运行 `bash hes/build.sh`，附加 `--gpu` 可同时回归 GPU。输出位于 private/build/libHesDrivers.a。此文件只用于 arm64e 离线开发，目标系统尚未预链接或实测。IOHIDDevice 的 SDK 弃用警告仍在。

## 显示和亮度

实机为 EDO HD224 ver_002，DSI0 命令模式、单接口、两个 DSC 编码器、每片 720×16、10 bpc、压缩后 8 bpp。屏幕亮度由 DSI DCS 控制。未使用一加双 KTZ8869 或其四路 VIG 直接扫描代码。

panel.py 校验实机型号、分辨率、拓扑和包边界，在 private/build/PanelData.h 生成 60、90、120、165、185、240 Hz 的时序、PHY 数据及原厂切换命令。原始命令只在本地生成。HesPanel.cpp 通过同步回调传给平台。hes_panel_attach 必须在 GOP 服务发布前由已完成初始化的 DSI 主机调用。回调和运行期间的亮度与模式请求须串行，提交失败时平台应回滚。GOP 完成拷贝后通过 hes_panel_present 请求刷新。没有注册主机时保持原先的 GOP 拷贝行为，不能推断屏幕已刷新。

亮度范围为 0 或 8 至 16383。捕获时 Android 请求值 4731 而 actual_brightness 为 0，不能据此证明面板实际亮度。设备树带 bl-inverted-dbv 标志，待确认荣耀驱动字节顺序。Unknown 状态禁止发包。还缺 DSI 主机实现、TE 同步、DPU 实际管线、休眠恢复及 macOS 亮度控制入口。

## 电池和 USB-C

平板端双击「电量与功率.command」查看最新一轮采样，退出后不再轮询桌面。仅在临时 Data、已启用静置策略与系统卷直读的版本中安装，不覆盖同名文件。电脑端用 `python3.14 -B hes/scripts/daily-report.py 采集目录/live.txt` 查看逐次采样，或用 `python3.14 -B hes/scripts/desktop-watchdog.py 采集目录 --power` 只看电源记录。原有驱动每轮结束写入一条 `MARK DAILY POWER`，内容为开机毫秒数、标志、剩余百分比、剩余 mAh、电池 mV、电池电流原始值、USB 微伏和微安。仅同一轮 USB 前后均在线、数值有效时换算输入瓦数。断线清空读数。电池电流缺失使用 INT32_MIN，容量和 USB 缺失使用 -1，真实 0% 保留。电池电流单位和方向尚未在 macOS 确认。USB 输入包含给电池充电和转换损耗，不能当作整机功耗。

`.117` 的 qti_battery_charger.ko 属性表与 [Baldur 的读取编号](../UniXNU-baldur/package/BaldurUsbDp/BaldurBatteryProtocol.h#L225)一致。读取电池 0x30/9、USB 0x32/1 和 0x32/3，前后用 0x32/0 检查连接。未引入充电限流或旁路策略。原厂设备树的电池型号表为 BXCZGA_10000_4530，fg_ic_cnt=1，is_support_aux_fg=0。系统只报告一个电量计，不据此推断物理电芯数。菜单栏只发布可靠的主表或后备电量。dQNKRk 有基础注册 ACK，但主表仍固定 50%、2000/4000 mAh，备用表设计和满充均为 4000 mAh，不能据此显示 50%。

Android 的 battery 来自 adsp_battery，bk_battery 和 usb 来自高通 battery-charger。测试采用后两者的 sysfs 数值构造响应，不代表抓到了 GLINK 报文。采样时 USB_CDP，Type-C 为 sink，连接对端未声明 PD。电池电流与电量计单位在不同节点有差异，当前不发布未经确认的电池电流。

HesSoccp.cpp 只复用已有 SMEM FIFO，要求平台提供有效映射、独占 SOCCP GLINK 并串行轮询。不分配新共享区。也可将 hes_battery_attach 接到已有的 GLINK 所有者。容量和温度单位需在原始响应验证后显式指定。HesPower.cpp 仅发送 BATTMGR GET，完整且有效的采样才更新 IOPMPowerSource。字段编号沿用参考项目，还需荣耀固件实测。HESDataValid 为 false 时不能使用旧读数。

hes_ucsi_monitor_enable 仅供独占 UCSI 的平台在固件已初始化时选择使用。只查询连接状态和确认命令，无电压、电流、角色或充电策略控制。普通充电和 USB-PD 合同仍由原厂固件管理。未验证离开安卓后能否保持充电，未启用荣耀超级快充。当前 PD/PPS 仅有模拟测试。

## 触控

Android 设备链为 spi2.0 → thp.ko → aptouch_daemon → input_mt_wrapper。设备树 Goodix 节点与触控工程号 THESCI1500 对应，双芯片、SPI 模式 0、CS0、最高 10 MHz、IRQ GPIO158。通过模块的 Goodix 读取路径确定候选帧头为 0xF1、四字节高位在前的地址和三个占位字节。尚未在硬件发起事务。

本机 [HAL](../private/hes-android/stock-117/tree/vendor/lib64/libafehalTHESCI1500.so) 的 vendor_get_framedata_head 读取 0x1058c，g_frame_len 初值 4500。vendor_parse_ioctrl_frame 使用 16 字节头，偏移 3 和 5 的小端长度分别表示本帧和下帧，偏移 10 为块数。头部按字节累加，全帧按小端 16 位字累加。类型 10 和 11 的矩阵从块偏移 12 开始。8192 只是传输上限。原厂 thp.ko 的类型 6 存在固件变体，仍需核实实际地址、初次读取长度和下帧长度规则。

[解析和追踪](package/HesGoodix.cpp) 使用 THESCI1500_caplimit_default.csv 的 44 行 × 28 列。前八个矩阵建立静止基线，整数加权重心和近邻匹配输出最多十个触点，调用 hes_touch_frame。阈值、转置、方向、掌触过滤均为待测参数。Android MT Type A 回放单独保留。笔输入尚未接入。

### BNmGXE 首次接入

[板级入口](package/HesTouchBoard.cpp) 在首个表面传输标记后单独启动。通过 OSKext 加载 IOHIDFamily，完成元类初始化后注册独立触摸集合。NativeHidInput 使用与显示相同的容器标识，事件服务匹配后补充 displayUUID。内核集合中有 IOHIDFamily，未查到独立的 com.apple.iokit.IOHIDEventDriver。是否由系统事件服务完成接管需看 PAIRED 和实际输入。

- 本机 running.dts、gcc-canoe.ko 和 pinctrl-canoe.ko 对应 SE2 0xa88000、wrapper 0xac0000、GCC 投票偏移 0x52008、时钟源偏移 0x1828c。SPI 为模式 0、CS0、GPIO40 至 43 复用 1，DFS 选取不超过 10 MHz 的时钟。SPI 使用 FIFO，不启用 GPI DMA。
- DRV2 0x18920000，活动 TCS0。通过命令数据库查 L14B_E0 3200 mV 和 L4B_E0 1800 mV。仅在空闲时请求电压及使能。复位 GPIO13 高低各 1 ms，拉高后等待 200 ms。时序和电源顺序待硬件确认。
- GPIO158 下降沿，TLMM 汇总 INTID 240，注册 armcpu_spi_share。中断只确认状态及设置标志，独立线程读取和解码。注册失败回退到轮询。连续 16 次读帧或上报失败停用触控。独立库的 [IOKit 中断适配](package/HesGoodixIRQ.cpp) 供有独立 GPIO provider 的环境使用，未与上述汇总中断重复注册。
- 启动时先不要触碰屏幕。每种矩阵切换后以八帧估计基线，按最大噪声的三倍选取阈值，限制在 128 到 1500。若方向不对，依次在左上、右上、右下、左下角的安全空白区域各按住约半秒再松开，四次均需落在相邻两条边各 1/8 范围内。每次至少六帧。方向在最后抬手后应用，重启清除。校准期间触摸仍会传给系统，请避开菜单和图标。
- 日志按阶段查 MARK THP 后面的 FAMILY、HID、MAP、SE2、RAIL、IRQ 或 POLL、FRAME、CONTACT、PAIRED、CALIBRATED 和 BAD FRAME。FRAME 表示解码函数接受了帧，CONTACT 表示存在候选触点。两者都不能证明桌面已响应。日志不记录用户触点坐标。
- `bash hes/build.sh` 运行板级 FDT、模拟 SPI、方向、坐标与时钟测试。`python3 -B hes/package/build_goodix.py` 编译实际内核对象。`bash hes/build-quiet-desktop.sh` 默认接入触控，可用 `HES_GOODIX=0` 构建对照版。清理前运行 `python3 -B hes/scripts/test-goodix-image.py private/ufs-active.BNmGXE` 验证最终内核调用和 HID 依赖。已通过后清理中间目录。

[刷写记录](../private/boot-log.7dfQuT/flash.log) 显示 BNmGXE 仅写 boot_a，激活 A 后重试 7 次，重启一次。fastboot 附带的 super 读取不受支持，未写 super。[本次采集](../private/boot-log.7dfQuT/live.txt)。

测试程序 private/build/touch-test 支持 getevent 三列十六进制文本。仅在用户准备好测试画布后采集触屏节点，不采集其他输入。模拟测试覆盖十指、单指抬起、重复 ID、丢帧及传输错误。

依赖 sheng 632d260efe314b07a481d260367b4d4984a2c4b2、QcomDwc3 d4e96f322ed9cbf32845d08db6da24e09bb77ca8、QcomGeniSpi eac47baefe6a5d2368a70351e6ad1b6361bedbe2。硬件样本和厂商模块在 private 中，不纳入源码。

MT Type A 回放支持稀疏的非负 tracking ID，按相邻帧保留 HID 编号，最多同时十指。若两帧触点并集超过十个，部分离开编号可能立即复用，尚未验证满载换指的 HID 抬起报告。该映射仅适用于已解码事件。

## YLP daily2 本地参考

[源码清单](../private/ylp-daily2/SHA256SUMS) 与 [USB 接入进度](D243-stock-usb.md) 记录版本和差异。参考目录保留 Linux 原许可，未直接编入 XNU。

| 子系统 | daily2 参考 | HES 处理 |
|---|---|---|
| 电池 | drivers/power/supply/qcom_battmgr_ro.c | 只读协议 USB_GET 0x32，类型字段 7。已移植 0–8 以外的非负类型归为未知的处理。保持容量、温度单位显式配置，未启用充电控制 |
| 触控与键盘 | drivers/input/touchscreen/ylp-t174、keyboard/ylp-pogo | YLP 是 Ilitek，HES 是 Goodix。保留面板就绪、复位、重新挂接流程供参考，不加载异板固件 |
| 显示 | drivers/gpu/drm/msm/ylp_first.c、panel/panel-ylp-w00.c | 可参考逐页核验和显示交接，保留 HES 面板命令与时序 |
| 时钟与供电 | drivers/clk/qcom、interconnect/qcom、watchdog、thermal | 相同 SoC 的资源表供核对，不应用异板频点、电压和温控参数 |
| 音频、无线和传感器 | sound/soc、drivers/net/wireless、power/sequencing、iio/accel/ylp-qsh | 保留协议与初始化源码，未移植校准、功放、射频配置或固件 |

#### BNmGXE 实机结果

用户看到黑屏，随后重启，触控与方向校准均未完成。[事件](../private/boot-log.7dfQuT/events.txt)中 51.163 秒出现系统 USB，WindowServer、loginwindow 已启动。最后完整图形事件为 GMU vm n=3 asid=16 rc=0，最后一个分段事件只收到 MARK GMU issue f=4 ws=1 的开头。随后 EP0 连续读失败，261.150 秒断开，317.134 秒短暂返回 fastboot。未采到 panic、首帧传输、MARK THP 或 ACK，无法判断触控是否实际启动，亦无法归因到 GPU、触控或 UFS。采集结束，未再次刷写。

[下一次对照镜像 7zlZaa](../private/ufs-active.7zlZaa/release/) 具有相同的显示和 UFS 配置，未加入触控。若 USB 能维持到桌面，比较 GMU issue、GMU job、surface transfer 的顺序与时间。在图形已稳定的前提下再检查触控启动各阶段，不根据单次重启判定硬件故障。

#### BNmGXE 后续离线排查（移动硬盘）

原厂 Android 回读显示 HES-W00 位于 A 槽，pstore 为空。触控标识为 THESCI1500，协议 v2，主机处理，GPIO158 边沿中断。spi2.0 的两个供电节点分别报告 1.8 V 和 3.2 V。原厂运行状态不能证明 XNU 已成功供电或收到触点。

- 图形提交默认保留 GMU issue 和 job。诊断用的绘制命令回读、拆分和边界标记仅在启动参数 `hes-draw-trace=1` 时开启。上次最后一个不完整的 issue 事件无法确定故障点。
- 首次传输仍触发后台线程。THP WAIT 后等待 surface transfer 和 swap retired 两个历史事件都出现，再等 Finder 或 Dock 启动。两项显示事件齐全后约 15 秒仍没有桌面事件时也允许登录界面使用触控。这些事件可能来自不同帧，不能证明画面可见。没有换帧事件时不操作触控硬件。
- 后续按 THP HID BEGIN、SE2 BEGIN、POWER BEGIN、RESET、IRQ 或 POLL、FRAME、CONTACT 排查。若日志停在 WAIT，先检查显示提交和 USB 采集是否中断。
- 在移动硬盘上读取 XNU 编译记录时重定位旧路径，IOHIDFamily 和 IOStorageFamily 继续使用原链接指定的版本。XNU 配置下 Adreno 36 个对象、显示与触控存储联合归档通过（483 个槽位、214 个绑定）。独立 SDK 检查曾在 IOKit 宏编译失败。DPU 模拟 29 项、HWSCHED 4100 个任务及 Goodix 模拟通过。
- 移动盘上的登录凭据允许所有者执行位，仍拒绝组或其他用户权限位。exFAT 的 noowners 挂载不能保证实际用户隔离。登录校验和 RAM 镜像处理使用系统临时挂载点，镜像留在移动盘。登录、Dock 校验已通过，RAM 镜像步骤单独复测通过。后续整包及实机结果待验证。

#### uaNQab 移动盘构建结果

[镜像和预检](../private/ufs-active.uaNQab/release/)已生成，渲染版 SHA-256 为 `7411eb560caed01d3b4681042494a27cdd1e7a88945228dd5fe0b37d9551f85b`。已通过 E9、Goodix 最终内核检查。确认含 THP WAIT、HID BEGIN、POWER BEGIN 和 hes-draw-trace。待实机验证。

本次重定位了生成的 XNU 编译记录、依赖文件和链接清单。仅构建期间忽略 exFAT 的执行位差异与 AppleDouble 元数据，GenFds 枚举 FFS 文件时也跳过了 `._*`。临时工具改动已还原，后续从头构建仍需处理此类元数据。旧工作目录已经放回，清理本次临时文件并保留发布镜像、校验文件和日志。构建期间主机记录到多次移动硬盘 USB 复位，平板一度报告 A 槽剩余 6 次重试，随后 fastboot 无法读取序列号。刷写前需重新识别目标。

#### uaNQab 本机刷写记录

[fastboot 日志](../private/boot-log.qinIMN/flash.log)中第一次发送因 USB 错误失败。设备重新枚举后，第二次发送、写入 boot_a、激活 A 槽、一次重启均返回 OKAY，重启前 A 槽重试为 7。fastboot 自动尝试读取 super 失败，未写 super。

[启动日志](../private/boot-log.qinIMN/live.txt)以采集开始为零点。65.732 秒离开 fastboot，105.908 秒出现系统 USB，133.905 秒 USB 断开。断开前 Data 挂载成功，GMU f=1 至 3 完成，WindowServer 和 loginwindow 已执行。最后一次 BOOT CLOCK 没有记录首次成功提交、画面传输或换帧，尚未看到 THP 初始化标记。仅凭 USB 中断不能判定崩溃或重启。

用户反馈屏幕仍黑屏或显示进度条，未确认进入桌面。

#### uaNQab 重启补充

用户确认进度条走完，出现光标，然后黑屏并重启。主机时间 19:51:21 系统 USB 断开，19:56:03 再次枚举 1209/0001，19:56:29 再次断开。[后续记录](../private/boot-log.qinIMN/resume.jsonl)显示 19:57:16 回到 fastboot。只读查询 A 槽重试为 0，未标记成功。采集中间存在空档，无法判定重启次数或触发原因。没有取得 panic 栈，也没有证据表明第一次断线就是重启时刻。

自动登录版取消显示事件出现 15 秒后强行启动触控的路径。看到 THP DESKTOP WAIT SUBMIT 表示已观测 Finder 或 Dock 启动及两个显示事件，仍需观察一次新的成功提交才开始 HID 和硬件初始化。若桌面停滞，触控也会保持关闭。手动登录版保留原计时策略。此改动用于隔离触控时序，不保证解决重启。

### THESCI1500 与现有项目的对照

- [Iceland 4600ec2 的触控线程](../iceland/package/touch/IcelandTouchProbe.cpp#L154)按启动参数分阶段探测。NT36536 识别、固件下载都成功后，每隔 8 ms 主动读坐标，只有当前或上一帧有触点才发布。[配对流程](../iceland/package/touch/IcelandHidProbe.cpp)可对照内建屏属性。GPIO158 相同不能说明 SPI 引脚、复位或坐标协议相同。
- [Sheng be43539 的中断处理](../sheng/package/TouchProbe.cpp#L697)确认中断后唤醒线程，[工作线程](../sheng/package/TouchProbe.cpp#L950)在没有事件时休眠，并在注册等待后复查，防止漏唤醒。[NT36532E 算法](../sheng/drivers/ShengNovatekTouch/NvtTouchCore.h)采用 40×60，HES 的 44×28 来自原厂限值表。不能直接套用其阈值、方向、固件或帧头。
- [Linux Goodix Berlin](https://github.com/torvalds/linux/blob/master/drivers/input/touchscreen/goodix_berlin_core.c)从控制器信息中取得坐标数据地址，按多点槽位上报。HES 原厂由 thp.ko 和 aptouch_daemon 处理，不能据此假设 HES 已有相同坐标包。
- [HES 的发布入口](package/HesInput.cpp)直接使用 [Sheng 的 touch_should_publish](../sheng/package/TouchLid.h#L33)，有触点时发布，最后一个触点消失时发布一次，空闲时不更新序号或通知下游。通知失败保留待抬手状态。原来 [ShengHidInput d283092](../ShengHidInput/NativeHidInput.cpp#L877) 也会过滤无活动槽位的空通知，所以这次主要减少上游重复工作。不能据此推断解决了黑屏或重启。
- [发布测试](tests/touch_publish.py)调用实际 HES 发布函数和 Sheng 头文件，模拟 HID 接收端，覆盖空闲、多指、抬手、接收端断开后重试。手动执行 `python3.14 -B hes/tests/touch_publish.py`。Sheng 自带 touch_lid_host 323 项检查通过。

#### 原厂依据及尚待验证的差异

本机 [设备树](../private/live.dtb) 的 spi@a88000 下 honor_thp@0/goodix_thp 指定类型 6、双芯片、上限 8192、启动复位时长 1/1/200 ms。[原厂 thp.ko](../private/hes-android/stock-117/tree/vendor_dlkm/lib/modules/thp.ko) 的 touch_driver_chip_detect 在 0x1d328 至 0x1d350 将分支值 3 至 6 路由到 touch_driver_power_on_for_9966，随后调用 timing_work 和通信检查。此函数名不能单独确认芯片型号。0x218cc 和 0x21a8c 操作同一 GPIO 结构偏移 4，在两次电源调用前置低，之后置高。两次供电传参分别为通道 0 延时 7 和通道 1 延时 12。HES 当前在供电后才切换复位电平。仍应核对 GPIO 映射、通道含义、双芯片条件和引导器遗留状态，未改动这些硬件操作。

[匹配的 HAL](../private/hes-android/stock-117/tree/vendor/lib64/libafehalTHESCI1500.so) 的 vendor_get_framedata_head 在 0x20258 至 0x20270 读 0x1058c 的 32 字节，g_frame_len 初值 4500。读帧头的地址和长度不能证明正常 IRQ 每次整帧读取的地址和长度。未获取实机可用的连续帧前保留此项为待确认。现有 Finder/Dock 启动门槛只用于本机自动登录版的故障隔离，非上述项目的通用要求。

[3BTBwq 发布目录](../private/ufs-active.3BTBwq/release/)含 Sheng 空帧过滤、桌面后触控启动和[前台预读收缩](ufs/CANOE-MCQ.md#前台预读收缩实验)。E9 和 Goodix 最终镜像检查通过，核对过链接内核中的 hadContacts 和 THP DESKTOP WAIT SUBMIT。T95Pw8 未包含空帧过滤。两个版本均未刷写，已清理构建中间文件。

### xE4RoV 显示及手指输入

- 实机日志 private/boot-log.vfYJUE/live.txt 显示 DSI 帧增量 1、0，TE 两次变化，PROFILE 0 3 20003，START 3 0 0。实际使用 CPU 暂存复制。Jq76qJ 在计数只有一次前进且 TE 有效时，最多追加 4 次 16 ms 采样，必须有第二次有效前进才允许原有路由检查。未放宽地址、布局、共享上下文或锁存条件。31 个 DPU 场景覆盖 1、0、1 和只动一次后停滞。
- 日志已有 THP WAIT、HID BEGIN、SE2 BEGIN、POWER BEGIN、RESET、IRQ，结束前未采到 FRAME、CONTACT 或 PAIRED。不能断定已取得数据或完成 HID 配对。复核本地 libafehalTHESCI1500.so 的 vendor_get_framedata_head 后，新增 GPIO 状态补收和帧头探测。读取原厂同地址的 32 字节，按本项目现有帧头校验和、长度与变化情况决定是否补读。轮询策略属于本地实现，原厂整帧协议仍待实测。连续失败退避，保留错误时取消触点。模拟覆盖损坏、越界、重复帧头和 SPI 错误。
- 实测查看 MARK DPU RECHECK、START、FP16 或 RGBA16 及回退信息，另看 THP HEADER、FRAME、CONTACT、PAIRED。仍需观察画面、交互和内存增长。

### Jq76qJ 实机与 Iceland 对照

- 实机记录见 private/boot-log.rYkL6w/live.txt。DPU START 3 1 1，前四帧依次为 RGBA16、FP16、RGBA16、FP16。第 128 帧有采样，用户仍见闪烁及缺块。帧计数无法证明画面完整。参考 iceland/board.toml 和 sheng/board.toml 共用的 26C5035r QuartzCore 配置选择 BGRA。若仍用半浮点且八次翻页内两次退出直扫，本次启动停止半浮点直扫，使用有额外 CPU 成本的双缓冲转换。查看 DPU INPUT、STABLE 和实际画面确认效果。
- 已见 THP RESET、IRQ、READ OR DECODE FAIL 和 BAD FRAME，未采到 FRAME、CONTACT 或 PAIRED。Iceland 4600ec2 的 package/touch/IcelandHidProbe.cpp 使用 IOHIDResource 和组合 HID，evidence/full-6subsys-v15-boot.log 第 1615、1743 行可见 AppleUserHIDEventDriver 等待服务器并启动。HES 桌面后优先使用已发布的 IOHIDResource，缺失时回退。HES_ISOLATE_DEXT=hid 仅允许 com.apple.driverkit.AppleUserHIDDrivers 经过正常启动检查，1 可恢复全停用，0 使用系统默认。重启 HID 服务器可能再次触发 E2Wqkt 所见 AMFI 字典复制崩溃。DEXT SERVER 仅确认服务器返回，仍需 PAIRED 及实机交互。
- Iceland 的 NT36536、QUP4、视频模式面板不适用于 HES。按 private/live.dtb 的 qupv3_se2_spi_pins 使用 GPIO40 到 43、4 mA 和无上下拉，按本地 Linux pinctrl-kaanapali.c 和 pinctrl-msm.c 在支持时请求 AP 控制。传输错误时检查时钟投票。核对 THP PADS 和 FAIL，阶段 1 为初始化，2 为 SPI，3 为解码，4 为触点，5 为 HID 上报。仅在采到有效帧后才可判断触控上报效果。

7RMvIa 已通过离线预检及 Goodix 链接测试，boot_a SHA-256 为 bde07e02cd43247e0d0ddd65a4348a46bfcb5715979ffde944c36a348c7d072d。尚未刷入，Data 保持临时。

### 上游同步和 HES 首次提交修复

UniXNU c0748a3 → 733ec93，NativeMetal 子模块 24d1597，ShengHidInput 57ad33a，Sheng 358df51。Iceland 保持 4600ec2。已确认 XNU 应用 native-rodata-segment.patch，只有实际包含 __NATIVE_RODATA 段时才映射并保护该段。没有证据表明它直接解决 AMFI 异常。

- 插件仍从本地 NativeMetal 的 hes/metal-gen8 构建。将 f00ab65 和 24d1597 的命令缓冲修复移入本地 Objective-C++ 和 Rust 实现。并发提交会等待其他线程的活跃编码器，等待上限为 250 ms。渲染通道未关闭时，提交报错后保留原计划，允许结束通道再提交。没有套用 A740 的 UBWC 参数。模拟测试覆盖提前提交、结束通道和重新提交。实际闪烁是否消失待测。
- 新 HID 上游去掉了笔输入，提供独立触控集合。HES 保留组合设备默认值，显式分离时不在组合设备上重复发布触控。Goodix 的控制器配置仍使用 HES 板级数据。
- 启动时每批读命令后保留四个 50 ms 的 CPU 调频采样周期，减少短暂停读时的反复切换。到达桌面、温度异常或存储故障时清除保持计数。无法靠这项优化消除长时间的服务等待。
- 用 python3.14 -B hes/scripts/login-display-report.py < private/boot-log.rYkL6w/live.txt 回放。新日志中 WS FIRST METHOD 记录首次进入带锁分发路径，WS SUBMIT BEGIN 在提交取锁前，WS submit rc 在返回后。DEXT COPY BEGIN、OK、NULL 记录 IOUserServer 权限字典复制边界。日志丢失不能证明函数崩溃。保留系统签名及权限检查。

foiO6A 的 boot_a SHA-256 为 40b072abd11ca868e1bfd8fc3c010f6a0610d0abd0c76e74c24cb03015a2656f。插件 SHA-256 为 42a8c4d6751613bf0edcc2a5a665954887010bff9cccc8a6ec0da435ca9e5c74。旧插件保留在 private/gpu/previous-d3fc3f28。离线预检通过，尚未实机验证。

### THESCI1500 变长帧与 HID 驱动重挂

- 对照 stock-117 的 libafehalTHESCI1500.so，vendor_parse_ioctrl_frame 在 0x20528 取偏移 5 的下一帧大小，在 0x205e8 以偏移 3 的当前大小检查整帧，0x207d0 按块长度遍历。thp.ko 的 touch_driver_get_frame 在 0x1d6bc 到 0x1d6c8 将类型 6 转到使用调用者长度的分支。不能直接套用类型 2 或 5 的 2500 字节初值。保留本机 HAL 的 4500 字节初值和 8192 字节上限。
- 首次读取不足且帧头长度和校验均有效时，从原地址完整重读一次。不拼接帧。重读仍然不足、校验失败、SPI 报错时均取消触点。成功重读出现 THP RESIZED，完成八次矩阵基线采样出现 THP BASELINE。即使始终没有 RESIZED，正常固定长度的数据也能通过。该修复可复现于模拟环境，尚不能确定实机 BAD FRAME 属于同一原因。
- 参考 iceland/package/touch/IcelandHidProbe.cpp 的 publishDigitizer 和 digitizerPairGuard。仅沿本机 HID 子树更新事件服务及其直接 IOHIDInterface 父节点。分别复制 displayUUID 和 kUSBContainerID。组合设备沿用已有一秒定时检查，仅在属性不同或丢失时写入。PAIRED 表明属性发布完成，不能代表 WindowServer 已接收点击。
- hes/tests/goodix.cpp 模拟短帧转矩阵帧、帧头损坏、重读失败、连续两次变长及 8192 字节边界。python3.14 -B hes/tests/touch_pair.py 验证缺少标识、写入失败、连续 500 次检查、接口属性恢复与驱动替换。实测请对照 THP FRAME、BASELINE、CONTACT、PAIRED，以及屏幕响应。

upo4xS 的 boot_a SHA-256 为 1e5af1e0b1f3178f778491fb790f75af163a22136521dfd2f3e8a43cbeb3fa20。内核标记、Goodix 链接和镜像预检通过。尚未刷入。

### upo4xS 实机与合成目标纹理异常

仅刷 boot_a，A 槽重试 6 → 7，重启一次。采集 private/boot-log.wKXhyr。主机 41.65 s 识别系统 USB，约 64 s 收到 WindowServer、loginwindow 累计标志，92.72 s 收到 WS FIRST METHOD，226.03 s 同一批收到 WS SUBMIT BEGIN、GMU job f=4 ret=1 rc=0、WS submit rc=0 和首个 ABORT。队列及 USB 取样会延迟消息。未采到首次表面传输、桌面或触控启动。8 次 WindowServer 中止，前 7 份完整回溯一致，最后一份截断。未采到 AMFI panic，尚未验证 HID 扩展启动。

使用配套 SystemOS 的 ___pthread_kill + 8 和 _abort + 148 交叉核对本次 slide 为 0x709c000。运行 python3.14 -B hes/scripts/hes-ws-symbols.py --slide 709c000 1875ed650 1876bd4ac 189922a48 189b6e1e8。SkyLight 的 WSCompositeDestinationCreateWithMetalTexture 返回地址 0x182886a48 前一条指令在 0x182886a44 调用 __assert_rtn，对应 CompositeDestinationMetal.mm 第 181 行 texture != nil。上层为 SLCADisplay::render_update。相邻的 device != nil 断言在另一地址。尚不能仅据此证明哪一层返回空纹理。

下一版默认停用 HES_CA_BGRA，保留系统原始格式协商。Iceland 的同一项配置未能在 HES 证明兼容。GPU 双队列等待后，若仍确认有写入该源表面的任务，额外等待结束仍未完成则释放读映射，保留上一帧，下一次垂直同步再处理队首。该项处理的是扫描输出前的写入竞争，不能修复上游空纹理。测试覆盖丢失完成信号、映射释放和下次重试。未改 AMFI 权限策略或触控供电。

bJ4bsi 的 boot_a SHA-256 为 003b10088c7636b16e14d7ea6bc05d6b34af1f09675cc98ad3546c47de83f5d3。已检查打包设备树无 BGRA 强制设置、生成的显示驱动在读源表面前处理延迟和最终内核 Goodix 链接。未刷写。

### Iceland ed9dc17 与 UniXNU 484b8a6 同步

已同步参考仓库和主仓库指定的子模块。NativeMetal 的 main 与驱动子模块均为 7b8620c，保留本地 hes/metal-gen8 工作树。bJ4bsi 为同步前的产物。

临时目录中使用新提交号试跑 HES GPU 源码准备，在 hes/gpu/prepare.py 的 GPU 带宽投票替换处失败。IcelandGpuPower.cpp 已改用 bool ok = exchange(...)，旧版直接 return exchange(...) 的定位条件失效。需适配投票结果及启动调频状态，再更新构建版本锁定。未更改现有锁定值，也未引入一加的面板参数。

### HES-W00 对照官网适配流程，macOS 27.3（26C5035r）

核对依据包括上次实机 upo4xS 的构建记录和本地 OS.dmg 中 SystemVersion.plist。此次未读取平板分区。官网的[适配步骤](https://unixnu.com/porting/steps)、[分阶段启动](https://unixnu.com/porting/bring-up)和[迁移说明](https://unixnu.com/porting/migration)分别用于核对输入、里程碑和共享组件。HES 仍有板级源码生成步骤，不能视为已完成官方设备仓库迁移。

- 第 1 至 6 阶段已在之前实机上走到根卷挂载。第 7 阶段曾显示 Finder 菜单，但 upo4xS 出现 WindowServer 反复退出。不可用进程启动或第一笔 GPU 提交代替桌面稳定性验收。
- 按[图形接口](https://unixnu.com/porting/gpu)和[帧诊断](https://unixnu.com/porting/gpu-diagnostics)区分编译等待、提交、完成与显示。官网 A740 路径和 HES 的 A840、4 KiB CPU/GPU 页配置有差异。同步 Iceland ed9dc17 和 UniXNU 484b8a6 后，保留 HES 带宽表，成功投票后才更新带宽记录。渲染模式继续由 HWSCHED 独占 HFI。依照[显示接口](https://unixnu.com/porting/display)使用 GopFramebuffer 内屏代码，移除 Iceland 外接 DP 第二屏和专用背光回调。保留 HES 像素格式自动选择与写入未完成时延后一帧的处理。继续使用内核原有优化级别，避免 Iceland 新增的 -Oz 合并 UFS 审计符号。
- NativeMetal 的 hes/metal-gen8 工作树移植了 a21c97d 的并行编译、同键合并和结果深复制，以及 f99ddcd 中仅对 IOSurface 探测非缓存导入的改动。保留 A840 芯片选择。未替换 AMFI 校验逻辑。
- [输入](https://unixnu.com/porting/input)沿用荣耀 Goodix THESCI1500，更新 Iceland 的 IOHIDDevice 虚表生成适配。未照搬 Novatek 的报文、降噪阈值、供电时序和 MTP。自动登录时检查 THP WAIT、DESKTOP WAIT SUBMIT 和 HID BEGIN，再查 IRQ、FRAME、CONTACT、PAIRED 与抬手。若未进入 HID BEGIN，先查桌面事件和 GPU 提交条件。模拟帧、抬手、重试、HID 配对通过不能证明实机有触点。
- [存储](https://unixnu.com/porting/ufs)保留现有 MCQ 与独立 SMMU 路径。Iceland 本次 UFS 差异为内部虚拟盘协议属性，已给 HesWindow 添加相同属性。没有新的 UFS 吞吐数据。沿用上版内核扩展根清单，暂不加入 SMB 客户端及其两个新增依赖。临时 Data 新种子 data-hes-quiet.dbr 仅在来宾启动卷关闭 Spotlight 索引，保留上游 .unixnu-spotlight-enable 选择开关，旧种子不变。

#### A840 着色器预编译

只读挂载本地系统镜像，用 NativeMetal 预编译工具的 --chip 0x44050a31 和 --fs-desc-set-1 生成缓存。HES_A840_ONLY=1 使上游构建器按目标芯片隔离缓存键。SkyLight 33/33、QuartzCore 218/240 个入口编译成功。带合成函数常量的 17 个成功项没有直接入库。QuartzCore 失败包括 13 个 imageblock 布局或阶段、7 个 simd_shuffle_and_fill_down.v4f16 和 2 个缺少索引 69 函数常量。尚无证据将某个失败项直接对应到 SkyLight 空纹理断言。

全量 234 条时压缩后载荷 40,301,744 字节，超过固件 38 MiB 上限 455,856 字节。用 hes/scripts/compact-air-seed.py 按两个归档的键筛选，保留全部 23 条 SkyLight 和 105 条较小的 QuartzCore 缓存。全量及精简版由 hes/tests/air_seed.cpp 在主机用 8 个线程逐项校验读取和克隆。临时 Data 不保留跨重启的新增条目。需实机比较缓存命中、WindowServer 首次提交、首帧、退出次数和触控事件。

重建插件可在工程根目录执行以下命令，输出目录须为新的暂存位置。仅配套当前编译器版本和上述两个系统框架使用，编译器或 OS 更新后需重新生成缓存。

```bash
HES_A840_ONLY=1 python3.14 -B upstream/scripts/build-native-metal-plugin.py \
  --source "$PWD/NativeMetal" --target macos27 --pagesize 4096 \
  --air-cache-tar "$PWD/private/gpu/seed-26C5035r-44050a31/compact.tar.gz" \
  --out "$PWD/private/rebuild-a840/NativeAdrenoMetal.bundle"
```

#### SUw4GL 打包与实机证据边界

精简后原压缩策略仍超出 87,528 字节。hes_lzma.py 对大块尝试不同 LZMA 位置参数并取较短结果，头格式、4 MiB 分块、加载地址及刷写长度不变。重用同一次构建的内核和 payload 重压后得到 39,831,224 字节，余量 14,664 字节。hes/tests/packed_sdk.c 使用荣耀固件的 LzmaDec.c 和 64 KiB 临时空间从最终 boot_a 解出 48 块，与 192 MiB payload 逐字节相同。prelink 与组件审计使用相同的 hes_prelink.py，已核对根集合与 733ec93 一致，依赖闭包没有缺项。通过 24 项 Rust 后端测试、33 个 DPU 模拟场景、Goodix 最终链接、128 条 A840 缓存读回及镜像预检。SHA-256 为 23a050b690f62199a44e0edf4b23cd8c1b1f24af9e756787fd0499184fdaa6f0。未刷写。

[上次实机日志](../private/boot-log.wKXhyr/live.txt)中 MARK WS FIRST METHOD 到 MARK WS SUBMIT BEGIN 之间取两端均在区间内的 22 个 UFS TIME 增量窗口（tick 29551 到 61539，排除跨界窗口）。主机观测 123.779 秒，累计服务 5.757 秒，lock_ms 保持 4488。不能把差值全部计作编译时间。更早的 IOMedia 匹配等待为 7556 ms。设备侧显示计时 ws_ok_ms=191969，surface_ms、retired_ms 仍为 NA。CLIENT DMA 最后一条 75258 次均 unsupported，direct_pages 为 0。独立 SMMU 和普通页直达需要分别验收。

[vfYJUE 记录](ufs/CANOE-MCQ.md)对应的照片有 4 KiB 变长分配区耗尽。wKXhyr 无 MARK Z4K 样本，不能确认泄漏来源，亦不能把 WindowServer 的退出与耗尽归为同因。新内核仍包含 Z4K，后续若复现要核对同一分配区的增长与释放。

#### SUw4GL 实机，2026-12-22

本次[刷写记录](../private/boot-log.m1jVjD/flash.log)仅写 boot_a，激活 A，重试 6 → 7，重启一次。fastboot 自动 fetch super 不受支持，boot_a 发送和写入均成功。[启动事件](../private/boot-log.m1jVjD/live.txt)显示重启后约 41 秒系统 USB 上线，约 119 秒开始收到 AMFI 崩溃片段，约 129 秒 USB 断开。用户反馈黑屏、进度条或已重启，未确认可交互桌面。采集在断开后手动停止。

设备侧 BOOT CLOCK 首次 WS 成功 18269 ms，首传与退休 37077 ms。上一版 upo4xS 首次 WS 成功为 191969 ms。两版配置和日志采样均有差异，不能单独归因于预编译。此次明确 panic 为 AMFI: failed to create OSDictionary copy: 14，OSEntitlements.cpp:863。未采到 THP 启动。Z4K 分配区 459 三次采样 n 为 18280、40400、63953，触发请求均为 site.struct upl.struct upl_page_info。区内总量并不等于某种类型的未释放数量。需排查 UPL 创建、完成与释放是否配对，未证明其导致 AMFI 异常。崩溃包与排队的事件交错，不能据接收顺序推断因果。

### XfOCqJ 修正 4 KiB 页内核的栈对齐

SUw4GL 实机错误为 OSEntitlements.cpp 第 863 行，复制字典失败，返回 14。第一次排查仅搜索 AMFI 或权限字典关键字，漏掉了 Sheng 在栈分配代码里的修正。对照 [XnuPrelink 的 26C5035r 记录](https://github.com/UniXNU/XnuPrelink/blob/c9082c97af3e5445dbce5e1739d24dfa225c0042/fixtures/fileset-26C5035r-symbols.json#L6-L11) 和 [Sheng 的栈补丁](https://github.com/UniXNU/UniXNU-sheng/blob/2b4662bca3615c412d73f565cc78d0d57639986e/patches/xnu-12377/zzzz-sheng-ipados27-bringup.patch#L1532-L1569)，HES 已有前者的绑定，旧内核仍固定使用 14，缺少后者对分配范围的处理。

- [补丁](patches/xnu/hes-stack-alignment.patch)根据实际页大小决定对齐。4 KiB 页下默认可用栈 16 KiB，下方两页、上方一页合计 28 KiB，分配对齐为 32 KiB，栈对齐位数为 15。16 KiB 页分支沿用原策略。保留原有保护页、权限字典转换和签名验证。与 SUw4GL 一样只启动 HID 的 DriverKit 扩展。暂停全部扩展的试验构建未通过旧诊断字符串测试，未发布，未刷写。
- [栈测试](scripts/test-hes-stack.py)从最终镜像提取内核，在 Unicorn 中执行实际 stack_init，模拟启动参数读取，检查绑定与保护页偏移。在默认 4 KiB 配置下，按 16 字节步长遍历合法栈内位置并套用上游记录的低余量条件，SUw4GL 每种起始偏移有 8 个误判，新版为 0。这个计数是离线几何验证，不是崩溃次数。未执行完整 AMFI，也没有上次崩溃点的实机 SP。
- [USB 诊断](patches/xnu/hes-amfi-copy-context.patch)在发布 panic 消息之前附加当前进程和活动复制路径（PROC、VNODE 或 BLOB）。不记录权限内容。若没有关联到进行中的复制，显示 D58 NO ACTIVE COPY。已通过四种消息场景、17 段重组、D58 与 D59 回归。原有屏幕诊断保留。
- 公开头文件下载曾出现 TLS 断开。更新上游构建脚本，优先复用前一轮与所选版本 Git blob 完全相符的文件。5 个恢复测试通过。
- [镜像预检](../private/ufs-active.XfOCqJ/release/preflight.txt)已验证 A840 的 128 条缓存、HID 策略和组件依赖。另通过 Goodix 链接、固件解码器逐字节还原 48 块与 SHA-256 验证。boot_a 的 SHA-256 为 d3c89630bbb1be7ad6fdd89559bc5893b0e0df40476aecfb395fa0eda1852162。未刷写，Data 保持临时。实测时观察是否越过上次约 119 秒的故障点，记录 AMFI、Z4K、THP 和桌面状态。UPL 相关分配增长需独立验证。

复查两个已打包内核可运行以下命令。

```bash
private/shim-test/bin/python -B hes/scripts/test-hes-stack.py --legacy private/ufs-active.SUw4GL/release/*Render-boot_a.img
private/shim-test/bin/python -B hes/scripts/test-hes-stack.py private/ufs-active.XfOCqJ/release/*Render-boot_a.img
```

### TOlIQn 临时 Data 的内存占用与回收

本轮只做离线构建和测试，未连接设备，未刷写。[镜像与预检](../private/ufs-active.TOlIQn/release/)的 boot_a SHA-256 为 `f4e97007cd124ffbb7bd0a929b2db3becac0e4f23d17d5e64c3a400c54ee6588`。保留 XfOCqJ 的栈对齐、AMFI 诊断、HID 驱动策略和 A840 缓存。Data 仍然随重启丢弃，UFS 持久写入及同步入口在最终内核中仍返回失败。

#### 为什么调整临时卷

- [Iceland 的挂载逻辑](../iceland/patches/xnu-12377/iceland-shutdown-fix.patch#L1530)和 HES 构建中的 XNU 都尝试把 /System/Volumes/VM 指向 Data 上的 /private/var/vm。Iceland 有持久存储后端，HES 当前把改动保存在内存。实刷过的 SUw4GL 采用 XNU 默认模式 4。如果目录映射成功并发生换出，交换文件会占用内核常驻内存。未采到上次实际换出量。
- [设备树生成](scripts/hes-d88-manifest.py)仅给使用只读存储探测的临时桌面配置写入 32 位 `kern.vm_compressor=2`，即 VM_PAGER_COMPRESSOR_NO_SWAP。保留内存压缩，不启动文件换出。重负载下仍可能耗尽物理内存，进程可能因内存压力而退出。持久配置沿用原策略。
- [原版 NativeRamBlock](../upstream/drivers/RamBlock/NativeRamBlock.cpp#L540)对首次写入的空页逐个调用 IOMallocZero(4096)，保留到设备销毁。XNU 的 KHEAP_DEFAULT 也可分配到变长类型区，原来的 MARK Z4K 又仅在带类型的请求上采样。旧样本无法说明 459 区的对象都来自 UPL，也无法确定其中有多少来自 Data。
- [HES 分配器](system/ram_pages.h)按 63 个 4 KiB 数据页组成一批，连同索引与对齐开销约 256 KiB，超过该内核 32 KiB 的分配区上限。导入和写入使用同一批次格式。[回收入口](system/ram_device.inc)在磁盘锁下处理临时卷的 UNMAP，只清除指定的 512 字节扇区。整页空闲或写后全零时，用最后一个有效页填补空位并更新索引，批次空了就释放。零页仍按零读取。整理可能产生一次 4 KiB 复制。没有将 UNMAP 转发给 UFS。
- 初次预链接超出可用空间，合并了三个相同的全零常量，减少 8192 字节只读内容。保持原有可执行段布局。中间版 9SvWVS 由 TOlIQn 取代，保留最终发布包。

#### 离线验证与下次实测

[回放测试](system/test-ram-pages.cpp)使用本次打包的 Data 种子，5071 个非零页装入 81 批，所有种子区间逐字节一致。ASan 和 UBSan 下通过两万次混合写入与释放、跨页短写、内存不足、越界请求、重复及部分回收。向空区连续写 4 MiB 全零只申请一次，结束后不占数据批次。模拟写入 63953 个不同的非零页需要 1016 次大块分配。该规模仅用于对比申请次数，不能换算成实机内存节省。正常数据页仍占用内存，另有批次元数据和 32 MiB 页索引。

[VM 测试](scripts/test-hes-vm.py)从发布镜像取出 ADT 和内核，模拟加载属性和普通启动环境，执行链接后的 vm_config_init。SUw4GL 为压缩开、交换开，TOlIQn 为压缩开、交换关。对本次内核的 [UPL 计数](patches/xnu/hes-upl-counts.patch)单独执行创建、销毁两段计数指令，各 3075 个用例通过，覆盖内部和外部请求。栈、Goodix 链接、固件 SDK 还原 48 块、SHA-256 与 30 个存储故障回放用例通过。以上未执行完整启动链。

```bash
private/shim-test/bin/python -B hes/scripts/test-hes-vm.py --legacy private/ufs-active.SUw4GL/release/*Render-boot_a.img
private/shim-test/bin/python -B hes/scripts/test-hes-vm.py private/ufs-active.TOlIQn/release/*Render-boot_a.img
```

下一次实测对比同一时段的 MARK RAM4K 与 MARK Z4K。RAM4K 首次在种子导入后记录，驻留页或回收计数每跨过新的 16384 页区间再记录。n 为临时卷当前有效页数，trim 为 UNMAP 释放页数，zero 为写后归零的页次数，含向空洞写零，vm 应为 2。两种事件的 upl 字段依次为 4 KiB 大小档内部 UPL 的累积创建和销毁次数，跨 CPU 采样会有短暂偏差。若 UPL 差值持续扩大，再跟踪释放调用方。若 UPL 差值平稳而 RAM4K 的 n 上升，核对临时文件写入和 APFS 是否实际下发 UNMAP。仍需核对能否越过上次约 119 秒的 AMFI 故障点、首帧和桌面时间及触控，不能据此认定内存泄漏或 AMFI 崩溃已解决。

### SQHv7p 启动等待、触控启动和显示同步

[发布包与校验值](../private/ufs-active.SQHv7p/release/SHA256SUMS)和[预检记录](../private/ufs-active.SQHv7p/release/preflight.txt)已生成，尚未刷写。沿用 TOlIQn 的内核栈对齐、AMFI 复制上下文、临时 Data 回收、只压缩不换出和 HID 驱动策略。保留签名及权限校验，UFS 没有新增写入路径。中间版 qZOZeU 的启动与触控改动已包含在内。已清理该中间版和最终版构建目录，保留 SQHv7p 发布包、构建日志与原厂 boot_a 备份。

#### 启动时间

- 近三次实机日志 rYkL6w、wKXhyr、m1jVjD 的 IOMedia 匹配等待分别为 7557、7556、7558 ms。[SUw4GL 实机记录](../private/boot-log.m1jVjD/live.txt)中的 BOOT CLOCK 从显示工作线程标记起算，首次 WS 成功提交为 18269 ms，首帧传输及退休均为 37077 ms，两者相隔 18808 ms。IOMedia 匹配与其他工作可能重叠，不能相加或折算为 UFS 吞吐。最后记录到 AMFI 复制权限字典失败，返回 14。
- [安静启动的轮询策略](display/boot_poll.h)保留交接区、控制器、DMA、路由和注册对象检查。对照 SUw4GL 和 SQHv7p 发布包中实际内核的 IOSleep 调用，资源就绪时四段等待从 2000、2000、750、1250 ms 改成 1、1、2、1 ms。节省的是固定等待预算，不能直接推算到桌面的时间。注册对象未就绪时仍可在每轮检查中重试最多 1250 ms。卷发现和根缓存检查从 1 ms 开始退避，轮询等待预算仍为 12 秒和 30 秒。
- [根卷发布](display/batch.inc)及[缓存等待](display/check118.inc)使用同一个设备时钟。MARK ROOT 的 begin_ms、published_ms、volumes_ms、gpu_ms 分别记录介质发布前、调用返回后、卷轮询结束和 GPU 探测前的累计毫秒。卷轮询结束也可能是超时，需结合挂载结果判断。

#### 触控与显示

- [触控启动条件](package/HesTouchBoard.h)要求已传输及退休画面、已记录 Finder 或 Dock、没有 panic。自动登录时在[成功提交处](display/HesBoardHooks.cpp)立即记录满足条件的事件，避免触控线程每 100 ms 检查一次时错过静止桌面最后一次提交。未收到合格事件时仍等待新提交。增加触控线程和 HID 预加载失败标记。没有改动面板供电或 SPI 时序。
- [GPU 等待](display/scanout_sync.h)及[画面提交](display/surface_probe.inc)在已有未完成任务且等待超时时保留首次双队列目标。能够定位到写入任务时只等对应队列，明确无关的任务可跳过。任务表锁忙、物理页标识不可用或跟踪不完整时回到已记录的队列目标。未完成时保留当前画面，释放本次映射，不提前退休请求。下一次垂直同步只轮询一次，断开显示和超时取消会清空目标。尚无 GPU 提交时保留 CPU 路径。
- [显示实现](display/dpu_presenter.py)把缩放和边缘填充放在未显示的缓冲区完成后再换帧。关闭图层时先填好启动缓冲区再切回。原生全屏直扫仍可用，CPU 回退也可使用双缓冲。DPU 不可用时仍可能直接写启动缓冲区。旧版 DPU FP16 日志代表 CPU 写入的 BGRA 槽位，无法单独证明源为 FP16。已修正[帧报告](scripts/frame-report.py)。
- [队列分类](patches/xnu/hes-od-event-priority.patch)把 OD DB 成功和文件不存在事件移到较低优先级，保留其他异常的优先级。按 m1jVjD 记录重放，40 条成功和 28 条未找到事件可以移出容量为 128 的关键事件队列，不能保证实机不丢记录。

#### 验证与实机观察

[显示回放](scripts/test-surface-probe.py)覆盖双队列目标、锁争用、跟踪不完整、重试、两种像素格式共 8 种缩放成功或回退场景。另通过 33 个 DPU 模拟场景、Goodix 链接、AMFI 消息 17 段重组与栈对齐、VM 配置和启动事件报告测试。固件解码器从最终镜像还原 48 个分块，与 192 MiB 载荷逐字节一致。镜像 SHA-256 为 12c351ce0ddc5f97df66dfc0f6152b619e90f6ff2751c2e603d14752b76fda94。

采集结束后 [record-boot.sh](scripts/record-boot.sh) 自动生成 timeline.txt。可用下列命令只读回放上次记录。

```bash
python3.14 -B hes/scripts/login-display-report.py < private/boot-log.m1jVjD/events.txt
```

下一次实测需确认能否越过约 119 秒处的 AMFI 崩溃，比较 MARK ROOT、BOOT CLOCK、RAM4K 与 Z4K，核对 THP HID BEGIN、IRQ 或 POLL、FRAME、CONTACT 及 PAIRED。结合实际点按和画面判断触控、闪烁及缺块。上次未采到触控启动标记，离线结果无法确定触控硬件已响应，也不能证明 AMFI 崩溃或内存增长已经消失。

## 2026-12-22 · HES-W00 桌面黑屏与重启

### rBGygY 实机记录

[刷写记录](../private/boot-log.algZzm/flash.log)显示只更新 boot_a，A 槽重试 6 → 7，主机发出一次重启。下表按 USB 枚举分开，时间从各次启动前的 USB 断开算起。用户看到黑色桌面和右上角图标，随后平板自行重启。[合并事件](../private/boot-log.algZzm/combined-events.txt)保留 USB 标识，可对照[启动时间线](../private/boot-log.algZzm/login-display-report.txt)与[画面报告](../private/boot-log.algZzm/frame-report.txt)。

| USB 枚举 | 主机收到的最后进展 | 结论 |
| --- | --- | --- |
| 4295029928 | 78.3 秒首次传输，117.2 秒有 Dock，后续控制传输超时，158.4 秒断开 | 超过 500 微秒的普通关中断计数最后为 0。未收到 panic 文本，首次重启原因未定 |
| 4295030020 | 85.3 秒首次传输，123.3 秒有 Finder 和 Dock，135.3 秒收到崩溃标志，146.3 秒断开 | 明确记录 Invalid kernel stack pointer (probable overflow) |
| 4295030100 | 51.3 秒记录到 WindowServer 和 loginwindow，约 68 秒断开 | 缺少崩溃信息。随后主机检测到 fastboot |

第二次启动中，普通关中断峰值 31521 个计数，24 MHz 下为 1313.375 微秒。用同版镜像核对，恢复中断的位置为 `waitq_wakeup64_nthreads_locked+0xc4`，随后系统继续运行。它是唤醒等待线程的公共路径，不能凭此定位到某个驱动。此次明确报错的内核栈指针落入线程栈下方一页。PC 对应 `el1_sp0_synchronous_vector_long+0xf0`。返回地址低位对应 `ccmode_ctr_init+0xcc`，只能说明保存现场所在位置，无法确定哪一层用掉了大部分栈。

### 3a8KqC 的栈修正

[构建补丁](patches/xnu/hes-native.patch)采用 XNU 的 `KERNEL_STACK_MULTIPLIER=2`。线程栈由 16 KiB 改为 32 KiB，每个已分配栈增加 16 KiB。4 KiB 页配置中，含保护页的分配对齐变为 64 KiB，AMFI 余量计算使用移位 16。中断和异常栈仍各为 16 KiB。只传 `kernel_stack_pages` 会改变分配长度，异常入口和越界判定仍按编译常量运行，因此构建拒绝混搭这两种配置。

[栈测试](scripts/test-hes-stack.py)提取最终镜像，执行真实的 stack_init 和异常入口比较指令。以 16 字节步长覆盖旧栈边界以下 4 KiB，验证新版容纳这些深度，同时拒绝新的下界及越界指针。AMFI 绑定、压缩内存、原厂解码器还原 48 块共 192 MiB、Goodix 链接、37 种 DPU 情形和 8 种缩放路径通过离线测试。离线回放未复现导致深调用的完整桌面工作负载。

### 黑色桌面与触控

- rBGygY 第二次启动第 32 次复制时，GPU 提交和硬件完成序号同为 134，复位与致命中断采样均为 0。转换前有非零 RGB 的像素只有 84 个，转换后也是 84 个，占 1440 × 2304 的约 0.0025%。非黑区域在源帧 (13,10) 至 (23,27)，无法从日志认定它就是用户看到的右上角图标。DPU 报告该次提交成功，耗时 15.144 ms。黑色已出现在送显前，仍需区分合成内容、源缓冲区更新和可见性问题。
- [显示驱动](display/HesDpu.cpp)对重复使用当前扫描内存的请求改用 BGRA 双缓冲，其他来源仍允许直扫。第一次和第二次启动都出现了 REUSE，后续仍因短期内再次切换格式触发 STABLE。该次处理未消除所有格式切换。DPU 的 FP16 日志标签实际表示 CPU 写入的 BGRA 槽，RGBA16 才表示 FP16 原页直扫。
- A840 着色器缓存按目标机 26C5035r 构建，使用 234 项（SkyLight 23、QuartzCore 211），打包为单个 957124 字节的 NMAIRPK1。8 条插件流共 5823216 字节。离线 8 线程逐项回读通过。程序执行成功和缓存命中都不能代替画面核对。
- Goodix 已记录供电、复位、IRQ 和 HID 配对，随后可见传输阶段错误 `THP FAIL phase=2 spi=-110`。配对和超时记录存在排队延迟。本次没有取得有效触摸帧或接触点，不能确认触屏可用。触控和 USB 中断属于不同路径，尚无证据将重启归因于触控。
- [UFS 实测、队列和中断分析](ufs/CANOE-MCQ.md)列出分次吞吐和已知限制。Data 保持临时，未新增对存储介质的写入。


### THESCI1500 原厂算法对照与输入诊断

在工作区根目录运行以下离线测试。它们只在 Unicorn 内加载已校验摘要的本地 ARM64 文件。

```sh
private/shim-test/bin/python -B hes/tests/goodix_stock.py
private/shim-test/bin/python -B hes/tests/stock_tsa.py
private/shim-test/bin/python -B hes/tests/stock_tsa.py --vendor
```

- 原厂 HAL 对 10、11 号块从偏移 12 读取互电容矩阵并转置，对 20、21 号块从偏移 14 读取 72 个自电容通道。每类使用最后一个有效块。在模拟帧中分别验证了结果结构的 0x18 和 0x20 指针。
- 两套 TSA 项目表都有 766 项，唯一匹配 THESCI1500 的索引为 765。通过 TSA_InitProject_UI 初始化后，尺寸为 28×44 和 1440×2304。原始样本是无符号 16 位，差分是有符号 16 位。初始空闲与触摸阈值为 100 和 600。当前 HES 使用的差分、阈值和降噪顺序不同，不能直接替换参数。
- TSA_ProcessingAFEFrame 的对照输入固定自电容值为 3000，在互电容背景 3000 上加入 3×3、下降 1500 的区域。两套库均稳定识别 1、2、3、6、7、10 个区域，起始帧和释放时机有差异。合成输入没有复现安卓守护进程的模式切换、环境噪声或实机握持。库接口返回 20，不据此推断硬件上限。
- 普通 HES 版本的 HID 有十个槽，Iceland 过滤器对同时出现的七个及以上触点触发全抬起。上述离线测试没有将 TSA 库接入设备，不能据此推断 macOS 手势支持。
- `bash hes/build-afe-audit.sh` 构建单独诊断版。该版本暂停向 HID 发送触点。每 300 个校验正确的帧记录一次当前块布局、累计配对数、区间极值和相对最初 32 帧均值的最大变化。布局位图只表示编号小于 32 的块。原始通道和坐标不写入日志。没有有效通道的区间会显示低值 ffff、高值 0。重启仍使用当前 boot 分区，需要另刷可交互版本才能恢复屏幕输入。

给 `stock_tsa.py` 增加 `--drag` 可单独复测短脉冲和拖动，兼容 `--vendor`。在测试固定顺序中，两套库均滤掉 1、2 帧的中心脉冲，3 帧脉冲产生一次报告，44 帧移动过程持续报告一个触点。ODM 在撤去信号的首帧归零，vendor 在第二帧归零。此结论仅适用于这组输入，不能视为通用防抖常数。

### THESCI1500 双通道交互版

- 8c7am3 实机诊断中，最后可读的累计样本为 7500 帧，配对 7500 帧，缺失和短自电容块均为 0。典型块位图 0x40100406，互电容类型 10 长度 2488 字节，自电容类型 20 长度 170 字节。块中只消费经原厂 HAL 验证的电极数据段。日志排队有延迟，不按接收时间推断用户手势。
- `bash hes/build-afe-pair.sh` 选择交互版。所有 Goodix 矩阵读数统一按无符号 16 位解释，在整型内计算有符号差。旧代码在 32767 处翻转，模拟相邻三个节点由 32760 变成 32820 时可产生误点。新增 [回归测试](tests/afe_pair.cpp) 覆盖边界、单独自电容、平坦自电容、丢包、六指变双指、拖动与抬手。
- `private/shim-test/bin/python -B hes/tests/stock_tsa.py --self-cap` 可对照 ODM，增加 `--vendor` 可对照另一份库。两套算法在该输入下均需要自电容数据，允许平坦自电容配合互电容按压，单有自电容变化不会生成触点。
- 交互版采用 HES 实现，不在内核执行 Android ELF。自电容按 20、21 两个编号独立更新基线，去除公共偏移后计算局部与广域变化。配对不完整的帧不产生新触点。局部变化可以佐证小面积互电容候选，广域干扰提高新触点的确认要求。三帧确认、五帧严格确认、幅度和面积门限均是待实测的 HES 参数。CAP 日志依次是累计配对、未配对、局部变化与大范围变化次数。

### 临时 Data 与逻辑写入的对照

vLHT4e 首次观测中，RAM4K 的 n 到达 688254 页（约 2.63 GiB），随后开机约 290 秒时外部回写队列达到 128/128，记录到 9 个不同 PID 以 ns=1 code=f 退出。约 390 秒 WindowServer 收到 SIGBUS，之后重新启动。两者的因果关系尚未确定。用户确认随后主动重启，关机超时单独排查。

hes-write-bands.patch 复用 XNU 原有的原子加法返回值。每个任务按内外存储和即时、延迟写入分别计数，跨过 64 MiB 边界只报告一次最新累计值。MARK WRITE 的 ms 与 VM4K 使用同一开机时钟，ext 是 XNU 对设备的分类，kind=i 为即时写入，kind=d 为延迟写入。只记录进程短名和计数，不记录文件路径或内容。计数包括重复覆盖，不扣除失效页，不含元数据记账。不能将其相加当作 Data 净增长或物理写入量。对照同一 USB 实例中的 RAM4K、VM4K、VPS 与进程退出事件，不能用主机收到消息的时间推算写入延迟。

### 临时卷的符号缓存对照

NrREwr 的第一次 USB 枚举 4295210423 到开机 399 秒仍有 VM 采样。系统设置的 exec 为 164047 ms，最近一次输入为 163547 ms，LAUNCH 为 163585 ms。没有可操作首窗的时间戳。开机约 265 秒起外部队列连续报满，VPS 请求至少 128 次，采集到 6 个不同 PID 因回写饥饿退出。另有 74 个不同 PID 收到 SIGBUS，其中 70 个为 ReportCrashServi。最后出现 kernelmanager_helper 退出引起的 panic。进程退出队列可能丢事件，SIGBUS 原因尚未确定。

本轮中 coresymbolicatio 延迟逻辑写入累计至少 2624 MiB。最高一次 RAM4K 采样也恰为约 2624 MiB，数值接近不代表所有驻留页都是该进程写入。另见 [Sheng 临时卷写入报告](../upstream/docs/devices/sheng-mataht.md#storage-findings)。系统镜像中的 com.apple.coresymbolicationd 为系统 LaunchDaemon，mediaanalysisd 为用户 LaunchAgent。本次只比较前者。

运行 `bash hes/build-symbol-io.sh` 选择临时卷对照版。它从原始 quiet 副本一次生成策略，回读验证为 28 项基线加 com.apple.coresymbolicationd。减少诊断符号缓存写入可能使崩溃报告缺少函数名。原策略通过 `bash hes/build-login-io.sh` 构建。两者均保留回写保护、应用调频和配对触控。

使用 `python3.14 -B hes/scripts/app-pressure.py private/boot-log.ctrwwx/live.txt` 按 USB 实例查看日志。对照相同启动时长和操作，确认新轮次仍能看到其他进程的 WRITE 采样，检查目标进程是否仍跨 64 MiB、RAM4K 采样峰值、VPS 请求、不同 PID 的退出及 panic。记录用户实际点按到窗口可操作的时间。缺少 WRITE 仅代表没有观测到跨档消息。

### 平板 Logo 顶部的启动标记

HES 入口页在固件执行前向 0xfc8b4000 起始的显存写入三个连续的 0x12000 字节区域。按 5760 字节行距计算，覆盖第 128 行起约 38.4 行。静默启动时，pack-d46.sh 将 HES_QUIET_BOOT 传给 hes-shim.S，省略三次绘制及其显存地址初始化。保留载荷复制、重叠检查、指令缓存维护和跳转。非静默诊断构建继续使用原有标记。test-shim-d88.py 在静默模式不映射显示区域，访问会触发模拟器异常。非静默模式仍验证旧标记。

### 8.4 英寸桌面中间档

`bash hes/build-medium-scale.sh` 启用 HES_MEDIUM_SCALE。在 HES 的 1440 × 2304 面板和 5760 字节行距上，为桌面提供 1200 × 1920 的渲染尺寸。保留系统 2 倍设置，目标工作区为 600 × 960 点，等效约 2.4 倍。对照版 `bash hes/build-exec-io.sh` 使用原生尺寸。两版保留静默引导以及应用启动加速。

只变换输出矩形的两条边，源矩形、源行距和分配范围按实际 IOSurface 校验。启动显存、DPU 提交和全黑换帧仍按物理尺寸。原有中心采样缩放器在 CPU 上工作，可能增加复制时间或使细线不均匀。HID 绝对坐标范围不变。需实机核对四角触控、菜单栏、Dock、窗口边缘和滚动流畅度。离线测试只能验证矩形映射与帧复制，不能证明 WindowServer 采用了请求的尺寸。

### 8.4 英寸超采样和 HD224 刷新率

`bash hes/build-area54.sh` 请求 1800 × 2880 渲染和 3 倍 UI，目标仍为 600 × 960 点。完整桌面由 CPU 进行 5:4 面积加权缩小，每方向以 4:1、3:2、2:3、1:4 的权重合并两个相邻像素。RGhA 经已有半精度颜色表转换后再滤波。裁剪或非标准画面走既有缩放路径。DPU 继续提交 1440 × 2304 的双缓冲，没有编程 QSEED。相比 1200 × 1920 的中间档，源像素数为 2.25 倍。图像质量、复制延迟和 GPU 帧率需分别验收。

`bash hes/build-120.sh` 在超采样配置上加 120 Hz 试验。原厂 HD224 ver_002 的 60 和 120 档使用相同的链路时钟、PHY 参数和 DSC 几何。构建读取 private/live.dtb 并校验两组 LP 切换命令和 DSI0 资源，生成的命令仅放在私有构建目录。参考本机 .117 msm_drm.ko 的 dsi_ctrl_hw_cmn_kickoff_fifo_command、reset_cmd_fifo 和 poll_dma_status。使用 DSI0 命令 FIFO，不改 PLL，不使用外部 DMA 缓冲。要求主机和显示管线通过状态检查。只在连续 5 个 TE 时间戳差值与 19.2 MHz 参考的 120 Hz 周期匹配时采用 120 Hz。无法确认时系统按 60 Hz 工作。命令已完成但无法识别刷新率时尝试恢复原厂 60 档，未完成的传输仍忙时不复位控制器。软件回退不能保证故障时物理屏幕已经恢复。

启动参数 vsync=60 保留为默认值。高刷版的显示属性和计时器读运行期检测结果。日志 MARK DPU 的数值为十六进制，HERTZ 3c 1 78 表示初测 60、命令完成、复测 120，RATE 78 0 0 表示合成系统选择 120 Hz。检查 TE_FAIL、TIMER、RATEBACK 和连续帧，不能把请求频率或同步频率直接当作应用帧率。离线检查使用 `bash hes/test-offline.sh --sources`，需本机面板设备树。

### HES 简体中文、HiDPI 和 HD224 刷新率试验

- `bash hes/build-hidpi-zh.sh` 构建 60 Hz 版。`bash hes/build-hidpi-120.sh` 额外启用面板切换。两者沿用相同的中文临时 Data 和 Goodix 配置。独立验证命令为 `bash hes/scripts/test-hidpi-120.sh`。
- 参考 [OPD2515 驱动](https://github.com/GuangYiDing/OPPO-Pad-Mini-macOS-Release/blob/c15a461978e069359381225f837eecbca5990d6c/board/opd2515/scripts/build-opd2515-drivers.py#L937-L974) 的单层全帧和 1:1 扫描限制，以及 [模式选择](https://github.com/GuangYiDing/OPPO-Pad-Mini-macOS-Release/blob/c15a461978e069359381225f837eecbca5990d6c/tools/tablet/opd-display-scale.m#L42-L103)。HES 仍使用原有 CPU 扫描输出路径。需要实测合成成本。
- 启动基础倍率为 2。登录后只在单内屏选择系统提供、方向和刷新率相同、长宽各为逻辑尺寸两倍的 HiDPI 模式。竖屏按 600 × 960、640 × 1024、720 × 1152 点排序。前两者合成后还需缩放，最后一档与面板像素直接对应。若不匹配则保留原模式，切换后复核失败则尝试恢复。临时账户的 ~/HES-Display.txt 记录模式或脚本错误，重启丢失。
- 高刷版只用本机 HD224 ver_002 的 15 个 120 Hz 短包及 13 个恢复短包。每个包单独提交并等待完成。显示时序、EDID 和软件同步定时器共用启动测量结果。启动参数 vsync=60 是保底值。
- 读日志时用同一 USB 实例的 MARK DPU。数字均为十六进制。DCSSEQ f f 0 表示 15 个包完成且状态为零。RATECHECK 3c 78 78 表示切换前 60 Hz、切换后两轮各 120 Hz。RATE 78 0 0 表示系统选择 120 Hz。若 RATEBACK 则依次看恢复命令是否完成、实测 Hz、首次已完成包数。只有 RATE 3c 不能证明面板成功恢复。传输卡忙时不复位主机。以上测量无法代替持续帧率测试。

用 `python3.14 -B hes/scripts/check-panel-rate.py private/boot-log.目录名/live.txt` 核对启动切频。同一 USB 实例中才合并初测、指令、两次复测、合成目标和 DPU 启动结果。同步回退、记录丢失或顺序不一致时不能据此确认 120 Hz。用 `python3.14 -B hes/scripts/test-panel-rate.py` 做离线回归测试。

## HD224 原厂 FIFO 对照

cLjUSy 的 15 条指令在主机侧全部完成，面板 TE 两轮均为 60 Hz。恢复序列开始时主机状态为 0x5，未发出恢复包。原厂 .117 的 msm_drm.ko 中，dsi_ctrl_hw_cmn_kickoff_fifo_command 在 0x18a628 和 0x18a634 合成 0x30006，写入 DSI0 偏移 0x15c。旧实现仅写 0x6。4TLHyq 还加入了主机空闲等待。[两次启动](../private/boot-log.nkP2xf/live.txt)各有两轮 TE 为 120 Hz，无法单独确定两个改动分别起了多少作用。

用 hes/build-tablet-ui.sh 构建。FIFOCFG 记录计划写值、主机状态及中断状态。序列开始遇忙时最多等待 20 ms，IDLEWAIT 记录初始状态、最终状态和等待毫秒数。仍忙则停止，不强制复位。用 hes/scripts/check-panel-rate.py 检查启动日志，只有两轮 TE 均为 120 Hz 才采用 120 Hz 合成目标。若切换失败，检查 DCSSEQ、RATEBACK 和恢复后的 TE。实际应用帧率另测。

## 电脑请求进入 Fastboot

2026-12-29 10:27，112E3Y [实机请求成功](../private/boot-log.xe7m2g89/usb-fastboot.log)，约 7.6 秒重新识别同机 Fastboot。日常采集不需要发送重启命令。

仅限通过 `bash hes/build-daily.sh --baldur-desktop --reuse-m6 --usb-fastboot` 生成的私人版本。配对材料和这个启动镜像均需保密。构建脚本首次生成 32 字节本机密钥，权限 0600。首次部署时在已识别的 Fastboot 设备上记录端口及序列号摘要。普通构建没有这条 USB 请求路径，外置 M6 不变。

保持平板接在配对时的 USB 口，停止同一端口的日志读取器。默认命令只验证配对。第二条会关闭应用、同步、卸载并重启，**丢弃临时 Data**。它不会刷写、切槽或从 Fastboot 再次重启。

```sh
python3.14 -B hes/scripts/usb-fastboot.py
python3.14 -B hes/scripts/usb-fastboot.py --reboot
```

[电脑端](scripts/usb-fastboot.py)先核对端口、接口和设备应答。[USB 控制端](usb/fastboot.h)用 8 秒内有效的随机数和分方向的 HMAC-SHA256 校验请求，断线、取消或乱序时丢弃本次状态。只有最后一个状态包成功，才会触发[单次关机线程](patches/xnu/hes-usb-fastboot.patch)。平板端没有通用命令通道。目的地准备失败会保留当前桌面。电脑不重发指令，以同一序列号和端口再次出现并通过 canoe、A 槽、非 fastbootd 三项检查为成功判据。若桌面内核已经停转，USB 线程可能无法响应。

## 桌面重启到 Fastboot

平板界面构建使用 [guest-fastboot.command](scripts/guest-fastboot.command)，保留系统程序坞和苹果菜单。双击桌面「重启到 Fastboot.command」，终端打开后默认取消，30 秒超时。首次可能需要允许终端控制 System Events。确认会丢弃临时 Data。该入口不刷写分区。

脚本以 hes 用户在临时主目录下创建权限为 0700 的空目录，随后由 System Events 请求重启。脚本没有管理员权限。重启请求报错时删除空目录。若应用在系统接受请求后阻止了退出，请等待 45 秒再执行普通重启，避免仍处在有效窗口内。超过 45 秒才进入内核重启流程，也可能退回普通重启。

[内核补丁](patches/xnu/hes-desktop-fastboot.patch) 仅在 hes-fbmenu=1 时接受这个目录，检查属主 501、类型、权限、创建时间和路径中的符号链接。该目录仅选择下次重启目标，同用户其他进程也能创建，重启仍由系统授权。关机、UPS 延迟、快速、无同步和 panic 请求不走此入口。4TLHyq 沿用早期 IMEM 标记，用户实测重启后仍进入系统。USB 在 533.136 秒离线，567.38 秒重新枚举为 macOS，未观察到 fastboot。该版本没有请求判定日志，无法确认是否到达 IMEM 写入。D49 也有同样的失败记录。

修正版沿用 [D143 与 D146](D60.md) 的 HES SPMI v8 路径。MARK FB PREP 的 status 为 0 表示通过，1 为映射或身份异常，2 为重复通道，3 为初始值异常或读取失败，4 为固件未确认支持复位，5 为未匹配有效桌面请求或不允许的重启标志。若关机期间 USB 已断开，可能采不到此行。

在同步和关机清理后，再次验证 APID 0x1d4 对应 PPID 0x71、写入归属和偏移 0x48 的零值。单次写入原始值 4，读回一致才主动请求 PSCI SYSTEM_RESET。失败时不重写、不清理不确定的硬件状态，回到原系统重启路径。若写入完成但无法确认，重启标记可能仍然生效。原有 panic 处理保持不变。

离线验证用 python3.14 -B hes/scripts/test-guest-fastboot.py 和 private/shim-test/bin/python -B hes/scripts/test-desktop-reset.py 加上最终 kernel.macho 路径。实测须确认主机识别相同序列号，fastboot getvar is-userspace 为 no。早期固件曾出现 fastboot reboot 后仍回 fastboot，需另测返回桌面。禁止将只读模拟结果当作完成实机验证。

## 手动缩放及点击响应

hes/build-tablet-ui.sh 保留原有显示模式、中文、默认程序坞、桌面 Fastboot 和 HD224 双测。手动版不安装 local.hes.screen-size.plist，不在登录时改分辨率。可在系统设置选择 720 × 1152 点。临时 Data 不跨重启保留设置。

HID 接受一次新按下后，记录首个随后编程且成功换帧的 DPU 提交，新的按下会覆盖未完成的样本。MARK TAP 中 submit_us 从成功上报算至提交前，latch_us 从提交前算至确认换帧。仅作时间相关性参考，不包括手指接触到通过过滤的时间，也不保证这帧含有目标应用的响应。无坐标或触点编号。用 hes/scripts/login-display-report.py 解析。

全屏半精度转换增加 32 KiB 表空间，将负数对应的区间预置为零。运行 python3.14 -B hes/scripts/test-tablet-rows.py 比对两种曲线的全部输入编码和边界检查。点击验证需同步核对输入、提交、换帧、前台应用首窗和温度限档。

## 2026-12-26 · HES-W00 高位内存与换帧等待

VsgqZt 运行一段时间后，用户观察到突然严重卡顿并自动重启。[同一 USB 会话的压力报告](../private/boot-log.6wyzuR/pressure-final.txt)中，约第 1,081 秒出现外部回写队列 128/128，最少只采到 893 个 4 KiB 空闲页，约 3.49 MiB。当时 memorystatus 可用页仍有 237,627，二者口径不同。随后看到 12 个不同 PID 因页面饥饿退出、三个 SIGBUS，涉及 WindowServer。最后发生 [kernelmanager_helper 退出引发的 panic](../private/boot-log.6wyzuR/events.txt#L12580)。这些记录确定了发生顺序，尚未定位 SIGBUS 的直接原因。临时 Data 稀疏盘在采样中最高占 2,560.2 MiB。coresymbolicatio 的延迟逻辑写入至少 1,920 MiB，不能当作等量新增常驻页。继续保留压缩和温控，交换关闭。

### 只使用本机可核对的高位内存

[hes_high_ram.py](scripts/hes_high_ram.py) 对照本机 HES-W00 的 live.dtb、reserved-memory、iomem、UEFI 源表和内核链接地址。XNU_RAM 范围为 [0x8c0000000, 0xbe5800000)，共 12,888 MiB。32 MiB 对齐块内起点偏移 0x1004000，按 2 MiB 向下取整，得到 0x324600000 字节，即 12,870 MiB，约 12.57 GiB。名义终点 0xbe5604000，上沿余 2,080,768 字节。保留 64 个排除项，window-auto=0，未启用额外地址段。若分配首段后移，还要扣掉尾部缺口。临时 Data 的 16 GiB 为稀疏逻辑容量。

[实际镜像回放](../private/ufs-active.ypqEYR/linked.txt)覆盖 6 GiB 对照、12,870 MiB 的名义和后移首段，核对了恒等映射及内核虚拟映射的全部 2 MiB 叶项。每次高位窗口使用 28/33 个普通页表页，另给启动显示留一页。已有显示项冲突及直接请求 16 GiB 的模拟均触发启动保护。[加载器测试](tests/high-ram.cpp)用真实生成的内存选择头文件，模拟头部不足、固件占用、地图乱序及超过 64 个空洞。它们均为离线测试。实机须读取 MARK RAMWIN 的 span、actual、managed 三项，单位是 4096 字节的页。不能把申请值当作应用可用值。普通构建仍保留 6 GiB 参数。

### 分开测量面板、接口和有效换帧

[VsgqZt 启动标记](../private/boot-log.6wyzuR/events.txt#L76)中 RATECHECK 3c 78 78 为初始 60 和两次 120 Hz 的 TE 样本。[INTF1 计数](../private/boot-log.6wyzuR/cadence.txt#L11)在约 495 秒内累计增加 29,762，估计 59.94–60.18 次/秒。这三个数据源不能互相代替。447 次按下到下一次确认的中位数 56.38 ms，可能包含无关动画。19 对 [ROWS 和 PRESENT](../private/perf-rows.ZywfIh/cadence-replay.txt)的转换中位数 5.323 ms，呈现耗时中位数 13.864 ms，逐帧相加再取中位数 18.086 ms，11 对超过 16.67 ms。样本集中于早期帧，且没有包括所有合成和渲染工作。

参考 [Iceland 提交与查询](https://github.com/UniXNU/UniXNU-iceland/blob/ed9dc17c91cfc994d755c8bc76c2de70aed3c20d/package/IcelandDpuDirect.cpp#L826-L839) 和 [Sheng 暂存与确认](https://github.com/UniXNU/UniXNU-sheng/blob/2840883f7901d4f23364deb09225954b1392f8d1/package/ShengDpu9Backend.cpp#L703-L715)。[Snapdragon-Hackintosh 的格式转换](https://github.com/sqlsec/Snapdragon-Hackintosh/blob/eaa3489d52e7bc3b552530f6d96547f0ab8f8c2a/tools/stage1-kc/native-display/X1EDpu10Bit.h#L104-L120)针对另一种输出格式。此板保留 HD224 单 DSI、原有色表与两块自有 BGRA 缓冲。未移植其他面板的时序、UBWC 或直扫。

- [HesFastRows.h](display/HesFastRows.h) 仅对正确对齐的原生 1440×2304 缓存槽，每组一次取 8 个 RGhA 像素，全同则仅查表一次。两条曲线和全部半精度位型通过宿主比对及成品 ARM64 回放。最终构建的 [Mac 合成图案各 25 次中位数](../private/ufs-active.ypqEYR/linked.txt)中，混合图案约减少 57% 转换时间，纹理图案约减少 24%。平板尚待实测。
- [HesFlipTimer.inc](display/HesFlipTimer.inc) 在显示工作循环中分开提交和确认。前两次成功换帧保持同步。只允许一个已验证、全尺寸的 CPU 缓冲请求等待。检查写入者、刷新缓存后，先读状态，待确认时以 1 ms 定时器归还工作循环。始终等 CTL0 清零后的 INTF1 下一次有效变化，并复查 SMMU 及两个分区的布局、格式和所有权。确认前两槽均不可重写，超时或异常复用原回滚路径。取消和停用时同步排空，检查原请求与代次，禁止二次完成。
- [HesDpuCadence.h](display/HesDpuCadence.h) 被动记录每次成功换帧，约每 4 秒输出一次 MARK DPU CAD。根据本机 .117 的 msm_drm.ko 和 [Qualcomm INTF 定义](https://android.googlesource.com/kernel/msm.git/+/5bf0584aba453baf52fc8ee1013d4b5717771290/drivers/gpu/drm/msm/sde/sde_hw_intf.c)交叉检查 +0xac、+0xa4 和 TE 低字。两次实际跳变之间任一采样间隔达到 6 ms 即丢弃该区间，避免把漏读算成 60 Hz。MARK DPU PRESENT 的 yield_us 记录第一次成功挂起定时器前的时间。到确认的余量中包含回调，不能直接当作延迟收益。没有发出新的面板切频命令。
- 构建入口是 [build-fast-present.sh](build-fast-present.sh)，继承高位内存、双段暂存与均衡调频。HES_FAST_PRESENT 关闭时保留同步路径。未刷入的中间版 km5OEU、gzihic 和 a8qByO 分别用作存储、内存、第一次显示实现的离线对照。

以下命令用于离线复验修正版 8NDuel。早期 ypqEYR 缺少两项虚拟内存限制，会在新的高内存测试中被拒绝。

```sh
b=private/ufs-active.8NDuel
py=private/shim-test/bin/python
python3.14 -B hes/scripts/test-hes-dpu.py
python3.14 -B hes/scripts/test-fast-rows.py "$b/d121-work/display/NativeLegacyDisplay.cpp" --benchmark
"$py" -B hes/scripts/test-high-ram.py "$b"
"$py" -B hes/scripts/test-fast-present-linked.py "$b/d121-work/kernel.macho"
"$py" -B hes/scripts/test-hes-vm.py "$b"/release/HES-E9-*-boot_a.img
python3.14 -B hes/scripts/test-panel-cadence.py
python3.14 -B hes/scripts/panel-cadence.py private/boot-log.6wyzuR
```

### 高位窗口的内核虚拟地址预算

[ypqEYR 刷写](../private/boot-log.19VVba/flash.log)成功后未进桌面。用户照片中 kmem_range_init 的指针区申请以 0x55555555 开头，vm_kern.c 第 3241 行。未读取足够可靠的低位数字。USB 离线约 102.6 秒又回到 fastboot。旧版只回放了早期两个地址映射循环，遗漏了 XNU 创建内核子映射时的容量限制。

本版 4 KiB、小地址布局的内核链接起点 0xfffffff007004000，内核虚拟地址上限的下一字节为 0xfffffffc00000000。减去物理内存映射 12,870 MiB 后，理论最大剩余约 35.33 GiB，尚未扣除内核映像、随机偏移和启动元数据。实际成品的九项静态与动态预留加上 kmem_io 共 37,279.18 MiB。仅压缩器就请求 17,992.12 MiB，其中包含冻结记账所需的地址预留。即使磁盘交换关闭，该配置也要先做这项计算。vm_kern.c 中 kmem_add_extra_claims 先用无符号整数扣除预留再三等分，产生异常申请。保留原有检查及地址随机化。

[8NDuel](../private/ufs-active.8NDuel/release/preflight.txt) 只在高位窗口加入两个现有的开发内核参数。[核对结果](../private/ufs-active.8NDuel/delta.txt)中，内核、信任缓存与 Data 字节一致，设备树仅每次构建使用的随机种子不同。vm_compression_limit=1048576 以 4 KiB 页计，限制压缩池上限 4 GiB。vm_max_num_swap_files=1 把冻结记账对应的地址预留限制为 1 GiB。内存压缩模式仍为 2，实际 vm_config_init 返回 swap_active=0。这些是容量上限，启动时不会一次性占用等量物理内存。

[成品回放](../private/ufs-active.8NDuel/linked.txt)使用成品参数和 ARM64 指令。模拟的固件入口返回打包命令行，内核自行解析启动参数。重放 zone_set_map_sizes、vm_compressor_set_size、BSD 各项分配和 kmem_add_extra_claims。修正后的固定预留为 24,407.63 MiB，257 种合成布局在额外消耗 0 到 4 GiB 的范围内均能放下三个动态区，最小一块约 2,555.45 MiB。另测了固件尾部缺口。回放不能复现实机所有随机偏移、驱动占用、后续内存压力或调度行为。实机须核对 RAMWIN、VM4K 和实际首窗。压缩上限更低，长时间混用要关注是否出现新一轮压缩饱和或回写阻塞。

```sh
b=private/ufs-active.8NDuel
private/shim-test/bin/python -B hes/scripts/test-high-ram.py "$b"
private/shim-test/bin/python -B hes/scripts/test-kmem-budget.py "$b"
private/shim-test/bin/python -B hes/scripts/test-hes-vm.py "$b"/release/HES-E9-*-boot_a.img
```

## HD224 接口刷新和触控失效

2026-12-26，HES-W00 的 8NDuel 启动时面板 TE 为 120 Hz，INTF1 的 +0xac 和 +0xa4 却约每秒增加 60。核对本机 .117 的 [自动刷新配置](../private/hd224-intf.BGDg4f/autorefresh-disasm.txt)和[帧计数读取](../private/hd224-intf.BGDg4f/frames-disasm.txt)后，在 [Dv9BLD](build-intf-120.sh) 单独试验 INTF1 的自动刷新周期。保留原有 DSI 初始化、UFS、内存和均衡调频。

[启动检查](display/HesAutoRefresh.h)要求 120 Hz、控制器和引导缓冲区归属不变、+0x2b4 精确为 0x80000002。先要求连续 12 个 TE 内两计数各增加 6±1，再写 0x80000001。连续两次各增加 12±1 才判成功。若验证失败，仅在仍持有资源且配置仍为此次写入值时恢复并复查。对其他配置和所有权变化停止写入。[26 组主机模拟](display/test-autorefresh.cpp)和[成品 18 组 ARM64 回放](scripts/test-intf-linked.py)包含计数回绕、错误计数、只读退出、归属变化及回退。

实机 AUTOCOUNT 依次为 6/6、12/12、12/12，AUTORESULT 为 2。桌面期间[双计数](../private/boot-log.pPsc7v/frame-comparison.txt)在 69 个有效窗口中为 119.96–120.07 次/秒，确认的缓冲区更换共 5,570 次。该组 CAD 没采到相邻两个 TE，不能从空直方图推断信号消失。15 对同序号早期提交的行转换中位约 3.46 毫秒，两版接近。提交到返回阶段从 17.072 降至 8.970 毫秒。场景和应用不同，不能换算为应用 FPS。[分段计数](../private/boot-log.pPsc7v/present-phases.txt)中 0–180 秒延后 1240/2311 次，后续三个区间占比 1.14%、2.69%、0.13%。原因可重叠，延后可以重试。

### Dv9BLD 在系统设置中失去响应

首次拖动反馈正常。设备约 890 秒后用户确认触摸无法打开苹果菜单，时钟仍有变化。USB 续采首个包与上一段顺序相接，但时钟有明显缺口。关键事件有积压，时间采用标记内的设备毫秒，避免和主机接收时间混算。

用 [touch-response.py](scripts/touch-response.py) 复查至少 10 秒未变的连续 F9 路径计数，仅读取区间内有完整 D7 采样、代次不变、采样线程前进的片段。下表时间窗按 USB 收包时间划分。三份原始记录的复算与原看门狗输出一致。

| 采集 | 合格区间 | 其中 HID 有入队且读指针变化 | 这些区间内的入队数 | 队列丢弃 |
| --- | ---: | ---: | ---: | ---: |
| [8NDuel](../private/boot-log.peYFUX/combined/touch-response.txt) | 23 | 0 | 0 | 0 |
| [Dv9BLD 初期](../private/boot-log.pPsc7v/touch-response.txt) | 7 | 0 | 0 | 0 |
| [Dv9BLD 失效后](../private/boot-log.GwkizH/touch-response.txt) | 7 | 6 | 1,769 | 0 |

入队数包含移动和抬起，无法换算为点击次数。分段统计排除了窗口之间的间隙，因此小于下文整段的 2,246 次。D7 为低频采样，队列在采样点为空不排除期间有积压。这组结果提供复测指标，还需确认当时用户确实在操作。

- [续采](../private/boot-log.GwkizH/desktop-timeline.txt)中 FB 有效 HID 活动报告 9029→11152、全抬起 293→416，合计增加 2246。D7 同代尝试 9317→11563，队列丢弃未增加，读取位置有变化。[F9 保持不变的一段](../private/boot-log.GwkizH/watchdog.txt)有 450 个队列事件通过，无法由此证明指针服务和应用收到点击。
- FE 成功换帧从 7177 到 7184，未新增同步丢失、软件计时或引导画面回退。FC 提交从 8536 到 8543，延后计数未变。[后四个稀疏区间](../private/boot-log.GwkizH/touch-response.txt)相隔 60021、59977、60020、59987 毫秒，期间两计数约 120 次/秒。静置也会如此，须与实际操作及队列一起看。此报告保留原始时钟，拒绝跨 USB 丢包、关键事件跳号和计数重置计算，未放宽常规 CAD 的 30 秒上限。
- [内存](../private/boot-log.GwkizH/pressure.txt)采样最低空闲约 205 MiB，目标 62.5 MiB。未见旧版的低页退出或 panic。续采时 WindowServer PID 109 的系统调用继续，既有 watchdog 计数不能当作本段新增。USB 断开时未发出主机重启指令。

### htmtOt 触点编号对照

[三卷回归](../private/ufs-active.htmtOt/stack.log)的四组完成数为 49,497、16,968、26,001、25,953，与 Dv9BLD 一致。[对比](../private/ufs-active.htmtOt/delta.txt)确认编译配置仅多 HES_HID_SLOT_IDS，root.img 和 trust.bin 摘要相同，bootshim.bin 相同。

[双指回放](tests/touch_delivery.py)把内部 0 和 1 同时按下，再抬起 1。该次报告槽位 0 是抬起，槽位 1 是仍按着的 0。下一次移动时，仍按着的 0 回到槽位 0，槽位 1 从有效变为全零。按本地 [IOHIDElementPrivate 的时间戳条件](../IOHIDFamily/IOHIDFamily/IOHIDElementPrivate.cpp)和按编号维护状态的简化模型，后面的零槽会覆盖前面的 0 号触点。[Dv9BLD 回放](../private/hid-slot.WAlvBT/transition-Dv9BLD.txt)显示意外抬起，[htmtOt 回放](../private/hid-slot.WAlvBT/transition-htmtOt.txt)仍按下。仅处理 Contact Count 以内槽位的对照模型两版均保持按下。该结果能解释一次状态误判，尚无证据表明它能引起持续数分钟的失效。

[报告生成器](package/build_goodix.py)保留 Goodix 与内部手指编号 0–9、升降沿、重试、坐标和触摸过滤。仅在第 3 号 62 字节报告提交前，将已填槽位的 Contact Identifier 加一，抬起也使用同一编号，未用槽保持全零。[本地 IOHIDEventDriver](../IOHIDFamily/IOHIDFamily/IOHIDEventDriver.cpp)遍历多个手指集合并按编号查找状态。因此真实触点与空槽同时为 0 值得排除。驱动实现和运行时处理方式仍需验证。模拟的 13,000 份报告中编号重复从 1,200 份降为 0，不能解释为实际丢失 1,200 次点击。

[HIDACT](package/HesHidActivity.h)由现有队列采样线程在首次就绪及触摸报告计数变化时记录，间隔至少三个轮询周期。八个十六进制数分别是设备毫秒、活动报告数、全抬起数、入队尝试数、确认换帧数、全局空闲毫秒、距上次移动光标的毫秒、是否匹配 IOHIDEventDriver 类型。两项时长用 ffffffff 表示未知。全局空闲为零也可能表示事件系统尚未打开。系统光标还会受外设影响。没有采集键值、坐标或窗口内容。保留 F9、D7、FB 和 FE 做独立对照。

```sh
python3.14 -B hes/scripts/test-touch-response.py
python3.14 -B hes/scripts/touch-response.py private/boot-log.GwkizH
python3.14 -B hes/scripts/desktop-watchdog.py private/boot-log.GwkizH
python3.14 -B hes/tests/touch_delivery.py private/ufs-active.htmtOt/d121-work/display/touch/NativeHidInput.cpp
private/shim-test/bin/python -B hes/scripts/test-hid-ids-linked.py private/ufs-active.htmtOt/d121-work/kernel.macho
```

## 源图像同步和换帧计时

2026-12-26 已拉取四个项目的远端 main。参考 [OPPO 屏幕外形](https://github.com/GuangYiDing/OPPO-Pad-Mini-macOS-Release/blob/55fb07490db20b89239cc6276666e7a757519d38/board/opd2515/board.toml#L122-L126)和[面板属性](https://github.com/GuangYiDing/OPPO-Pad-Mini-macOS-Release/blob/55fb07490db20b89239cc6276666e7a757519d38/board/opd2515/board.toml#L350-L360)，同为 26C5035r、子型号 1986。HES 仅设置 `partially-occluded-display=0`，并在启动配置里去掉 CoreUI 额外的第 9 部分。保留四角、原有 artwork 缩放和触控坐标。没有套用对方的 1680 × 2520 几何参数。离线检查完整系统镜像、只读挂载的子缓存、两条原指令和成品 ADT。用户在 FPEnhX 确认只剩实体孔且菜单正常。

换帧参考 [OPPO 的单次传输与 CTL 清零](https://github.com/GuangYiDing/OPPO-Pad-Mini-macOS-Release/blob/55fb07490db20b89239cc6276666e7a757519d38/board/opd2515/package/Opd2515DpuProbe.cpp#L1712-L1729)、[Iceland 的延时确认](https://github.com/zhangxucheng018/UniXNU-iceland/blob/ed9dc17c91cfc994d755c8bc76c2de70aed3c20d/package/dp/NativeLegacyDisplay.cpp#L1328-L1336)和 [Snapdragon-Hackintosh 的复制完成与垂直同步检查](https://github.com/sqlsec/Snapdragon-Hackintosh/blob/eaa3489d52e7bc3b552530f6d96547f0ab8f8c2a/tools/stage1-kc/native-display/X1EGopDisplay.cpp#L9014-L9052)。[UniXNU main](https://github.com/UniXNU/UniXNU/commit/ef97191f9624513d043f72de91f778d8e3f4f3d3) 的更新为文档。保留已修改的本机编译树，只从远端提交核对实现。

### FPEnhX 的换帧判据

- `HES_EDGE_PRESENT=1` 限本机已确认两轮 120 Hz 的双管线模式和私有 CPU 双缓冲。写入屏障后先看到两个待处理位，待其清零后两路帧计数各前进 1，TE 相差 156,800–163,200 个 19.2 MHz 时钟，且距离提交不足 16.67 ms，才执行原有的完成检查。任一条件不满足则等原有的下一次硬件边沿。
- 旧前台缓冲区仍须再跨过一次硬件边沿才允许覆盖。超时、地址归属变化、SMMU 故障或回滚都需要单独复查。不能用定时器唤醒次数推算新画面。测试覆盖 82 个显示模拟场景和 [18 + 10 个 ARM64 场景](../private/ufs-active.FPEnhX/linked.txt)。
- `MARK DPU CAD` 分开记录显示接口和成功换帧。`MARK DPU PIPE` 记录尝试、符合初始条件、双计数确认、下次取缓冲区时的等待次数与总时间、保护失败次数。`MARK DPU COST` 每组仅统计连续同尺寸、同格式、同路径的成功转换，间隔超过 500 ms 重置。字段按顺序为映射、全局 GPU 等待、源检查、缓存同步、取目标缓冲、转换、复核和异步编程。未成功提交的尝试、上游合成和提交间隔没有完整覆盖。按设备时间对照 [HIDACT](../private/boot-log.lQHPpt/touch-response.txt) 及 [DVFS](../private/boot-log.lQHPpt/thermal.txt)。各计时间隔不完全相同，不将平均数直接相减当作上游耗时。

### HES 全屏 FP16 缓存同步

两档拖动的源矩形均为 1440 × 2304，每行 11,520 字节。[分阶段实测](../TODO.md#fpenhx-实机)显示源缓存同步约 8.14–9.40 ms。XNU `osfmk/arm/caches.c` 的虚拟地址分支逐页取物理地址、调用 `FlushPoC_DcacheRegion`，必要时再调用平台回调。当前 ArmCpu 的主核、从核注册信息都零初始化且没有设置额外缓存回调。

[HesFrameSync.c](display/HesFrameSync.c) 只处理已通过生产者同步的只读连续虚拟映射，要求整屏、无分平面、1440 × 2304 FP16、大小 26,542,080 字节、4 KiB 页且按页对齐。若平台缓存回调存在或条件不符则继续执行 `flush_dcache64`。标准路径仍调用 XNU 自己的 `FlushPoC_DcacheRegion`，按 256 KiB 分段，最后一段 64 KiB。相同的 414,720 条 64 字节缓存线仍逐条执行一次 DC CIVAC，带 DSB SY 的区域从 6,480 缩减到 102。输出缓冲、GPU 完成检查、转换后复核、温控和触控不变。这个计数不能直接折算成帧率。

```sh
HES_REGION_SYNC=1 HES_EDGE_PRESENT=1 HES_NO_ISLAND=1 bash hes/build-no-notch.sh
python3.14 -B hes/scripts/test-hes-dpu.py
python3.14 -B hes/scripts/test-panel-cadence.py
python3.14 -B hes/scripts/panel-cadence.py private/boot-log.lQHPpt
```

用对应构建目录运行 `PYTHON=python3.14 bash hes/ufs/test-canoe-stack.sh 目录`。成品预检还会用 [ARM64 测试](scripts/test-frame-sync-linked.py) 核对实际指令的缓存线次序、边界、屏障次数和 9 种拒绝条件。USB 回放的 `sync=region` 表明本次确实命中分组处理，`sync=page` 为原路径。未经实机对照不认定性能改善。

### Sheng 的换帧与合成

2026-12-26 拉取 [Sheng 主线 82b9ecf](https://github.com/UniXNU/UniXNU-sheng/blob/82b9ecf61bb4509fd69581cc8e160cc4a2e81272/README.zh-CN.md#L16)。按 [发布说明](https://github.com/UniXNU/UniXNU-sheng/blob/82b9ecf61bb4509fd69581cc8e160cc4a2e81272/README.zh-CN.md#L39-L43) 分开核对 v1.0.0 和开发中的主线。发布版对应 UniXNU 24d4779、GopFramebuffer 53f49cd。主线的[依赖清单](https://github.com/UniXNU/UniXNU-sheng/blob/82b9ecf61bb4509fd69581cc8e160cc4a2e81272/configs/companion-pins.toml)指定 UniXNU 4a9aab7、NativeMetal 13fdbea，对应 GopFramebuffer c24022f。两套配置用的 Adreno740 均为 0bd6c5e。另查了 GopFramebuffer 94af491 和 Adreno740 f24b2ab，保留 HES 工作树原有依赖和 A840 改动。

| 检查项 | Sheng 的实现 | HES 的取舍 |
| --- | --- | --- |
| 提交时机 | [发布版](https://github.com/UniXNU/UniXNU-sheng/blob/57c106525f340cb869d4f6f98501bc7a1fcbc054/board.toml#L303-L321)与[主线](https://github.com/UniXNU/UniXNU-sheng/blob/82b9ecf61bb4509fd69581cc8e160cc4a2e81272/board.toml#L306-L326)都选 120 Hz、固定间隔和三缓冲。[NativeMetal 13fdbea](https://github.com/UniXNU/NativeMetal/blob/13fdbead63070f54d7f0a95dfbbac80874fc1c81/objc/NativeAdrenoMetalV2/NativeAdrenoMetalV2.mm#L2922-L2950)默认请求三缓冲 | HES 的 v7 插件需要显式参数。单独启用三缓冲请求和固定间隔。使用 HD224 测得的频率，保留失败回退。三缓冲能否被运行中的合成器采纳需另行观察 |
| 扫描输出 | [单层路径](https://github.com/UniXNU/GopFramebuffer/blob/c24022f03d812b2d7637825fe3e91896d6bba100/NativeLegacyDisplay.cpp#L3054-L3106)对满足条件的 BGRA 直接扫描，不能直出时可尝试交给 GPU 搬运。这条路还需要接收端。压缩布局需单独验证 | HES 目前收到全屏 FP16。以前直扫出现复用、闪烁和缺块，另一次强制 BGRA 时遇到空纹理断言，未建立单一因果。保留独立 BGRA 输出槽。只有交接函数，无法证明 GPU 实际接手了回退帧 |
| 复用保护 | [预处理下一帧](https://github.com/UniXNU/GopFramebuffer/blob/c24022f03d812b2d7637825fe3e91896d6bba100/NativeLegacyDisplay.cpp#L2044-L2078)会检查已显示、待确认的槽和写入完成状态。[Sheng DPU](https://github.com/UniXNU/UniXNU-sheng/blob/82b9ecf61bb4509fd69581cc8e160cc4a2e81272/package/ShengDpu9Backend.cpp#L654-L729)在提交和确认之间跟踪表面 | 先测确认前已有下一次提交的比例及相邻源内存复用。继续等待真实接口确认，保留生产者二次检查。仅靠引用计数或帧号无法证明安全复用 |
| GPU 缓存 | [Sheng 的 A740 一致性测试](https://github.com/UniXNU/UniXNU-sheng/blob/82b9ecf61bb4509fd69581cc8e160cc4a2e81272/package/GpuPowerProbe.cpp#L1602-L1612)在双向验证成功后启用对应路径 | A840 尚无同等验证。观察驱动累计维护量和时间。全局计数可能包含其他进程，不能据此删除显示侧同步 |
| 刷新与中断 | Sheng 使用 SM8550、双 DSI、DPU 9.0 和硬件 VBlank。[上游最近一次改动](https://github.com/UniXNU/GopFramebuffer/commit/94af491449d34c9bfea33aedc6fbd6008250aa8c)调整硬件 VBlank 时序 | HD224 用本机 INTF1 和 TE 确认，不照搬中断号或寄存器。上游给出的是输出模式，没有提供与本机同负载的持续桌面帧率 |

[打包参数](scripts/hes-d88-manifest.py)保留原始 60 Hz 兜底。主屏在生成时序、发布显示属性、启动定时器之前取 HD224 实测速率。固定间隔只对高于 60 Hz 的有效结果设置上下限。NativeMetal 的提前唤醒选项关闭，另一个 60 Hz 加载页限速明确跳过 WindowServer。旧版[黑屏对照](DESKTOP-15DGbk.md#sri8va-候选仅去掉-ca-节流参数--2026-12-23)同时改动三项，此次没有引入 `ca-free-wakeup`、`ci-mps` 或 BGRA 强制参数。

[FLOW](display/HesFrameFlow.h)仅比较同一路径的连续成功确认。每 4 秒汇总一次，前后相隔超过 500 ms、切换路径、请求取消、时钟倒退或回滚都重新起算。四段平均时间从上次确认到本次验证、再到成功尝试映射源图、编程完毕、最终确认。提前验证的第一段记为零。第二段包含失败重试。相邻内存标识只作提示。LOAD 读取同一窗口内的驱动全局计数，不能加到这四段上。统计不采集像素、指针或按键内容。

```sh
HES_FRAME_FLOW=1 HES_WS_TRIPLE=1 HES_FIXED_REFRESH=1 HES_REGION_SYNC=1 HES_EDGE_PRESENT=1 HES_NO_ISLAND=1 bash hes/build-no-notch.sh
python3.14 -B hes/scripts/test-frame-flow.py
python3.14 -B hes/scripts/test-panel-cadence.py
python3.14 -B hes/scripts/test-touch-response.py
```

可独立关闭 `HES_WS_TRIPLE` 或 `HES_FIXED_REFRESH` 作对照。对成品使用 `private/shim-test/bin/python -B hes/scripts/test-refresh-linked.py 构建目录/d121-work/kernel.macho`。复查以实际换帧、50 ms 以上长间隔、触控响应和温升为准。三缓冲可能增加队列延迟，固定间隔也可能增加功耗。

### Linux 的异步提交与 HES 的完成通知

2026-12-27 复核 [YLP Linux b628550](https://github.com/ydog0654/honor-ylp-linux/tree/b6285505c6e4542c720fe7c3f3e8f4fc02424c3e)。YLP 使用另一块双 DSI 面板，其 [165 Hz 带宽改动](https://github.com/ydog0654/honor-ylp-linux/blob/b6285505c6e4542c720fe7c3f3e8f4fc02424c3e/kernel/0079-ylp-165-peak.patch)针对欠载。不能据此推算 HES 的桌面帧率。

| 环节 | Linux 做法 | HES 上的对应实现 |
| --- | --- | --- |
| 提交 | [MSM 把任务交给调度器并返回 fence](https://github.com/torvalds/linux/blob/87b69755cfd30f028f8f8822a7f1ea88036f7d88/drivers/gpu/drm/msm/msm_gem_submit.c#L739-L759) | [Ring](gpu/hes_ring.py) 允许 WindowServer 在 GMU 收到门铃后拿到提交编号。此时完成页仍是旧值，驱动继续持有作业资源。 |
| 完成 | [MSM 的后台回收](https://github.com/torvalds/linux/blob/87b69755cfd30f028f8f8822a7f1ea88036f7d88/drivers/gpu/drm/msm/msm_gpu.c#L701-L736) | HES 没有接通可用的 GPU 完成中断。[等待者和后台回调](gpu/gmu_worker.inc)共用一次[原有固件检查](gpu/hwsched_render.h)。只有退役通知、读指针、EOP 都匹配且地址空间和故障检查通过，才[发布完成值](gpu/HesDeferred.h)。原有资源回收与缓存维护继续执行。 |
| 扫描 | [YLP 的非阻塞提交仍复查上一次切换](https://github.com/ydog0654/honor-ylp-linux/blob/b6285505c6e4542c720fe7c3f3e8f4fc02424c3e/kernel/0048-ylp-atomic-handoff.patch#L82-L118)，[MSM 命令模式由完成中断确认](https://github.com/torvalds/linux/blob/87b69755cfd30f028f8f8822a7f1ea88036f7d88/drivers/gpu/drm/msm/disp/dpu1/dpu_encoder_phys_cmd.c#L87-L112) | 沿用实际 DPU 换帧确认。只有[写入来源及完整页面集合](gpu/HesScanoutGuard.h)匹配、无缓存冲突、写入完成的原生 FP16 才能借给 DPU。旧画面仍显示时禁止重写。其余情况走私有 BGRA 回退。 |

HES 的 GMU 目前只有一个固件上下文和一份共享描述符区，允许一个未完成的作业。下一次提交遇到未完成作业会释放提交锁睡眠，完成时可立即唤醒。125 微秒为无人查询时的后台复查间隔，250 微秒是生产者睡眠的复查上限。没有添加逐帧固定延时。切换地址空间或关闭客户端之前必须收尾。若固件超时或报错，停止提交且不推进完成值。回调分配失败则使用原同步提交。

[q6DN4O 续采](../private/boot-log.C0vQTm/cadence.txt#L112)的连续拖动区间约每次显示确认有两次 WindowServer 提交。调用次数不能换算成阻塞时间。USB 解码中 ASYNC 与 FLOW、LOAD 按同一时间窗配对。issued 和 done 是区间内实际异步提交和已确认完成数，joins 为下次提交或排空时仍有待确认任务的次数。每帧微秒数中 issue_to_observed 包含固件执行和发现完成的间隔，WS_submit 包含取锁，WS_wait 包含其他线程上的等待。各时间可重叠。DIRECT 记录借用命中和回退原因。实机须核对完整画面、颜色和残影，不能仅凭寄存器确认。

```sh
HES_ASYNC_GMU=1 HES_UI_POWER=1 HES_GUARDED_SCANOUT=1 HES_FRAME_FLOW=1 HES_WS_TRIPLE=1 HES_FIXED_REFRESH=1 HES_REGION_SYNC=1 HES_EDGE_PRESENT=1 HES_NO_ISLAND=1 bash hes/build-no-notch.sh
python3.14 -B hes/scripts/test-gen8-ring.py
python3.14 -B hes/scripts/test-frame-flow.py
private/shim-test/bin/python -B hes/scripts/test-gmu-async-linked.py "$candidate/d121-work/kernel.macho"
private/shim-test/bin/python -B hes/scripts/test-scanout-linked.py "$candidate/d121-work/kernel.macho"
```

### YLP 的提交复查和格式回退

已核对项目根目录的 [honor-ylp-linux](../honor-ylp-linux) 与 origin/main 同为 b6285505。[YLP 面板实测](../honor-ylp-linux/docs/hardware.md#L339-L361)记录了 120 Hz 的 XR24 和切换后的 XR30。两者均为 4 字节像素，HES 的 WindowServer 提供 8 字节 RGhA。直接搬用 YLP 的行跨度会导致错行。YLP 的 [0048 补丁](../honor-ylp-linux/kernel/0048-ylp-atomic-handoff.patch#L82-L119)在持锁后重查上次提交，再交接新状态。[0044 补丁](../honor-ylp-linux/kernel/0044-ylp-frame-retire.patch)在编码器停止时将未完成帧作为错误收尾。

HES 对应改动有两处。[最终确认源页面](gpu/scanout_lease.inc)与 GPU 发布写入共用一把锁。锁内复查完成信息、恢复代次及全部 6,480 页。冲突写入者在等待页面释放前先解锁。[已受保护的直出](display/HesGuardedDpu.inc)回到私有 BGRA 后，把旧的 8 帧防抖窗口用作恢复条件。期间只数成功换帧，不增加逐帧睡眠。之后连续两次验证合格，再对下一张画面重新验证并切换。旧的不受保护路径、原地重写、错误回滚和页面隔离不放宽。这一恢复策略针对 HES 之前的闪烁记录，YLP 的补丁没有规定 8 帧。

日志 PRIVATE 表示已退回私有槽，REJOIN 仅在重新直出且硬件确认之后发出。按回退次数记录前四次及二的幂次。DIRECT 的总计用于核实两次取样之间实际直出的帧数。新增 [切换与写入冲突模拟](tests/scanout-display.inc)检查连续两轮恢复、重试不推进计数、证明中断及不可写页面。仅改显示或提交时跳过无关的完整 UFS 回归。

### HD224 合成唤醒和命令模式中断

此节仅用于追溯 aLbAJf。现行日用版已撤下三项实验，旧源码链接指向该次构建的归档。

- [Snapdragon-Hackintosh 的启动参数](../Snapdragon-Hackintosh/config/unixnu.toml#L31)包括三缓冲与提前唤醒。[测试记录](../Snapdragon-Hackintosh/docs/zh-CN/benchmarks.md#L119)中的 90.02 FPS 来自 90 Hz 拖窗。119.1 FPS 来自[外屏网页动画](../Snapdragon-Hackintosh/docs/zh-CN/benchmarks.md#L53)。两项均不能当成本机的拖窗实测。NativeMetal 已有异步提交，在结束更新前排空待提交的任务。[Linux 非阻塞提交](https://docs.kernel.org/gpu/drm-kms-helpers.html#drm-atomic-nonblocking-commit-helpers)同样保留硬件完成及缓冲区回收的顺序。
- [v9](../private/ufs-active.aLbAJf/d121-work/hes/scripts/hes_wake.py)只修改暂存副本。保留三缓冲请求、固定刷新间隔和 60 Hz 启动兜底。只有 TE 已测得 120 Hz 且两组接口计数切换验证通过，才由 [驱动](../private/ufs-active.aLbAJf/d121-work/hes/gpu/wake_observer.inc)向 WindowServer 发布 120。[提前唤醒](../private/ufs-active.aLbAJf/d121-work/hes/gpu/HesWake.h)限于同一显示对象的最近两帧，每次更新至多改一次，绝不推迟更早的请求。远期定时器和空闲桌面不变。WAKE 的 published、enabled、advanced 分别表示发布、插件读到且钩子已安装、实际返回更早时间。advanced 计数为下限，不能据此断言新画面已经显示。
- [Sheng](../sheng/porting.toml#L89)有硬件 VBlank，约 4.92 ms 的确认均值仍然存在。HD224 为命令模式，使用与 [Wuji 同芯片实现](https://github.com/K1ym/UniXNU-wuji/blob/b17db32611406d944dd7c7b52886fee4b0bd0cf7/scripts/wuji_dpu_direct_proto.h#L84-L96)一致的 INTF1 RD_PTR。已对照本机 [MDSS](../private/running.dts#L1157) 的 0x9800000、SPI 83 和 0x18f800。仅在路由空闲、接口已验证和有待换帧时开中断。只处理位 2，不重设面板行号，不清空其他中断源。中断仅唤醒原工作循环，原有 1 ms 定时器和硬件确认仍然有效。反复漏中断或连续异常时退回定时器。
- SPAN 只分析相邻提交间观测到一至两笔有序完成的窗口。三段为前帧确认到首笔任务发出、首笔任务发出到最后一次观察完成、最后一次观察完成到下一帧验证。中段含任务间隙，时间相关性不能证明缓冲区归属。poll_wall 是每帧各次检查调用的总墙钟时间，含抢占及成功路径的处理。last_check_bound 包含末次未完成检查到成功返回的时间，给出软件发现确认延迟的上界。二者都与 FLOW 重叠。

### aLbAJf 精简启动试验

`bash hes/build-daily.sh --external-adsp --reuse-xfk3xm` 仅用于本机私人版。压缩区及入口复制范围同步改为 48 MiB，完整 boot 镜像 51,388,416 字节。保留 Wi-Fi、蓝牙和私人配置。不要公开镜像。

`external/private/var/firmware/audio/` 单独保存原厂合并的 ADSP 与设备树，摘要见同级构建的 `external/SHA256SUMS`。当前没有从电脑自动传入的通道。服务仅在启动探测阶段检查来宾 Data 中的相同路径，缺少时跳过 DSP，扬声器和自动亮度不可用。手动亮度、电量与无线服务仍可独立启动。完整构建省略 `--external-adsp`。

### aLbAJf 外置 Data 初始镜像

在本机执行 `bash hes/build-daily.sh --external-seed --reuse-xfk3xm`。该选项与菜单、YkNyaZ 和单独外置 ADSP 的配置互斥。boot 中的 DBR 描述文件只记录初始镜像格式、位置、长度和 SHA-256。配套的 `external/hes-data.bin` 是按 4 KiB 补齐的稀疏 Data 初始镜像，内含联网凭据、外设固件、服务和用户配置，未经加密，不可公开。每次构建必须配套使用，不能混用旧版。运行时仍用内存 Data，重启丢弃修改。

候选区域从 unixnu 分区内偏移 20 GiB 开始，最长 128 MiB。按现有布局绝对起始 LBA 为 62753280，块长 4096。该范围与 SHNGROOT、持久化窗口和末尾保留区分离。部署前需核对实机 GPT、卷标识、占用状态和原始内容，未经授权不得写入。不要用整分区 flash 命令写这个文件。部署后需要逐字节回读验证匹配，再考虑对应 boot。

内核在原有介质核对完成后、Data 挂载前读取，使用单槽 READ(10)，每次最多 8 块。导入前核对摘要和尾部填充。缺失或损坏会阻止 Data 挂载，日志为 `MARK EXT seed unavailable`。成功校验显示 `MARK EXT seed verified`，随后继续原来的稀疏导入和内存盘初始化。测试覆盖命令读写范围、短读、描述文件、摘要和填充。[M6sKO1 实机已进桌面](../HANDOFF.md#m6sko1-外置-data-版已进入桌面)。`--reuse-m6` 会核对已部署包的固定摘要和 Wi-Fi 客户端签名，重新验证来宾文件及成品配对，外置内容有任何变化都会拒绝复用。
