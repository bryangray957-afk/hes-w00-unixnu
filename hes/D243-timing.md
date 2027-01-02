**当前为拍照版。** 不使用下面的历史计时流程。启动后等待最终倒计时，拍摄二维码及 A–E 行。15 秒倒计时，A 右 A5 开头，随后依次是交接阶段、复位标志、bank 和 event 各一位。用 read154.py --image 解码 hs_handoff。

# D243 无人值守单次采样

仅适用于已刷入带 hes_reset_trace243 的 D243 镜像、当前槽位为 a 的测试机。将 Mac 接电并保持开盖。脚本只执行一次 fastboot reboot，不刷分区。每次指定未使用过的输出文件名。

```sh
caffeinate -i python3 hes/scripts/timing243.py --profile reset --serial ${ANDROID_SERIAL} \
  --baseline private/d243-{caller,dma,regs}/usb.jsonl \
  --out private/d243-work/next.jsonl
```

同一台设备、同一启动配置下，按 USB 断开到同一序列号重新进入 Fastboot 的间隔估计结果。历史三次中位数为 64.927 秒。只在状态 0x38 且事件记录等于 0xd6000000 时编码。原有 8 秒倒计时之前额外等待 5、10、15 秒，分别表示未观察到控制器复位调用、复位报错、复位成功。误差超过 1 秒或未编码时不作判断。启动耗时、主机睡眠和连接异常都可能造成误判，关键结论需重复验证。此通道不能还原完整二维码。

当前镜像 AppleUSBXDCI 的虚表槽 379 为 controllerReset。函数内对偏移 0x704 写入 0x40000000 后轮询第 30 位。最终读数该位仍置位时返回 0xe00002d6，否则返回零。下一轮应区分复位位持续置位、读值全一和稍后才清零，保留原有复位行为。

新一轮寄存器采样镜像须使用 --profile dctl。额外 5、10、15 秒分别表示 DCTL 读值全一、超时后已清零、超时和最终采样均仍置位。脚本无法自动识别手机上的镜像版本。

## D243 原生复位观测

reset 两次间隔 74.662、74.800 秒，均落在复位错误窗口。dctl 为 79.955 秒，基准 64.927 秒，落在 still_set 窗口。该分支要求原生返回 kIOReturnTimeout、DCTL 两次非全一且 bit30 仍为 1、控制器 ID 正确。时间编码是间接证据，不能证明采样之间没有变化。记录见 private/d243-reset 与 private/d243-dctl。下一步核对本机 PIPE 及 PHY 时钟。live.dtb 的 dwc3@a600000 为 super-speed-plus，未声明 qcom,select-utmi-as-pipe-clk，不能仅凭历史停钟记录判定应切换到 UTMI。

## D243 PIPE 采样

上一版镜像使用 `--profile pipe`，不要用上面的 reset 参数解码。仅在 DCTL still_set 条件成立且两次时钟采样有效时编码。额外 5 秒表示两次均只有 PIPE 停钟，10 秒表示两次均全部运行，15 秒表示其他有效组合。无效读数不编码。

首次实测 69.933 秒，比基准多 5.006 秒，符合 only_pipe_stopped。原始记录保存在 private/d243-pipe/pipe.jsonl。两次采样不能证明整个复位期间持续停钟，也不能证明停钟导致复位超时。主机未见目标 USB 设备枚举。后续需确认 SuperSpeed PHY 状态和 QSCRATCH 时钟选择，不能据此直接启用 Utmi194。

## D243 QSCRATCH 与 PHY 控制位

上一版镜像使用 `--profile mux`。复位前后都必须仅 PIPE 停钟，控制器 ID 正确，QSCRATCH、USB2 PHYCFG、USB3 PIPECTL 分别连续两读稳定。5 秒表示两次 QSCRATCH 掩码 0x109 均为零、USB2 的 31/6 位和 USB3 的 31/17 位均为零。10 秒表示两次均选择 PIPE 且存在挂起或复位位。15 秒表示选择位非零或分类发生变化。

private/d243-mux/mux.jsonl 的断开间隔 69.943 秒，基准 64.927 秒，符合第一类。控制位无法证明 PHY 实际有电或锁相。Mac 拓扑为 USB 2.1 Hub 下的 Android Fastboot，不能仅凭这个拓扑推断 SS PHY 已隔离。live.dtb 的活动节点为 /soc/ssphy@88e8000，PCS 状态偏移为 0x1e14，不能复用 sheng 的 0x1c14。Utmi194 的恢复序列仅在模拟后端验证，尚未接入此镜像。

## D243 USB 2.0 时钟切换

hs1 和 hs2 镜像使用 `--profile hs`。在 Usb151 完成启动前检查、原生驱动接管前，检查设备模式、停机、空闲端点和事件寄存器、PIPE 停钟及 QSCRATCH 的 LANE0_PWR_PRESENT 为零。先将 DCFG 速度从 5 调到 0，保持其他位，再按禁用、选择 UTMI、恢复时钟的顺序读回验证。仅在全部通过后发布设备。异常时不发布，等待重启。驱动接管后不改写时钟。主机模拟验证过恢复函数，本版没有在实机主动回切。

额外 5、10、15、20、25 秒分别对应前置检查拒绝、切换未通过、切换后复位记录未分类、原生复位超时且复位位仍置位、原生复位成功。前两种可能因跳过原生启动导致基准偏移。只有 Mac 实际观测到目标枚举并完成双向数据交换才能确认通讯。

## D243 交接与差分计时

hs1 间隔 66.362 秒。hs2 增加 Reset178 对稳定 0x100 的处理，只有禁用的事件地址残留时清零并复查。0x110 仍然拒绝。hs2 间隔 64.081 秒，两轮对比旧基准均无法分类。hs2 新增 30 秒清理未通过、35 秒存在其他预检标志。

hs3 使用 `--profile hs3 --reference private/d243-hs2/hs.jsonl`，保留原有 --baseline 与设备、输出参数。与 hs2 相比，交接前额外等待 6 秒，交接通过后发布前再等 6 秒，最终每级再多等 6 秒。仅在路径重复、无外部中断、耗时波动不超过 1 秒的前提下解释差值。12 秒和 42 秒有重叠，不作唯一判断。新设备出现时继续被动记录 USB 接口，不向其发送 Fastboot 指令。

## D243 B8 复位超时对照

E 行左侧 B8 后的两组三位十六进制数分别记录发布前和最近一次原生复位超时返回后的配置。两次均有效才输出 B8，否则保留 B7。使用 read154.py 查看 controller_samples。每组从低到高记录 DCFG 速度码（3 位）、GCTL 核心复位（1 位）、端口能力（2 位）、USB2 挂起和复位、USB3 挂起和复位、禁用时钟门控、有效位。寄存器依次读取，无法捕捉两次采样之间的短暂变化。A 行复位标志仍为累计值。B8 未测量实际时钟频率或 VBUS 电压。

## D243 B9 会话与时钟

B8 实机 E 行 B8820820，发布前及超时后均为 820，A 行 A5031385。两次采样之间的瞬时变化未知。

B9 在 E 左字的位 23–17 和 16–10 分别记录发布前和最后一次可读取的复位超时现场。每组低位到高位为 QSCRATCH 的 PIPE_UTMI_CLK_SEL、PIPE3_PHYSTATUS_SW、PIPE_UTMI_CLK_DIS、UTMI_OTG_VBUS_VALID、SW_SESSVLD_SEL，以及 GCC 0x3902c 的使能位和停钟位。低 10 位为超时现场 GUCTL 的 REFCLKPER 原始值。无有效数据时保留 B7。read154.py 输出 session_samples。软件选择有效且 VBUS 位为零代表软件没有声明 VBUS 有效，不能推断线缆电压。分支状态和周期配置也不能证明实际波形或 PLL 锁定。

## D243 BA 单独验证软件 VBUS 有效位

B9 实机 B966CC34，两次状态都是 0x33，REFCLKPER 为 52，复位标志 0x13。BA 在 HS 交接成功、设备停机且软件会话选择已开启时，仅将 QSCRATCH HS_PHY_CTRL 的位 20 置一。保留 SS LANE0_PWR_PRESENT 原值，不操作供电。实验需要保持 USB 线连接，软件会话不反映实际插拔。写后立即校验失败时仅在寄存器仍等于本次写入值时尝试恢复。交接检查失败用 A508 表示，跳过原生驱动发布。发布后不再改写会话位。

BA 沿用 B9 编码。预期发布前为 0x3b。低 17 位全零按无超时样本解析，复位结果仍以 A 行标志为准。若 BA76EC34 且 A5031385，则软件有效位保持为一时仍超时。若 A5030585，则原生复位返回成功，仍需另行验证枚举与数据交换。

## D243 BB 原生复位耗时与后续 DCTL 读数

BA 实机 E 行 BA76EC34，A 行 A5031385，软件 VBUS 有效位在两次采样均为 1，原生复位仍超时。B8、B9 和 BA 的 E 行已替换通用 USB 快照。旧版解码器同时输出的 usb_flags、usb_observations、usb_snapshot_complete 和 reset_stage 应忽略。已重读三张照片，其他解码字段不变。

BB 保留 BA 的会话配置及发布前检查。进入原生复位前、返回后分别读取 CNTVCT_EL0，按 CNTFRQ_EL0 换算整个调用的墙钟耗时。原生超时策略不变。A 行保留累计复位标志，E 左字改记 BB。仅在复位返回后，复用 observe232 约第 1 秒和第 3 秒的已有 DCTL 读取。观测时间以本次复位返回为零点，可能短于启动后时间。计数器与 DCTL 分开读，之间仍可能被调度打断。

- 位 23–12 为整毫秒，4095 表示至少 4095 毫秒。
- 位 11–6 和 5–0 是两次观测。每组为 0 表示缺样。否则最高位为 DCTL 位 30，低 5 位减一再乘 100 是相对返回时间的毫秒下界。每档宽 100 毫秒，低 5 位为 31 表示至少 3 秒。
- BB000020 表示多次复位，BB000800 表示时钟无效，BB000820 表示未记录返回。遇到这些值不解释其他位。
- read154.py 的 reset_timing 给出时间与状态。若 A 行报告超时仍置位，后续样本为零位，只能确认采样时已清零。不能据此排除驱动清理的影响。两次仍为一也不能证明永久卡死。缺样时不推断状态。

运行 bash hes/scripts/verify-usb243.sh 可检查计时器读指令是否存在于编译对象及最终内核中，同时验证解码和模拟读数。

BB 实机 A5031385、BB064A7D，原生调用耗时在 [100, 101) 毫秒内。返回时以及返回后 [800, 900)、[2800, 2900) 毫秒两次采样，DCTL 位 30 均为 1。没有观察到延迟清零，不支持优先小幅延长超时。三次离散采样无法判断整个区间的状态或超时清理的影响。解码记录见 private/d243-work/photo-bb.json。

## D243 BC SuperSpeed PHY 和 PIPE

BC 保留 BA 的 UTMI 和 VBUS 设置，继续用 A 行记录原生复位结果。E 行左字改为 BC 加两组三位十六进制数。第一组在会话校验通过且尚未发布设备时读取，第二组在原生复位超时返回、控制器 ID 和 DCTL 读数有效时读取。BB 的计时数据不再占用 E 行。新增采样只读，不改变 SS 供电、PHY 复位或任何时钟选择。

HES 的 private/live.dtb 中 /soc/ssphy@88e8000 覆盖 0x3000 字节。仅映射 0x88e9000 页，读取基址偏移 0x1e00、0x1e14、0x1e40、0x1e44。核对依据为 [Linux QMP v8 PCS 寄存器定义](https://github.com/torvalds/linux/blob/master/drivers/phy/qualcomm/phy-qcom-qmp-pcs-v8.h)、[字段掩码](https://github.com/torvalds/linux/blob/master/drivers/phy/qualcomm/phy-qcom-qmp.h)以及 [combo 驱动](https://github.com/torvalds/linux/blob/master/drivers/phy/qualcomm/phy-qcom-qmp-combo.c)。寄存器映射、GDSC、互连或辅助时钟检查失败时跳过 PCS。两遍采样比对编码字段，控制器仍可能在读数间发生变化。

每组位 11 为有效标记。有效时位 0–10 依次为 SW_RESET、SW_PWRDN、SERDES_START、PCS_START、PHYSTATUS、PIPE 使能、PIPE 停钟、LANE0_PWR_PRESENT、GUSB3PIPECTL.PHYSOFTRST、SUSPHY、QSCRATCH 处于 UTMI 选择 0x009（掩码 0x109）。SW_PWRDN 按原始位报告，Linux 初始化时将其置一。PHYSTATUS 为零本身不能证明 PHY 就绪，尤其在未启动或全零读数时。时钟分支位无法直接测量时钟波形。

无效时 0 表示无样本，1–9 依次表示未映射、电源域不匹配、互连不匹配、辅助时钟不可用、ID 不匹配、控制寄存器无效、PCS 读数无效、两遍不一致、多次复位。read154.py 输出 ss_samples.before_publish 和 ss_samples.at_timeout。需要同时核对 A 行，复位成功时没有超时样本。

BC 实机 E 左 BCC71C71，A 右 A5031385，见 private/d243-work/photo-bc.json。发布前及超时后两次样本均为 C71。QMP PCS 的 SW_RESET=1、SW_PWRDN=0、SERDES_START=0、PCS_START=0、PHYSTATUS=1。GCC PIPE 使能和停钟位同为 1，QSCRATCH 选择 UTMI，LANE0_PWR_PRESENT=0。DWC3 GUSB3PIPECTL 的 PHY 软复位和挂起位均为 0，与 QMP 自身复位分属不同寄存器。当前镜像采用 HS 交接，不能据此证明 SS 未启动导致 DCTL 超时。下一步对照实际 GHWPARAMS3.SSPHY_IFC、USB3/DP 组合模式及复位归属，再评估时钟依赖。

## D243 BD 硬件接口与 USB3/DP 复位控制

BD 沿用 BC 的两次采样位置及 BA 的会话设置。在 BC 采样通过后，额外读取 DWC3 GHWPARAMS3、QMP 公共页的模式、软件复位、供电控制与复位选择，并复核 PCS 复位位。新增代码没有向这些寄存器写入数据。公共页基址为 0x88e8000，寄存器偏移为 0x00、0x04、0x08 和 0x1c，分别与 HES 设备树及 [Linux 公共寄存器定义](https://github.com/torvalds/linux/blob/master/drivers/phy/qualcomm/phy-qcom-qmp-dp-com-v3.h) 对照。复位选择位参考 [Linux QMP 组合驱动](https://github.com/torvalds/linux/blob/master/drivers/phy/qualcomm/phy-qcom-qmp-combo.c)。硬件接口字段采用本地 private/d194-work/linux/drivers/usb/dwc3/core.h 的 GHWPARAMS3 定义。

E 左字为 BD 及两组三位十六进制数，分别对应发布前与原生超时返回后。位 11 有效时按下表解析。采样只反映读寄存器时的状态，不覆盖整个复位过程。

| 位 | 字段 | 说明 |
|---|---|---|
| 1–0 | SSPHY_IFC | 0 禁用，1 Gen1，2 Gen2，3 保留。反映控制器配置，不能推断已协商的链路速度 |
| 3–2 | PHY_MODE_CTRL | 位 2 为 USB3，位 3 为 DP。两位均为零只表示这两个使能位都未设置 |
| 4 | COM_SW_RESET | 公共软件复位 |
| 5 | COM_SW_PWRDN | 电源控制原始位，不能用于推断实际电压 |
| 7–6 | DP 复位 | 位 7 选择软件控制，位 6 为软件请求 |
| 9–8 | USB3 复位 | 位 9 选择软件控制，位 8 为软件请求 |
| 10 | PCS_SW_RESET | 与 BC 采集的 PCS 软件复位位交叉核对 |

位 11 无效时沿用 BC 的错误码，另加 10 表示硬件参数异常，11 表示公共寄存器读数无效。read154.py 输出 combo_samples.before_publish 和 combo_samples.at_timeout。硬件控制时 software_asserted 为 null，不能把无效的软件请求位当作实际复位状态。复位成功或未观察到超时时，第二组可能为空，需核对 A 行。若两次有效读数的接口能力不同，应先排查读数可靠性。

BD 第一次实机 A5070085，E 左 00000400。Hs243::handoff 两读预检的合并标志非零且不等于 0x100，提前返回 7。未准备组合采样、未发布设备、未调用原生复位。E 左为 u.bank.fsr，局部 p.flags 未写入本次报文，不能据此推断是哪一项预检失败。见 private/d243-work/photo-bd-checked.json。后续应记录交接预检原始标志，并保留原有拒绝条件和通过后的 BD 读取。

## D243 BE 交接预检拒绝原因

BE 只在 A 行右字为 A507 开头时替换 E 行左字。原来存放的是 bank FSR，旧照片中的 00000400 不代表设备地址异常。预检通过并发布设备时 E 行继续使用 BD 的组合 PHY 格式。其他阶段保持原样。

- BE 后三位十六进制数是变化掩码。位 0–11 对应 DCFG、DCTL、DEVTEN、DSTS、DALEPENA、DEPCMD0、DEPCMD1、GEVNTADRLO0、GEVNTADRHI0、GEVNTSIZ0、GEVNTCOUNT0、GCTL。
- 最后三位是 Preflight172 两次采样的累计标志。位 0–10 依次表示全一读数、两次不一致、未满足停机条件、端点已使能、EP0 OUT 命令活动、EP0 IN 命令活动、事件大小或计数非零、控制器角色不符、事件地址非零、设备事件已使能、设备地址非零。
- read154.py 在 handoff_preflight 中报告 flags、reasons 和 changed_registers。变化掩码只表明哪一项读数不同，无法还原变化方向或两次读取之间的完整过程。
- 收集标志复用原来的两次读取。仅 0x100 继续执行原有的受限清理。其他非零组合仍返回 7。BE 无法追溯 BD 旧报文中未保存的信息。

主机模拟 BE020112 为 DEPCMD0 改变、EP0 OUT 命令活动和事件地址非零。该值来自测试，不是手机实测结果。

## BE 实机结果及原厂驱动对照

本轮二维码 A5031385、BDC16C16，见 private/d243-work/photo-be.json。预检通过，沿用 BD 格式。两组 C16 均指向 Gen2 硬件能力、USB3 模式开启、DP 模式关闭、公共软件复位及 PCS 软件复位置位、公共 SW_PWRDN 位为零。USB3 和 DP 的复位选择均为硬件控制，软件请求位不代表硬件复位线的实际电平。原生复位返回超时，DCTL 位 30 仍为 1。上次 BD 的第 7 阶段拒绝这轮没有复现，无法追溯旧标志。

### 只读静态分析

private/boot-input 中 boot_a.img、uefi_a.img 和 vendor_boot_a.img 均与该目录已有 SHA256SUMS 一致。原厂 vendor_boot_a.img 的 ramdisk 含 phy-msm-ssusb-qmp.ko（53,232 字节，SHA256 bac2b7a8b1d2b9306e863010b4585fe154097468083f6a3a52022c29429c2222）。其设备树匹配项与 private/live.dtb 的 /soc/ssphy@88e8000 一致。以下为该模块 .text 节相对位置，结合重定位、属性名和设备树偏移表得出。

| 位置 | 静态证据 |
|---|---|
| 0x5c–0x74 | msm_ssphy_qmp_probe 匹配 qcom,usb-ssphy-qmp-dp-combo 后将类型设为 2 |
| 0x36c–0x3c8，0x4f8–0x524 | 读入 qcom,qmp-phy-reg-offset 及 qcom,qmp-phy-init-seq。当前设备树初始化表共 166 对偏移和值 |
| 0xb2c–0xb8c | msm_ssphy_qmp_init 调用供电、时钟和电源状态转换函数。类型 2 的一个分支操作 global_phy_reset 和 phy_reset，受运行时标志约束 |
| 0xcd8–0xd50 | 类型 2 分支将公共与 PCS 供电控制写为 1，并将公共软件复位先置位再释放 |
| 0xd6c–0xe30 | 端口方向、模式及复位覆盖有分支，不能从静态指令推定这台设备每次的执行路径 |
| 0xe80–0xf2c | 有初始化表时逐项配置，随后清除 PCS 软件复位，设置启动位并轮询 PHYSTATUS 位 6 等待清零 |

本次 C16 与上述 SS 初始化完成时的预期状态不同。尚未确认当前 HS 路径是否依赖 SS 初始化，亦未确认 UEFI 在交接前是否关闭过 SS。原厂 UEFI 模块索引 private/boot-input/modules.tsv 中 UsbConfigDxe 和 UsbfnDwc3Dxe 含相关时钟、PHY 和控制器复位线索，目前未还原完整 UEFI 调用顺序。下一步优先对照启动与退出路径，避免把 Android 的初始化直接套用到固件交接。

## BF 原厂 USB 设备模式交接

原厂两个 EFI 驱动的初始化、复位和退出路径已完成静态对照。BF 增加 USB 参考时钟、HS 和已运行 SS 的交接、公共寄存器配置、复位成功后的板级收尾与 BF/C0/C1 读数。详见 [BF 测试及原厂对照](D243-stock-usb.md)。BF 的实测结果见下文。

## 2026-12-15 · BF 真机更正与 C2

BF 已刷入一次。用户确认平板自动重启，手动进入 Fastboot。此轮不计入自动返回样本。A 槽重试次数在手动返回后为 0，刷前无同项读数。照片只覆盖发布前检查。C2 的实测结果见下文。[实测及新标记说明](D243-stock-usb.md)

## 2026-12-15 · C2 首次自动返回与 C3

恢复计数后，C2 单次启动，Mac 记录 0.481 秒断开、75.036 秒重新出现 Fastboot。用户确认无按键干预，A 槽剩余次数从 7 降至 6。照片显示倒计时剩 6 秒，原生 start 成功，四次采样均无客户端且控制器停机，末次配置未匹配 standardBringup。未观察到原生复位或 XNU USB 枚举。C3 在上级设备注册前提供配置，已完成本地验证。详见 [C2 实测及 C3 说明](D243-stock-usb.md)。

## 2026-12-15 · C3 实测与 C4

C3 标题记录原生复位成功和板级收尾成功，二维码仍是发布前画面。用户看到倒计时且确认自动返回 Fastboot。120 秒观察窗口未见重连，约 142.45 秒复查时已在线，确切时间未知。A 槽剩余次数依次为刷前 6、刷后 7、返回后 4，主机只发送一次重启命令。C4 增加现场读数，已本地验证，未写入设备。详见 [C3 记录与 C4 字段](D243-stock-usb.md)。
