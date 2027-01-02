# HES-W00 的 USB-C

## aj79f8 之后的主机唤醒和退出

aj79f8 首连 Mac 5 Gb/s。接鼠标能进入 OTG，无输入。拔出时主机阶段 7，外屏阶段 0，复位阶段 3，连接状态改变且前后角色均为 4。错误 `E60A0114` 对应芯片标识检查未通过。用户界面没有返回实际标识值，暂时无法区分短时空读、不同标识和永久故障。

- [WCD 开关](HesWcdSwitch.h)按原厂 .117 已选路径先设置上下拉并退出待机，再打开 D+/D− 和均衡器。待机切换时休眠 10 ms，之后复核。AUX 和 USB 各自保存修改。扩展坞回放在退出 AUX 后逐项核对 USB 通道仍然可用，最后撤销 USB 并对比初始状态。
- [主机电源](HesHostPower.h)参考 Baldur 和 Sheng。由 IOPM 管理根端口、设备、集线器、接口和 HID。仅在亮屏且该次主机连接仍有效时，抑制已连接并启用的根端口过早进入 U3。实际端口地址按物理基址和能力长度确认。退出时撤销，复位、端口禁用及其他寄存器访问按系统原值执行。[接口校验](../tests/usb-host-abi.py)核对 26C5035r 原写入方法、参数和底层写入调用。
- [复位等待](HesRoleCore.h)保留同一个 500 ms 期限。仅在已启动的主机复位步骤 3，芯片标识为全零或全一时按毫秒休眠，禁止越过标识验证读取后面的寄存器。其他标识、时钟请求错误或供电丢失时停止。回接必须实测 Mac 收到新一轮设备配置。

## URDGes 之后的角色切换

F5YoQz 直连显示器时依次收到 `803d5804`、`801b0804` 和引脚 C 的 HPD。第一条状态暂报线缆带 USB 外设，第二条已经撤销 USB 数据功能。旧版在两条通知之间申请了主机资源。URDGes 实测插显示线即报 `E60A0114`，其主机日志没有传回，现有证据无法判定是否也是这组通知。

- [TypeC](HesTypeC.h) 只对刚出现的 Cable+UFP 复用三轮 360 ms 状态查询。必须在窗口结束后再收到有效的 USB 数据角色才允许它启动主机。单独的 UFP、已经运行的扩展坞和外屏 HPD 无需等待。原厂固件继续控制供电和数据角色，拔线和状态过期会取消本轮判断。
- [RoleCore](HesRoleCore.h) 按 `.117 dwc3_otg_start_host` 的版号判断设置 GUCTL1 和 GUCTL3。只有 1.70a 且 USB 持有高速通道时才处理 D010。退回设备模式时恢复保存的字段。对照[原厂指令](../tests/usb-stock-role.py)覆盖五种版号、两种初值和两种插头方向。
- 与本地 BaldurUsb 和 QcomDwc3 一样，先同步终止苹果的主机服务。HES 额外核对中断、DMA 租约和本次 CB3 的归属，再连续核对两次主机状态、命令环、地址表和每个中断的事件环。满足复位后的空闲条件才省去重复的 HCRST。普通停机、残留队列或缺少退出凭证时仍走完整复位。
- 已发出的复位遇到短暂 PIPE 停钟指示时，工作线程在原有期限内最多休眠 20 个毫秒间隔。只有门控请求和其余供电条件不变才继续确认。失去主机角色、时钟请求、映射或总线所有权时停止访问，禁止回收仍被引用的页表。详见[控制器测试](../tests/usb-qmp.cpp)和[整条角色切换回放](../tests/usb-role.cpp)。
- 发生终止性故障时，平板「USB 文件传输」第三行保留第一次退出原因、主机阶段、外屏阶段、复位阶段与角色变化。独立的 `HESUSBStop` 只含八个数值，保留原有连接状态 ABI。主机启动失败与外屏路径退出都可能在清理时出现同一个 `E60A0114`。验证时应同时记录第三行。

实机验收分为独立的三步。USB 外设需要枚举并能实际操作，外接显示器需要持续出图，回接 Mac 后需要重新枚举并能读到新的控制端点应答。只有 HPD 或显示设置中出现屏幕均不能确认出图。

## 显示线仍接着时出现 E60A000C

YGn1MX 检测到外屏，但没有确认扫描时序，用户看到显示器无信号。该版本的启动和退出都走过同一个 xHCI 复位检查，照片不能区分失败发生在哪一步。

[角色切换](HesRoleCore.h)在主机角色生效后等待 CNR 和已有复位结束，两次检查停机、故障位、命令环、设备地址表和槽位。接管时由 AppleUSBXHCI 自行复位，退出时先让服务同步退场，再检查停机、复位和地址映射回收。发现既有队列或其他主机调度时保留首个错误，禁止尝试清 RUN 或重写复位。等待使用现有工作线程的毫秒睡眠。

[原版接口核对](../tests/usb-host-abi.py)校验构建所用 26C5035r 的摘要和虚表，检查启动复位、控制器的 IOMapper 来源、命令环、两种中断分发、数据描述符、物理页查询和请求池传参，并排除六种不兼容调用。[回放](../tests/usb-role.cpp)给首次额外复位注入不完成故障。旧版四组均在首次外屏处理前返回 E60A000C，新版进入外屏处理且退出时只发一次复位。真正退出超时则保留专用映射并隔离控制器。此结果没有验证外屏链路训练或真实 OTG 设备。

### pFsyM0 的主机退出记录 E60A0114

pFsyM0 实机报 `E60A0114`。`0x114` 是 [RoleCore](HesRoleCore.h) 的 `HostResetOwner`：进入主机退出复位的 `halt()` 时仍确认主机所有权，随后在等待 `USBCMD.HCRST` 或 `USBSTS.CNR` 时失去 `isHost()`，因此未执行后续映射回收和 `leave()`。旧版同路径统一落到 `fail(12)`（`E60A000C`），两次记录可能来自同一个检查；单凭该码不能区分电源、时钟、PIPE、QSCRATCH 选路或控制器身份中的哪一项先变化。

主机段没有可用的设备端日志回传，现有启动日志只覆盖设备会话。新版不改变退出顺序，只在主机模式的第一次失败时保留只读现场（`MARK DAILY USBCORE`：`failure`、`iso` 检查位图、`GCTL`、`select`、`branch`、`USBCMD`、`USBSTS`、`GCC10/11/27`、`ref`），并在主机退出与独占显示退出前补发 `DPTRACE`、`WCDPATH`、`DPHIST`。`hes/scripts/daily-report.py` 解析这些记录。尚未据此放宽任何判定。

### URDGes 外屏和 USB 回接复测

[本轮实机记录](../DRIVERS.md#urdges-实机记录--2027-01-02)确认 USB 首连 5 Gb/s。显示线插入时立即报 `E60A0114`，显示器始终无画面，换回 Mac 后未重新枚举。用户回报与 Mac 记录一致。固件、扩展坞和线材均未做独立替换对照。

[隔离路径](HesDualRole.h)先停设备会话，再将 `USBCORE` 放入内存队列。只有[设备控制端点](cb3_243.h)会从这条队列向 Mac 回传记录，控制器停止后本次会话已无法读取。下一次定位需要在平板本机保留主机启动结果、第一次退出循环的原因、最后一个显示阶段以及复位检查失败项，保持诊断在换线后可读。若检查已发现电源、时钟或所有权丢失，直接记录检查时的有效值，避免诊断再次读取已不可访问的控制器。不得在仍可能有 DMA 的情况下强制回收映射。

## YGn1MX 与 F5YoQz 的 USB 实测

- 2027-01-02 00:20（UTC+8）YGn1MX（本地记录） 已进桌面。开机前 Mac 的 USB 2 接口为 480 Mb/s。进入 Fastboot 后走高速分支，重启后平板 macOS 回报 `USBSPEED 5 4`，Mac 端也读到 5 Gb/s。10 Gb/s 未验证。
- F5YoQz（本地记录） 首连 5 Gb/s。切换到外屏并接回 Mac（本地记录）后能恢复通信，但一度回到 480 Mb/s。已按供电和数据角色分开重建队列。新版本还需要实际回接。
- F5YoQz 实传 3,113,459 字节的 H.264 样片，Mac 收到 HSB2 校验回执。旧接收窗口会生成没有扩展名的文件。新窗口支持自动识别首块或点选格式，用排他重命名避免覆盖同名文件。独立校验只证明这次 USB 文件传输成功。

### OTG 的内存范围

[HesHost](HesHost.cpp) 在 HES xHCI 服务启动前将[私有 IOMapper](HesHostMapper.inc)绑定到该控制器的 `iommu-parent` 并反查对象。它不注册成系统 mapper，也不接管 UFS。CB3 为 SID 0x40 保留至多 1 GiB 的独立总线地址，初始叶表为空。每个请求核对源描述符、命令、方向、对齐与地址位数，仅映射实际 4 KiB 物理页。两个请求之间留空页。XNU 的逻辑页可以是 4 或 16 KiB。

归还时核对同一描述符、命令、地址和长度，清表并等候本次地址或 ASID 3 的失效确认。停用时先排空回调，断开对角色线程的引用。回调超时、撤销失败或设备无法终止时禁止复用。重新连电脑后 `XHCI 13` 的后三列记录映射、撤销和拒绝次数，`XHCI 14` 表示绑定失败。见[并发回放](../tests/usb-host-mapper.cpp)和[完整角色回放](../tests/usb-role.cpp)。显示器检测和连接电脑没有验证 OTG 读写。

本目录同时保存历次 bring-up 代码。当前日用镜像将 [DWC3 设备端](cb3_243.h)、[OTG 主机](HesHost.cpp)和 [DP 外接显示](../dp/README.md)接在同一个端口。以下是代码和离线验证范围，实际协商速率和外设兼容性须以平板记录为准。

## tjMR35 接管与当前线材

用户在 tjMR35 桌面看到 `C0108000`，Mac 没有收到系统接口。见主机观测（本地记录）。这表示[板级接管](stock243.h)在第 16 步写入前未确认停机。旧码末尾没有状态细节，不能判断究竟是哪一个寄存器失配。后续保留现场读数的故障位。引导端点还在退出时只允许原有命令完成，遇到新命令、描述符、角色变化或失去 HALT 时停止。COREIDLE 位的变化不能单独作为接管依据。

2027-01-01，原厂 .117 配合同一个扩展坞和 Mac，UDC 报告 `configured`、`super-speed`，最大能力 `super-speed-plus`。当前路径能协商到 5 Gb/s。评估移植版时分别看 Mac 协商结果、设备角色、真实文件传输和回接表现。不能拿安卓或 Fastboot 的速度代替 macOS 的实测。

## 显示器拔插与 Gen 2

[荣耀 WIN 平板规格](https://www.honor.com/cn/shop/product/10086641215167.html?cid=132364)列出 USB 3.2 Gen 2，并说明标配线仅支持 USB 2.0。用户确认这次使用支持 10 Gb/s 或更高的线。[原厂设备树检查](dual_role.py)确认 HES 的 `maximum-speed` 为 `super-speed-plus`。原厂 `dwc3-msm.ko` 的 `dwc3_set_ssphy_orientation_flag` 将 GPIO60 原始低、高电平映射为标志 4、8，`phy-msm-ssusb-qmp.ko` 的 `msm_ssphy_qmp_init` 分别写 2、3，与 [HES 通道选择](HesQmp.h)相同。

YMGwz6 实机记录（本地记录）中 `USBROLE 1 0 0 1` 为尚未取得角色时已选 SS，`USBSPEED 5 0` 为允许 10 Gb/s、实际协商到 480 Mb/s。直连显示器时工具检测到外屏，用户确认无信号。回接 Mac 显示 `E6066383`。其中 `63` 是会话为角色变化退出，`80` 说明关闭失败，低五位为当时的 DSTS 链路状态。旧码无法区分未停机、映射撤销失败或重新申请失败。

- [控制端点](cb3_243.h)在收到角色变化时停止新的文件传输，结束两个有任务的批量端点。保持 DMA 映射，等待控制器停止，排空事件并再次检查。沿用 [Linux DWC3 的停机处理](https://github.com/torvalds/linux/blob/master/drivers/usb/dwc3/gadget.c#L2520-L2658)和本机禁止 PHY 挂起的约束。超时、地址或所有者异常都保留相关页。新码 `E610rrss` 保存退出原因 `rr` 和[失败步骤](../scripts/hes-connector-labels.h) `ss`。
- [角色切换](HesRoleCore.h)参考 [Baldur 的 applyCoreRole](../../UniXNU-baldur/package/BaldurUsbDp/BaldurUsb.cpp#L1234)，采用 DWC3 与 PHY 分步复位、主机设置和就绪等待。四通道 DP 使用 UTMI，不复位 USB 3 PHY。保留原机 SMMU、供电协商、端点与 QMP 表。按 [DWC3 寄存器定义](https://github.com/torvalds/linux/blob/master/drivers/usb/dwc3/core.h#L619)，在具备 SS 通路时清除 `LLUCTL.FORCE_GEN1`，两端均允许 Gen 2。实际设备速率看 `USBSPEED` 和 Mac 的 `USBHOST`，主机外设速率看 `PORTSC`。
- [回放](../tests/usb-role.cpp)覆盖 28 ms 停机、迟到事件、端点未退出、地址所有权变化、显示器和扩展坞、回接电脑。[复位检查](../tests/usb-qmp.cpp)覆盖正反插、仅 USB 2、SS 和原有 Gen 1 限制。实机还要区分显示器实际出图、OTG 独立外设枚举及 SuperSpeed 协商。

### M0JBft 与扩展坞的实际速率

在 M0JBft 的主机记录（本地记录）中，12:33:16 的系统接口协商为 480 Mb/s，12:34:56 的 Fastboot 协商为 5 Gb/s。后者证明扩展坞当时有高速通道。平板 macOS 的速率仍需同时看 `USBSPEED` 和主机的 `UsbLinkSpeed`。

[watch190.py](../scripts/watch190.py) 的 `--follow-ss` 支持从 SuperSpeed 的 Fastboot 切到同一物理口上的高速 USB 2 诊断接口。Genesys 扩展坞的两个父设备必须一直在场，端口号一致，另一侧原先空闲。只有原端口腾空、HES 描述符和接口吻合后才读取 D9。这个选择不改变 Fastboot 的配对和写入目标。[回放](../scripts/test-boot-events.py)覆盖双向切换、端口占用、断开扩展坞和错误接口。

### GUNeI2 的复位超时

平板显示 `E6111200`。主机记录（本地记录）中，11:04:31 引导接口消失，11:20:34 同一端口再次出现 Fastboot，中间没有系统 USB 枚举。该码表示初始命令经过等待仍忙，在 USB 端点、事件队列、SMMU 路由与 CB3 检查通过后发出了一次 `DCTL.CSFTRST`，200 ms 内未见清位。旧码没有保存时钟源，无法断定当时 PIPE 是否运行。

原来的复位位于 [Stock243](stock243.h) 之前。HES 的 [UsbConfigDxe 和 UsbfnDwc3Dxe 顺序](../D243-stock-usb.md#固件证据)以及 [Baldur 的时钟选择](../../UniXNU-baldur/package/BaldurUsbDp/BaldurUsb.cpp#L2221)都先确认时钟源。调整后，先确认无其他驱动接管，在保留停机、旧地址和路由检查的同时复用原厂参考时钟、M31、中继器和 PCS 检查。PIPE 未运行时用 UTMI，运行时保留已有 SS 路径。切时钟期间只读常开寄存器，保持会话断开。

时钟恢复后先等 2 ms。若原命令自行完成就跳过引导复位，仍忙才执行一次设备复位，沿用原厂 500 ms 上限。清位后等待 50 ms，重新检查两组端点及路由。发现新命令、端点重新使能、旧环地址变化、DMA 路由出现就停止。设备角色的常规复位仍在选速之后。日志 `USBCLOCK 1 0 1` 依次表示 EP1 OUT、UTMI、实际发出了引导复位，最后一列为 0 则由恢复时钟解除。此日志不能用来判断协商速率。新超时码 `E61112xy` 的 x 是旧 OUT 命令低四位，y 为 1 表示 UTMI、2 表示 PIPE。通过 [312 组交接回放](test-hs243.cpp)和 [原厂指令对照](../scripts/test-stock-usb243.py)。

### VbH8Qh 的 EP1 OUT 命令未退出

VbH8Qh 在主机直连启动，平板显示 `E60E2810`。Mac 记录（本地记录）中只出现 Fastboot，随后两条总线均没有 HES 设备。该码来自 `DEPCMD(2).CMDACT`，对应设备侧批量 OUT。控制器的这次选速发生在新队列建立之前。读到忙位只能说明命令状态未清，不能推断有数据仍在传输。同一接口的 CC 记录（本地记录）显示被动线缆速度字段为 0，另外验证 5 或 10 Gb/s 时需要支持相应速率的连接。

处理位置在[冷启动预检](hs243.h)与[设备端软复位](reset178.h)。若物理端点 2 或 3 在 20 毫秒后仍报告同一命令，先检查设备端已停机、端点未启用、事件长度与计数为零、旧地址没有变化、USB 流关闭及 CB3 不持有页表。仅在这个一次性接管窗口写设备端 `DCTL.CSFTRST`。从不写命令寄存器来伪造完成，也不访问遗留的 DMA 指针。复位后重新读两组端点寄存器、事件队列和路由，任一步未通过就停止。已在运行的设备、热插拔、OTG 和外屏通道均不会调用这个分支。

参考 YLP 的 DWC3 设备复位（本地记录）、[Baldur 的接管顺序](../../UniXNU-baldur/package/BaldurUsbCdc/Dwc3.c#L575)和 [HES 的 D172 至 D176 记录](../D60.md#d173-设备端一次软复位)。[回放](test-hs243.cpp)覆盖两种引导通道、旧事件地址、INTMASK 和 25 种端点及故障条件。`USBBOOT 1 0` 表示设备端复位后确认旧 OUT 命令已清且引导时的 PIPE 未运行。旧命令若自行完成，不产生这个记录。`E61112xx` 表示复位超时，`E6111700` 表示复位后命令仍忙。是否枚举要再看 `USBSPEED` 和 Mac 的 `USBHOST`。

### UfUsZC 选速前退出

用户确认系统已进桌面，USB 面板显示 `E60E0102`。Mac 端记录（本地记录）里扩展坞下的 Fastboot 退出后，未观察到新的 HES 设备。这个错误来自 [jointStart](../display/joint.inc) 选速时的 `Qmp::Handoff`。当前设备会话在建立控制端点之前就停了。旧码未保留子步骤，无法单凭它判断具体寄存器或线材。

后续修改将[双角色启动](stock243.h)和[设备模式接通](HesRoleCore.h)分开。接管引导固件时保持 HS 会话无效，若有旧 SS 在位信号则撤销。完成物理层选择和设备复位后才依次发布两个信号。原先设备端独立探针的顺序保留。[选速前](HesQmp.h)先确认电源、参考时钟、UTMI/PIPE 选路和控制器停机，确认无旧队列或活动命令再解除物理层挂起。对迟到的停机或批量端点完成最多等 20 毫秒，超时不清除命令位、不释放活动队列。引导固件留下的 USB 独占通道可以在接收器失锁后重训，外屏占用的通道不得重置。

| 新版选速失败码 | 含义 |
| --- | --- |
| `E60E2810`、`E60E2820`、`E60E2830` | OUT、IN、两个批量端点的命令仍在执行 |
| 其他 `E60E2xxx` | [控制器预检位图](preflight172.h)，包括停机、端点、队列或地址 |
| `E60E3002`、`E60E3003` | USB 参考时钟、物理通道检查分别失败 |
| `E60E3004`、`E60E3005`、`E60E3006` | 时钟或供电、旧会话、挂起位读回分别失败 |

另在[引导交接回放](../display/test-usb151.cpp)只改变 DSTS 的帧号时复现了 `D9010031` 和 `D9010036`，这两步都早于 `E60E0102`。双角色版在停机状态仅忽略 SOFFN 位，仍要求链路、速度和停机状态稳定。空事件环可保留原厂的中断屏蔽位，地址撤销前后均检查长度、计数和所有权。

[主机采集器](../scripts/watch190.py)开启 `--d9 --follow-ss` 后可跟随直连端口，或这一台 Genesys 扩展坞的 0610 和 0626 两条总线。扩展坞重接、下游编号不符或 SS 口预先被占用时不跟随。只读的跟随不会改变 Fastboot 配对。此次扩展坞到 Mac 实际为 5 Gb/s，不能用它验证 10 Gb/s。看外屏要区分 HPD、`DPTRACE` 的训练步骤、`DPHIST` 的扫描帧数和显示器实际画面。OTG 需独立核对 `OTG` 记录中的已枚举设备与接口。

### CEytWe 断开后的停机检查

设备端（本地记录） `USBROLE 1 0 0 3` 表示选了 SS 路径，`USBSPEED 5 0` 表示实际是 USB 2。Mac（本地记录）同样记录 480 Mb/s。用户接显示器后报告 `E60B3200`。在该版 `parkPort` 中地址检查已经通过，但 `selectSpeed` 在关闭高速物理层前返回 `Handoff`。当时的一个代码覆盖了控制器、参考时钟、物理层三项检查。只有这个代码不能确定具体是哪项，也不能据此判断显示器训练结果。

- [原厂 .117 回放](../tests/usb-stock-role.py)在 DSTS 的低 22 位随轮询变化时仍按 `DEVCTRLHLT` 停机。给[本机切换测试](../tests/usb-role.cpp)注入同样的变化，修改前复现 `E60B3200`。新实现只在停用设备会话时略过这组动态字段的相等比较，仍对两次停止位、非法总线读、四个端点、地址、事件环和 DMA 所有权把关。
- [释放高速链路](HesQmp.h)时根据时钟、复位、供电和共用通道状态确认归属。拔线后不再要求接收器锁定。训练新链路时保留接收器检查。[独占显示器](HesDualRole.h)不再重复复位设备控制器，接回电脑时重新训练、复位和建立端点。
- 插拔期间若旧 DMA 或外屏仍在使用共用通道，必须保留原有资源。`E60B2xxx` 标记空闲检查位图，`E60B3D0C` 表示释放时通道检查失败，`E60B350D` 表示复位未结束，`E60B3807` 表示 PIPE 时钟未停稳。

### JKT5Ej 切换到显示器时退出

平板（本地记录）记录 `USBROLE 1 0 0 1`、`USBSPEED 5 0`。Mac（本地记录）在同一接口记录 480 Mb/s、`passive (1, 0)`。这里的 0 是该接口被动线缆响应的 [USB 速率字段](https://codebrowser.dev/linux/linux/include/linux/usb/pd_vdo.h.html#366)。[查线脚本](../scripts/hes_cable.py)单独比对 HES 所在端口，身份不明时返回未知。此记录只对应连接 Mac 的那一次，不能解释换上转接线后的无信号。

平板报 `E60B0000`。在这版 [角色管理](HesDualRole.h)里，只有清理设备地址或退出高速链路失败才返回这个值。退出发生在独占 DP 启动之前，单凭这个值无法分辨哪一步失败。Type-C 的插入通知可以独立到达。

- [新挂起路径](HesQmp.h)按本机 .117 `msm_ssphy_qmp_set_suspend` 的无缆分支，在 DWC3 停机且 DMA 已撤销后，释放会话、检查端点和地址，切到 UTMI。先写 `MODE=1` 并读回，再写 `PCS + 0x40 = 0`，停 PIPE 时钟并恢复父时钟。保留外屏用的公共寄存器与 AUX 时钟。重新训练前恢复 PIPE，不在断电后读 PCS。
- `E60B1xxx` 标识会话与设备地址清理，`E60B2xxx` 保留空闲检查的位图，`E60B3exx` 记录物理层错误 `e` 和具体步骤 `xx`。超时不得强行切换通道，也不得回收仍在访问的页面。
- [原厂 ARM64 回放](../tests/usb-stock-role.py)、[断电后的寄存器模拟](../tests/usb-qmp.cpp)和[角色测试](../tests/usb-role.cpp)分别覆盖原厂写入顺序、无效读值、时钟超时与回接。实机验收还需看到显示器出图，并确认回接后能重新传输。

### yRhQQY 的回接失败

实机（本地记录）在 44.176 秒枚举，`USBSPEED 5 0` 与 Mac 端 `480000000` 一致。换到显示器后无信号，Mac 端口记录（本地记录）在 22:51:41 断开。平板回接后报 `E6106307`，表示检测到角色变化后控制器一直没有置位 `DSTS.DEVCTRLHLT`。这里的 `07` 是停止步骤，不能据此判断当时处在 U3。没有回接后的链路训练记录。

- [停机与复位](cb3_243.h)参考 [YLP 的 DWC3 退出处理](../../honor-ylp-linux/kernel/0019-ylp-usb.patch#L1291)、[设备会话撤销](../../honor-ylp-linux/kernel/0064-ylp-dwc3-roles.patch)和 [DWC3 设备复位等待](https://github.com/torvalds/linux/blob/master/drivers/usb/dwc3/core.c#L348-L395)。先撤销 QSCRATCH 的会话和 SS 在位信号，清除保持连接，留出约 100 ms 排空事件。只有同一会话、同一私有队列、没有活动命令、供电与控制器角色均正常时，步骤 7 才允许执行一次设备软复位。最多轮询 10 次，每次 20 ms，再等 50 ms。
- i96QAL 在复位后只接受原队列或完全清空的队列。停机、端点、挂起位和队列必须通过检查才释放 DMA 页。失败保留映射，界面保留故障步骤。`USBHALT` 记录会话退出原因、复位前的链路状态和退出步骤。复位成功不代表已经重新枚举。
- [共用 PHY](HesQmp.h)按原厂 .117 的 `msm_ssphy_qmp_init` 在偏移表第 10 项（从 0 计）写模式 3，对应 [YLP 的共用通道布局](../../honor-ylp-linux/kernel/0087-ylp-dp-altmode.patch#L2471)。只有本次训练写入的共用模式允许退回 1。外屏占用四通道前必须等 USB 3 停止。设备连接在通道和复位完成后才重新对外声明。
- [采集器](../scripts/watch190.py)的 `--d9 --follow-ss --drain-events` 在同一主控下匹配同一物理口的两条总线，只跟随 HES 诊断接口。实际速度以双方新枚举为准。[YLP 的实测范围](https://github.com/ydog0654/honor-ylp-linux/blob/716413450530a2bcdeab38847b168a46cbbb83ef/docs/hardware.md)包括主机 5 Gb/s，10 Gb/s 和外接显示仍待硬件确认。

### HES .117 的连接与退出顺序

[原厂 ARM64 回放](../tests/usb-stock-role.py)读取本机保存的 Android .117 启动内核及三个原厂模块，先核对散列。用模拟读写函数运行选定的 ARM64 片段，无需连接设备。运行 `bash hes/scripts/test-usb-dual.sh` 可同时对比 [HES 实际写表函数](HesQmp.h)和原厂正反插的完整写入记录。这里验证了程序顺序，电气条件和实际速率要看设备。

1. `phy-msm-ssusb-qmp.ko` 在无 DP 占用时按方向选择 2 或 3。两次电源写入都要保留。每个方向从组合 PHY 上电至 PCS 启动共写 178 次，其中 166 项来自本机运行设备树。PCS 使用最多 1000 次短轮询，另查 PIPE 分支与方向。
2. `dwc3-msm.ko` 的 `dwc3_otg_start_peripheral` 先改 `0xf8810[20]`，保留引导固件留下的位 28，再改 `0xf8830[24]`。退出时另清 `0xc2c0[17]`。已连接的会话可等最多 99 次、每次 20 毫秒，收到断开或总线复位立即退出。电源协商继续由端口固件负责。
3. 在私有映射仍有效时终止批量端点。控制管道在 SETUP 阶段无需等待，仍在 DATA 或 STATUS 阶段最多再等 500 毫秒。仅对已知、仍由硬件持有的传输发 ENDTRANSFER。见[控制端点](command163.h)。
4. [停机](cb3_243.h)参照内核 `dwc3_gadget_run_stop`，保持时钟，清 RUN_STOP 和链路变更请求，至多等 2000 次。只在确认停机、端点空闲且仍持有队列后，按 `dwc3_event_buffers_cleanup` 的顺序将两个地址写零、大小写 `0x80000000`、确认余下的事件字节。保留屏蔽位直到下次设队列。HES 轮询接收且只使用私有队列，不配置 Android 的 GSI 数据通路。

### i96QAL 的两处实机断点

本次启动（本地记录）在 43.791 秒出现 HES 设备，Finder 在 74.894 秒启动。Mac 也报告 480 Mb/s。回接记录（本地记录）显示 23:23:41 断开，23:24:19 检测到线缆，两条总线都没有重新枚举。平板显示 `E6106318`，外屏无信号。约 23:25:49 主机看到 Fastboot。

- `USBROLE 1 0 7 24816` 的 7 表示写后读回异常，`24816 >> 2` 等于 `0x183c`，是 USB TXB 的 `+0x3c`。原厂表写 `0x1f`，实际读回字节没有保存在日志中。`USBSPEED 0 0` 表示设备已经回退到 HS 后才开始协商。该证据无法判断线缆或 PHY 的最高速率。
- [新顺序](HesQmp.h)参照原厂 .117 `phy-msm-ssusb-qmp.ko` 中 `msm_ssphy_qmp_init` 的写表循环（模块内 `0xe9c..0xec4`）及 [Linux 的逐通道写表](https://github.com/torvalds/linux/blob/master/drivers/phy/qualcomm/phy-qcom-qmp-common.h#L34-L50)。按原序写 166 项，屏障后确认电源和时钟。通道寄存器不再逐项作为就绪条件。与 [Iceland](../../iceland/package/usb/IcelandDwc3.cpp#L383-L415) 一样，启动 PCS 后确认 PHY 状态和 PIPE 时钟，再核对 GPIO60 和时钟选择。超时保留 USB 2 回退。
- `E6106318` 指复位后未取得完整的原队列，四个事件寄存器中至少一个仍非零。不能从旧码还原具体四个值。[后续退出处理](cb3_243.h)借鉴 [Linux](https://github.com/torvalds/linux/blob/master/drivers/usb/dwc3/core.c#L590-L615) 和 [Baldur](../../UniXNU-baldur/package/BaldurUsbDp/BaldurUsb.cpp#L1242-L1249)。只在已知的私有队列刚完成设备软复位后接受三项分别保留或清零（低地址、4096 字节长度、屏蔽位），高地址必须为零。排空 4 字节对齐的剩余事件，连续确认硬件停机、端点空闲和所有权，才关闭队列并释放映射。地址被替换、长度异常、未停机或迟到的事件无法排空均拒绝释放。见[组合回放](../tests/usb-role.cpp)与[双向通道回放](../tests/usb-qmp.cpp)。

## 传一份文件

1. 使用支持数据传输的 USB-C 线连接平板和 Mac。平板双击桌面「USB 文件传输.command」。Mac 双击项目内的 [USB 文件传输.command](../scripts/USB%20文件传输.command)，或运行 `hes/scripts/hes-usb --window`。Mac 的脚本用本机 Xcode 编译一次客户端，退出后清理临时程序。
2. 一端点「发送文件」选择普通文件，另一端点「接收文件」指定本地新文件名和扩展名。两端选择相反的操作，建议 30 秒内完成。只打开窗口不会接管 USB。
3. 等待两端完成。断线或取消后查看接收目录，再重新选择。如最终回执丢失，接收端可能已经保存了文件。现有同名文件会保留。平板的 Data 仍在内存里，重启前把需要保留的文件传回电脑。

命令行也可以使用同样的入口。例如 Mac 运行 `hes/scripts/hes-usb send "$HOME/Documents/example.pdf"`，平板运行 `/private/var/ngpu/bin/hes-usb receive "$HOME/Desktop/example.pdf"`。反向传输时交换 send 和 receive。文件名和本地路径不会在 USB 上发送。

[客户端](../scripts/hes-usb.c)使用 HSB2。双方以独立随机数和配对密钥完成挑战应答，每帧都校验 HMAC-SHA256、顺序和大小，另用 CRC32 检查传输错误。接收端用独占创建的临时文件接收，最后以 RENAME_EXCL 落盘。数据仍为明文。请只连接可信设备，妥善保管镜像和本机密钥。

文件传输使用[单独的配对密钥](../scripts/hes_usb_pair.py)，首次构建生成在本机私有目录，和 USB 重启密钥分开。两端需使用同一配对和协议版本，旧客户端或其他构建机的客户端会被拒绝。不会导出 UFS、分区或目录，也没有常驻文件接收进程。

## 插着扩展坞时看实际状态

在平板上打开「USB 文件传输.command」。顶部显示[连接信息](../scripts/hes-connector-labels.h)，约每秒更新。设备模式读取 DWC3 的 CONNECT_DONE 速率。OTG 显示 xHCI 根端口的协商速率和已枚举的设备、接口、HID 与存储计数。接入集线器时，速率属于平板到集线器的链路。硬盘文件读写和扩展坞下游速率需要单独验证。

通过 DisplayPort 接显示器时，区分热插拔、实际扫描和第一份桌面帧。刷新率来自当前输出时序，不能代表应用实时帧数。窗口只读与连接有关的数字，不查询文件、序列号或 EDID。拔插、端口顺序和并发更新见[窗口回放](../tests/connector.mm)。

## 带扩展坞启动

[端口切换](HesDualRole.h)在设备报告主机角色后，等待系统 AppleUSBXHCI 类就绪。等待预算约 32 秒。检测到显示器热插拔信号，先给 USB 最多约两秒的优先时间。之后可先输出外屏，后台继续等待主机类。加载成功后，先停稳外屏扫描、音频和 AUX，再按插头方向及通道分配接通 USB 和外屏。此时外屏可能短暂重连一次。可在日志中查看 `USBROLE 14`。

[扩展坞回放](../tests/usb-role.cpp)覆盖启动时带屏、驱动迟到、始终缺失、版本不符、中途拔插和主机启动失败。已经真实启动过的主机不会因加载重试重复接管。USB 主机无法注册时，外屏可以继续单独运行。

## 端口与内存

- [原机约束](dual_role.py)核对两份 .117 设备树、QMP、eUSB2 和 WCD939x 路由。[角色切换](HesRoleCore.h)以固件通告为准。UCSI 处理查询、确认和受限的初始化。没有强制 VBUS、切换供电方向或更改充电协议。
- 作为设备时，默认接口只保留控制端点和原有配对诊断。选中备用接口 1 后才启用 OUT 01 和 IN 81。每次 SET_INTERFACE 重新初始化端点数据序号，整次配置复用传输资源。新的配置首次使用时从资源 2 开始重置。清除停传只重置指定端点。处理方式对照 [Linux DWC3 gadget](https://github.com/torvalds/linux/blob/master/drivers/usb/dwc3/gadget.c)。
- [数据区](HesBulkPages.h)独占两个 32 KiB 缓冲，按 4 KiB DMA 粒度映射，与控制页隔开。[本机节点](HesBulkPort.c)为 501 用户的 0600 字符设备。设备端切换角色、断开或重新选接口会使旧句柄失效。文件传输仍有用户态复制。
- 作为主机时，[AppleUSBXHCI 绑定](build_host.py)只适用 26C5035r。[主机页表](HesHostPages.h)只给每个 IODMACommand 的已接线页建立 CB3 映射。原来的整段内存映射已移除。没有证明所有 USB 类驱动均可用。

## 电脑看到平板但没有接口

8eERIU 首次枚举时 Mac 记录了 480 Mbps 和配件连接限制（本地记录）。此时桌面已可用。若 Mac 提示[允许 USB 配件连接](https://support.apple.com/zh-cn/102282)，解锁后仅允许这次要用的配件即可。无需降低系统安全设置或反复重启平板。

[主机记录](../scripts/watch190.py)从 IORegistry 读取 UsbLinkSpeed。USBHOST 的 link_bps 是 Mac 端协商结果。interfaces=pending 表示尚无接口，权限提示和正常枚举初期都可能出现。interfaces=present 才说明主机看到接口。实际吞吐需另看传输统计。

8eERIU 的主机端从出现设备到断开相隔 46.96 秒，不能单凭这个间隔确认是谁发起了断开。新版从首次完成 SET_ADDRESS 起留出 5 分钟等待主机配置。已配置的连接仍用原来的会话时限。在超时前未进入过配置态，只剩空闲 SETUP、没有待处理事件或已交付报告时，允许停机并检查所有权后重新枚举一次。未收到 SET_CONFIGURATION 时不交付诊断负载。见[控制队列回放](../ufs/test-ep0-restart.cpp)。

「USB 文件传输」以[设备侧状态](HesConnectorInfo.h)分别显示协商速率、等待分配地址、等待主机配置、主机已配置、文件通道被选中。速率只反映总线状态。工作线程若停止，窗口保留十六进制退出码。与 Mac 的记录一起看，能区分配件许可和驱动退出。

## 怎样看记录

[报告脚本](../scripts/daily-report.py)里，`TYPEC` 和 `USBROLE` 是角色变化，`USBSPEED` 的 negotiated 才是设备端协商结果。`USBPIPE` 在关闭时给出 32 KiB 记录计数换算后的总字节数，其中含协议开销。它不能用于推断文件速度。`XHCI` 和 `OTG` 展示主机端阶段和端口连接，拔掉扩展坞重新连电脑时可读取保留记录。

Mac 日志的 `USB Mac negotiated` 取自配对端口上平板设备模式的 `UsbLinkSpeed`。只匹配同一时间相邻的单设备快照，排除 Fastboot、集线器和多设备记录。`interfaces=pending` 表示还没看到接口，不能据此确认授权或文件传输。`interfaces=present` 表示已发布接口。平板端的 `USB device requested` 和 OTG 外设速率分列。

[离线检查](../scripts/test-usb-dual.sh)覆盖设备端 FS、HS、SS、SSP，接口重开、故障取消、未完成 DMA、文件中断和热插拔时序。实机验收依次看两种插头方向的 negotiated、连续双向文件校验、OTG 外设实际枚举、拔插后返回诊断模式。

### 复位后的检查

GwMhwh 的 USB 文件传输窗口报 `C02D8000`，对应[复位流程](stock243.h)第 45 步 `lostIdle`。此时已写入速度配置，接下来在启动端点前读取控制器状态。该码没有包含导致拒绝的具体寄存器，无法单凭此码确认 DSTS 发生了瞬态变化。

新版对 DCTL 已停、状态仅有 DSTS 波动或等待停止确认的情况短暂重读，最多四次 25 微秒和四次 1 毫秒。仍须取得稳定且完全空闲的连续两份读数。既不重放写入，也不重试活动 DMA、端点在用、供电丢失等情况。故障时附带状态位。[主机回放](test-stock243.cpp)覆盖 HS 和 SS 的瞬态恢复、持续阻塞及活动端点拒绝。寄存器定义和复位顺序可对照 Linux 的 [DWC3 头文件](https://github.com/torvalds/linux/blob/master/drivers/usb/dwc3/core.h)和[控制器实现](https://github.com/torvalds/linux/blob/master/drivers/usb/dwc3/core.c)。等待上限是本机采用的限值。

记录中 `USBHOST` 需要匹配 macOS 运行时的平板接口。Fastboot、上游集线器速率及驱动请求的档位都不能作为实际 USB 3 速率。OTG 要另看外设枚举，视频输出要另看实际画面。

### HES 端口初始化

xJwuO0 在接入 Mac 时能读出 0x210，连接角色却一直未知。Mac 已允许访问，能读出调试日志。USB 设备端枚举、管理端口的 UCSI 应答和 DP 视频热插拔需分别确认。

[HES 端口状态机](HesTypeC.h)沿用 .117 的 64 / 544 字节应答及 2.x 写入长度。遇到遗留命令完成先单独确认并重新查询。只在初始 UCSI 2.1 未能提供有效状态时补初始化。固件已报复位完成就从基本通知开始。两次初始状态请求没有完成时，允许对 PPM 命令接口做一次复位。参考 [Linux UCSI 初始化](https://github.com/torvalds/linux/blob/master/drivers/usb/typec/ucsi/ucsi.c)和[通知掩码](https://github.com/torvalds/linux/blob/master/drivers/usb/typec/ucsi/ucsi.h)。确认单端口能力后开启接入、伙伴、电源方向和模式变化通知。每次 GLINK 会话最多一次。已有有效状态或已收到活动 DP 热插拔时不会发此复位。不下发物理端口复位、数据角色交换或电压指令。

[回放](../tests/typec.cpp)涵盖已复位、复位超时、能力长度不足、视频优先、遗留完成和拔插。只有本次状态及确认有效时才发布 USB 主机角色。UCSI 的八列为故障时的阶段、命令、错误类别、CCI、包长度、返回码、初始化标记和累计错误。初始化标记从低到高表示尝试、通知成功和已取得真实状态。Type-C 有效状态不等于 DP 已出图，仍以 DPTRACE、DPHIST 和显示器实际画面为准。
