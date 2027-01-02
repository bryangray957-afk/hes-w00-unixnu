# HES-W00 · D243 USB 设备模式测试

## BF 测试

用屏幕标题 **D243 BF** 确认版本。USB 数据线从启动前接到 Mac，测试期间保持同一端口和连接方式。BF 保留软件会话有效位，不检测真实拔插，不改变外部 VBUS 供电策略。这个版本仍是带倒计时的 RAM 诊断镜像。

- [BF 测试镜像](../private/d243-work/BF/hes-w00-d243-bf-debug-v4.img) 共 40,902,656 字节。[校验文件](../private/d243-work/BF/SHA256SUMS) 与镜像同目录。
- [BE 对照镜像](../private/d243-work/BE/hes-w00-d243-debug-v4.img) 和原 SHA256SUMS 已单独保存。上轮 BE 真机记录为 `A5031385 / BDC16C16`。
- BF 已完成一次实机启动，实测记录见下文。表格列出可能的读数。

先记录完整屏幕，尤其是 A 行右侧、E 行左侧、二维码和底部日志。保留 Mac 对应端口的设备变化。优先按下面的顺序区分故障。

| 屏幕 | 含义 |
|---|---|
| A 右 `A501…`、`A506…`、`A507…` | 交接前置条件、事件地址清理或预检失败。A507 的 E 左仍按 BE 解析 |
| A 右 `A502…`，E 左 `C0…` | 新的初始化检查或写后校验失败，未发布设备。查看解码结果中的 `stock_usb.operation` 和 `reason` |
| A 右 `A5030085`，E 左 `BFBFF000` | HS 路径发布前检查通过，还没有复位返回样本。若只短暂显示，等画面更新 |
| A 右 `A5031385` | 原生复位超时，DCTL 第 30 位仍为一。E 左两组值可判断哪些设置在超时后发生变化 |
| A 右 `A5030585`，E 左 `C1…` | Apple 复位调用返回成功，随后板级配置失败。驱动收到 I/O 错误 |
| A 右 `A5030585`，E 左 `BFBFFBFF` 或 `BFFFFFFF` | 原生复位成功，HS 或已运行的 SS 路径两次检查均通过。继续核对主机枚举、接口和数据收发 |

Mac 上出现新设备并带有预期接口，才有枚举证据。重新出现 Android Fastboot 只能说明设备回到了引导程序。两端收发还需单独验证。仅凭某个 BF 数值无法证明实际协商速率或数据传输。

### 本地校验与观察

从项目根目录执行。第一条只校验镜像。第二条只看 Mac 的 IORegistry，启动前将环境变量 `HES_SERIAL` 设为本机上目标设备当前 USB 序列号。第三条在拿到照片后解码。以下命令均不写设备。

```sh
(cd private/d243-work/BF && shasum -a 256 -c SHA256SUMS)
python3.14 hes/scripts/watch190.py --serial "$HES_SERIAL" --seconds 120 | tee private/d243-work/bf-usb.jsonl
uv run --with pillow --with zxing-cpp python hes/scripts/read154.py --image "$PHOTO"
```

## 移植范围

目标是现有 XNU 启动流程中的 USB **设备模式**。控制器、USBDeviceFamily、AppleUSBDeviceMux 与中断处理继续用原有栈。BF 把固件交接缺失的寄存器配置放进板级驱动，不把 UEFI 的内存地址、事件环或端点所有权带进 XNU。

- [reason243.inc](display/reason243.inc) 在 Usb151 验证电源域、时钟、控制器 ID、停机和地址映射状态后检查 PIPE。仅允许已知的两种时钟组合。[hs243.h](usb/hs243.h) 保留两次预检和 BE 的变化掩码。只有稳定的单独 `0x100` 标志可以进入 Reset178 受限清理。
- [stock243.h](usb/stock243.h) 复核中继器、M31、EUD、USB3/DP 组合 PHY、两路参考时钟和寄存器窗口。上次 HS 实测 `B70B496B` 对应中继器 `0B`、M31 `496B`。BF 要求这个已启动状态。两路 USB 时钟只补缺失的使能位，若有变动等待 1500 微秒。不会写 UFS 时钟。
- 在 PIPE 停钟且组合 PHY 保持上轮复位状态时，选择 USB 2.0 HS。若固件交来已经启动、供电和复位状态符合检查、PIPE 运行且 DP 未占用的 USB 3 通道，则保留 SS。此处只检查 USB3 模式、复位、供电、PCS 启动和 lane 电源存在等状态，未独立验证连接器方向。两条路径都校验设备模式、会话和控制器停机状态。
- [HesXdci.cpp](usb/HesXdci.cpp) 由 AppleUSBXDCI 发起一次原生复位。仅首次成功返回且仍停机、端点和事件未启用时执行 Usbfn 的板级收尾。若硬件在复位后置 USB2 SUSPHY，允许它保留至清除步骤。超时只采样，不重试、不改写返回结果。重复复位不重放收尾，样本记为 `009`。
- 尚未实现共享 USB3/DP PHY 从断电状态冷启动、Type-C 方向切换和外接 redriver 控制。没有原厂电源投票、通道归属和转接芯片配置的运行时证明，不能仅用 Android 的 166 对配置替代。无主机角色、OTG 自动切换、充电协商或热插拔验证。SMMU 的运行时所有者仍未确认，未新增 DMA 路由。完整枚举和双向传输均待实机验证。

## 固件证据

下列地址为 HES-W00 本地 EFI 模块 RVA。复现入口为 [test-stock-usb243.py](scripts/test-stock-usb243.py)，它校验原厂卷内模块哈希、已知调用点和事件组。使用原厂指令在模拟地址空间分别回放强制 HS、SS 初始化失败回退、SS 成功和复位后配置。对每组输入逐次比较寄存器偏移和值，两次等待单独比较。PHY 初始化返回值由模拟器提供。回放不包括供电、模拟电路、USB 协议或物理时钟。

| 原厂位置 | 已核对的行为 |
|---|---|
| UsbConfigDxe `38f8`、`66dc–6794` | 先调用 InitCommon，设备模式再调用 InitDevice。核心基址为 `0x0a600000` |
| `3f30–3f78`、`6888–6a84` | 读取 `EnableHighSpeedOnlyForPri`。检查运行状态，准备供电、时钟和复位，调用 HS 初始化。硬件已运行时存在跳过分支 |
| `a498–a4c4` | USB3、USB2 时钟分别位于 `0x1fd504c`、`0x1fd505c` 的位 0。与 tcsrcc-canoe.ko 和 live.dtb 的时钟 3、2 相符。UFS 位于 `0x1fd5054` |
| `6364–6438`、`a058–a134` | 非仿真分支检查 EUD，复位并配置 HS PHY，使用板级 hs_phy_cfg，释放 POR 和覆盖。BF 复用已就绪状态 |
| `643c–6528`、`a30c–a434` | SS 复位后按方向和 ss_phy_cfg 初始化，释放公共及 PCS 软件复位，启动两位，轮询 PHYSTATUS。无法从静态代码确定此前每次实际走了哪条路径 |
| `6a88–6af4`、`6bb8–6bf4` | 强制 HS 或 SS 初始化失败时，`+f8808` 置位 8，等待 100 微秒，依次置位 0、3，清位 9，等待 100 微秒，清位 8。CLK_DIS 期间 BF 避免访问 DWC3。SS 成功则在 `+c2c0` 清位 18、置位 27 |
| `6af8–6b9c`、`664c–6658` | `+f8828` 置位 1，GCTL 置位 0，PIPECTL 置位 10、27。`+d010` 的两段字节设为 5 和 6。GUCTL1 置位 24、31，位 23–21 写 3。USB2 PHYCFG 位 8 先清后置 |
| UsbfnDwc3Dxe `388c–38c8`、`a7ec–a864` | 发起 DCTL 位 30 复位，轮询参数 500000 微秒，每轮延时 10 微秒。BF 沿用 Apple 的原生超时策略。此前原生约 100 毫秒返回，BB 在返回约 2.8 秒后仍读到置位 |
| `38cc–39bc`、`3ba4–3c90` | 成功后调整 DCTL、GSBUSCFG0/1、GUSB2PHYCFG、GUSB3PIPECTL、GCTL 与 DCFG。BF 按所选路径设速率。事件、端点、RunStop 由 XDCI 负责 |
| 两模块的退出回调 | 两者均注册 ExitBootServices 组。Usbfn 的 `1c50 → 5fd8` 在已连接时进入断开路径，`4cd4–4d68` 清 RunStop、等 DSTS 停机、清理资源。UsbConfig 的 `1c2c → 4c3c` 关闭事件、调用可选回调并释放对象。另有独立的 ResetNotification `1adc → 4d2c` 和 EnterLpm `6e74`。无法凭 `C16` 证明某个退出回调关闭了 SS |

### 二维码定义

[read154.py](scripts/read154.py) 将 BF/C0/C1 解析到 `stock_usb`。BF 后两组三位十六进制数分别为发布前和首次复位调用后的状态。位 11 表示样本有效，位 10 表示已运行的 SS 路径。位 0 到 9 分别确认时钟选择、wrapper 位 1、GCTL 位 0、PIPE 控制、链路字段、USB2 PHY 控制、GUCTL1、会话、速度选择和参考时钟。USB2 PHY 位 8 在成功收尾后期望为零，超时样本仍按复位前配置比较。缺样或重复调用单独解码。

C0、C1 后的字节是步骤号，再一位十六进制数为原因，其余 12 位为附加信息。若进入 CLK_DIS 后失去控制权，驱动停止继续写入并拒绝发布。此时可能需要重启才能恢复。

### 复现主机检查

```sh
/usr/bin/python3 hes/scripts/test-stock-usb243.py
bash hes/scripts/verify-usb243.sh
```

第一项需要本地原厂模块和 Unicorn，第二项针对当前 D243 构建目录，现为 C4。已验证 20 组指令回放、10 组原生复位回调、26 组启动回放、2048 组 BF 字段组合，以及最终链接内核中的两份 11 项寄存器表。旧版 BE 原照片用新解码器重读，JSON 与原记录一致。旧版 BF 日志位于 [原厂回放](../private/d243-work/stock-replay-bf.log) 和 [主机回归](../private/d243-work/verify-bf.log)。

## 2026-12-15 · BF 实测与手动返回

同一台 HES-W00，A 槽。Fastboot 不支持预读 super，boot_a 实际发送和写入均为 OKAY，重启 OKAY。只写入一次。Mac 在 0.39 秒观察到断开，120 秒观察窗内未见同端口重新枚举。用户确认平板自动重启，之后手动进 Fastboot。稍后检查确认同一设备、同一端口、活动槽 a。不能把这次手动操作计入自动返回时间。

照片 `A5030085 / BFBFF000 / 8000800F` 对应发布前画面。USB 2.0 十项校验通过。这个画面在 `hes_publish_dwc3` 调用前绘制，缓存的 15 秒不会自行变化。缺少后续照片或运行日志，无法确认是否执行了正常的 15 秒倒计时、是否调用系统复位、原生复位结果或异常重启位置。

本轮刷写前没有采集 A 槽重试次数。手动返回后两次复核均为 0，successful 和 unbootable 均为 no。没有执行清计数或切槽。不能据此认定 BF 消耗了多少次重试，或将计数状态判定为重启原因。下次启动前用 `python3.14 hes/scripts/precheck243.py --serial "$HES_SERIAL"` 只读复查，计数为 0 返回状态码 2。该工具仅调用 devices 和 getvar。

[实机二维码](../private/d243-work/bf-trial-67unm89q/photo-c2-reader.json) · [Fastboot 日志](../private/d243-work/bf-trial-67unm89q/fastboot.log) · [USB 观察](../private/d243-work/bf-trial-67unm89q/usb.jsonl) · [手动返回说明](../private/d243-work/bf-trial-67unm89q/manual-fastboot.json) · [槽位复核](../private/d243-work/bf-trial-67unm89q/slot-recheck.json)

### 2026-12-15 · BF 测试后恢复计数

在用户手动进入的 Fastboot 中核对了序列号、机型和 A 槽。KBL 三次清除均返回 `KBL-owned errorcount cleared and verified`。清除前后 A 槽重试次数均为 0。连续切到 B 槽再切回 A 槽，两条命令均成功，随后两次回读均为 A 槽、剩余 7 次。期间未刷写或重启，自动返回 Fastboot 仍待验证。见[计数恢复日志](../private/d243-work/bf-refresh-qt1eopuu/counter.jsonl)。

## D243 C2 · 启动阶段标记

[C2 镜像](../private/d243-work/C2/hes-w00-d243-c2-debug-v4.img) 已完成一次实机测试。保留 BF 的 USB 时钟、PHY、控制器配置和原倒计时策略。发布前二维码中 E 左低 12 位改用 `00A`。照片需要包含标题右侧的两排十六进制数字，数字独立累积，不要求连续。二维码只记录画面生成时刻，标题可以继续更新。若条件允许，录下从标题出现到重启的一段视频更容易辨认最后的状态。

| 标记 | 代表已执行到的位置 |
|---|---|
| 01、02、03 | 即将发布设备、服务初始化完成、开始检查控制器映射 |
| 04、05、06、07 | 注册服务前、注册返回、即将启动子驱动、即将调用 AppleUSBXDCI 的 start |
| 08、09 | 进入复位回调、原生复位调用返回 |
| 0A、0B、0C、0D | 超时、原生成功、板级收尾成功、原生其他错误或板级收尾失败 |
| 0E、0F、10 | Apple 启动调用返回、设备发布函数返回、注册表检查结束 |
| 11、12 | 开始 15 秒倒计时、倒计时到最后一秒 |
| 13 | 重启原因已写入且读回成功，即将请求系统复位。该标记可能只短暂可见 |
| 14 | 倒计时或重启函数返回，查看错误码。单凭 14 无法判断具体原因 |

没有 13 的照片不能排除正常复位。若 13 出现，仍需用 Mac 端日志和是否手动介入来判定 Fastboot 自动返回。C2 的实测结果见下文。

## 2026-12-15 · C2 实测

只写入一次 `boot_a` 并重启一次。用户确认全程未按键，设备自动返回 Fastboot。写入前后 A 槽均剩 7 次，返回后两次回读均为 6。一次成功返回还不足以确定 BF 重启的原因。

- Mac 记录启动前接口为 Fastboot 和 KBL ADB。重启后 0.481 秒断开，75.036 秒同一端口再次出现 Fastboot，75.798 秒完成同一序列号和槽位复核。离线期间未观察到 XNU 的 USB 接口。
- 照片上有 `01–07`、`0E–11`，倒计时剩 6 秒。二维码通过 CRC 校验。A 右 `A5030085`、E 左 `BFBFF000` 表示 HS 路径发布前的读回检查通过，尚未记录原生复位。B 左 `A4C812C7` 表示原生 start 成功返回。
- C 行为 `E3820820 93939393`。0、100、1000、3000 毫秒四次均已注册且匹配，客户端数为零，控制器停机，EP0 掩码为零。末次 ConfigurationType 为其他字符串。100 毫秒未调用 makeUsable，未观察到原生电源、IRQ 请求或复位回调。该帧无法确定最初的配置字符串或原有配置补写是否被跳过。

[照片解码](../private/d243-work/c2-trial-z5ysq_x2/photo.json) · [USB 端口记录](../private/d243-work/c2-trial-z5ysq_x2/usb.jsonl) · [写入和重启记录](../private/d243-work/c2-trial-z5ysq_x2/trial.jsonl) · [人工确认与结果](../private/d243-work/c2-trial-z5ysq_x2/result.json)

## D243 C3 · 在注册前提供 USB 配置

本地 C2 内核的 IOUSBDeviceFamily 中，`IOUSBDeviceController::start` 在 +0x1F0 调用 `prepareDefaults`。该函数在 +0xAC 处准备写入 `ConfigurationType=unknownHardware`，随后检查启动参数。没有相应参数时，+0xF90 至 +0xFF4 通过 gIOServicePlane 查询提供者的 `configuration-string`，按 OSData 取字节并回到 +0xDE0 设置控制器的 ConfigurationType。打包的 Configuration-standardBringup 要求该属性为 `standardBringup`。旧版只在原生 start 返回且注册、匹配、失活三个位全为零时才尝试补写，存在错过匹配的可能。

C3 在上级设备挂接之前设置含末尾零字节的 `standardBringup`，回读校验类型、长度和内容，失败时在资源准备阶段退出。保留原有的有条件补写、客户端检查、供电请求条件、USB 复位、倒计时和重启逻辑。不会强制开启端点。

原生 start 已成功且没有记录复位时，E 左 BF 记录低 12 位的 `400–7FF` 用于保存配置。读图工具输出 `stock_usb.configuration_at_publish`，记录原生 start 返回后、补写前的配置与服务状态，以及补写尝试、返回值和读回结果。复位采样、失败记录和发布前的 `00A` 仍优先保留。若进入复位回调，则检查标题的 `08`、`09` 及 `0A–0D` 和 A、E 两行。

[C3 镜像](../private/d243-work/C3/hes-w00-d243-c3-debug-v4.img) · [SHA-256](../private/d243-work/C3/SHA256SUMS) · [主机验证](../private/d243-work/C3/verify-c3.log) · [原厂 USB 回放](../private/d243-work/C3/stock-replay.log)。本地构建通过，已在平板上测试一轮。

## 2026-12-15 · C3 实测

用户确认自动返回 Fastboot，倒计时期间没有观察到其他变化。主机只发出一次 `flash boot_a` 和一次 `reboot`。Fastboot 预读 super 返回 unknown command，boot_a 发送、写入和重启均为 OKAY。写入前 A 槽剩 6 次，写入后回读为 7 次，因计数变化脚本暂停。重新确认同一设备和槽位后只执行重启，没有重复写入或切槽。

- 从重启命令开始计时，0.420 秒断开，前 120.056 秒未见同一端口重新枚举。约 142.45 秒复查时同一台设备已在 Fastboot。未测得准确重连时刻。两次复查均为 A 槽剩余 4 次。重试读数相差 3，原因不明，无法反推出实际重启次数。
- 照片的标题标记为 `01–09、0B、0C、0E`。结合发布前 E 左 `BFBFF00A`，确认 HS UTMI 交接，原生 USB 控制器复位返回成功，板级收尾成功，AppleUSBXDCI 的 start 调用已返回。0E 不编码 start 返回的布尔值。0C 出现在复位后的第二次采样之前。
- 二维码校验通过，对应发布前存留的画面。此时显示的 15 秒无法证明倒计时已开始。没有后续二维码，无法直接核实配置值、客户端、复位后读回结果、中断启用或端点 0 状态。主机未观察到 XNU 的 USB 设备枚举或数据传输。

[照片读数](../private/d243-work/c3-trial-uNjmGTH7/photo.json) · [写入与启动](../private/d243-work/c3-trial-uNjmGTH7/trial.jsonl) · [主机端口记录](../private/d243-work/c3-trial-uNjmGTH7/usb.jsonl) · [返回后只读复查](../private/d243-work/c3-trial-uNjmGTH7/followup.jsonl) · [实测摘要](../private/d243-work/c3-trial-uNjmGTH7/result.json)

## D243 C4 · 在原有阶段标记下显示实测读数

保留 C3 的 USB 配置和重启策略。标题下方新增一行，每格由一个字母和四位十六进制数组成。每格首次记录后保留至本次诊断结束。各格来自不同采样时点，未出现的格子表示没有读数。全部复用现有采样，没有增加硬件寄存器读写。

| 格子 | 采样内容 |
|---|---|
| P | 控制器配置、补写结果、调用发布逻辑前后的服务状态 |
| C | 约 100 毫秒，电源请求判断之前，记录配置类别、服务状态和客户端 |
| S | 首次原生复位和板级收尾成功后的读回检查。S0BFF 表示 HS 十项读回通过，S0FFF 表示继承 SS 路径的十项读回通过 |
| D、E | 约 1 秒和 3 秒时的客户端、100 毫秒电源请求结果、运行与停机位和 EP0 掩码 |
| F | 约 3 秒时累计的中断注册、启用、回调、注销及事件缓冲区和 EP0 标志 |

用 [live243.py](scripts/live243.py) 按可见格子解码。以下为模拟输入，空白格省略。二维码仍由 read154.py 单独解码。

```sh
python3.14 hes/scripts/live243.py P35C2 C032E S0BFF DAE93 EAEEB F3831
```

[C4 镜像](../private/d243-work/C4/hes-w00-d243-c4-debug-v4.img) · [SHA-256](../private/d243-work/C4/SHA256SUMS) · [主机验证](../private/d243-work/C4/verify-c4.log) · [原厂回放](../private/d243-work/C4/stock-replay.log)。已完成一轮实机测试。


## 2026-12-15 · C4 首次实测

Fastboot 预读 super 返回 unknown command，boot_a 发送、写入和重启均成功。主机只写入一次、重启一次。A 槽剩余次数依次为写入前 4、写入后 7、返回后 6。0.412 秒断开，71.600 秒同端口出现 Fastboot，72.366 秒完成同一设备与槽位检查。用户看到倒计时并确认自动返回，未注意到金色字段。期间 Mac 未记录到 XNU USB 设备。

[写入与启动](../private/d243-work/c4-trial-Aejtq4wh/trial.jsonl) · [USB 记录](../private/d243-work/c4-trial-Aejtq4wh/usb.jsonl) · [槽位复核](../private/d243-work/c4-trial-Aejtq4wh/recheck.json) · [本地模拟画面](../private/d243-work/c4-trial-Aejtq4wh/layout.png)

模拟画面使用测试值。六个字段位于标题和 A 行之间，纵坐标 482–526。本地使用相同绘制函数模拟 15 次刷新后仍能读到全部六格。屏幕计时逻辑不依赖发布成功。未通过预检或未进入发布流程时也可以显示倒计时，P/C/D/E/F 依赖子驱动 start 返回成功，S 依赖首次复位及收尾成功。仅凭倒计时和重连耗时不能确认本轮经过哪条路径。

## D243 C5 · 早期退出时的屏幕提示

C5 仅更改显示和主机解码。标题下新增五个十六进制字段，在屏幕刷新时更新。原有六格预先显示字母，只有采样成功写入后才有四位数。空格表示没有读数，不能按零处理。拍照时尽量同时保留标题、短状态码、六个长字段和二维码。

| 字段 | 读法 |
|---|---|
| S | USB 探测状态，37 是进入交接检查的条件之一 |
| P | 00 无有效读数，30 仅 PIPE 停钟，31 PHY 标志异常，32 时钟选择标志异常，33 检查的时钟均运行 |
| B | 0 未记录，1 前提未满足，2 板级准备失败，3 已准备，6 事件地址清理失败，7 预检标志异常 |
| D | 设备发布阶段，0 尚未记录返回值，F 已完成子驱动挂接检查。结合 K 判断原生启动结果 |
| K | 0 未记录调用，1 已进入，3 返回失败，7 返回成功 |

[模拟未通过预检的画面](../private/d243-work/C5/preview.png)使用测试值，不代表 C4 实测。可用以下命令解码，若后面还有完整的长字段则继续追加。不要加入空白格的单个字母。

```sh
python3.14 hes/scripts/live243.py S37 P30 B7 D0 K0
```

[C5 镜像](../private/d243-work/C5/hes-w00-d243-c5-debug-v4.img) · [校验值](../private/d243-work/C5/SHA256SUMS) · [主机验证](../private/d243-work/C5/verify-c5.log) · [原厂回放](../private/d243-work/C5/stock-replay.log)。

### 2026-12-15 · C5 首次实测

主机仅写入一次 boot_a 并发送一次重启。预读 super 返回 unknown command，boot_a 发送、写入及重启均 OKAY。A 槽刷前为 6，刷后启动前为 7。Mac 于 0.411 秒断开，180.038 秒内同一端口未记录重新枚举。用户确认 D、E、F 一直只有字母，随后设备自动重启。

- 二维码 E 左为 BFBFF00A，短行 S37 P30 B3 D0 K0 属于发布前画面，仍未反映最新状态。标题阶段和长字段分别独立更新。
- P35C2 表明原生 start 已成功返回，注册和匹配已完成，读到 standardBringup 且未补写。C032E 表明 100 毫秒观察到两个客户端，至少一个活动并匹配，控制器未打开。S0BFF 表明首次原生复位及板级收尾成功，HS 路径十项读回通过。
- 缺少 1 秒及 3 秒采样结果。无法判定是电源请求、异步处理或其他原因导致重启。后续应优先区分 100 毫秒电源请求是否返回、首个非零电源回调是否返回、1 秒客户端扫描是否完成，避免重复同一测试。

[照片二维码](../private/d243-work/c5-trial-7vz_v2uv/photo.json) · [标题解码](../private/d243-work/c5-trial-7vz_v2uv/live.json) · [USB 记录](../private/d243-work/c5-trial-7vz_v2uv/usb.jsonl) · [测试日志](../private/d243-work/c5-trial-7vz_v2uv/trial.jsonl) · [复核](../private/d243-work/c5-trial-7vz_v2uv/recheck.json)

用户随后确认手动进入 Fastboot，不能计作自动返回。Mac 同序列号、A 槽，返回后两轮只读复核均为 0，successful 和 unbootable 均为 no。主机只发出一次 reboot，剩余次数从 7 到 0 无法单独证明具体启动次数。未清计数、切槽或再次重启。[手动返回复核](../private/d243-work/c5-trial-7vz_v2uv/manual-fastboot.json)

## D243 C6 · 电源请求至 1 秒采样

保留 C5 的 USB 控制器配置和时序参数。标题右侧增加第三行，按固定位置点亮，保留原有的前两行和长字段。回调与观察线程可以并发执行。各格只表示代码到达过该位置，不能用排列顺序推断实际调用顺序。下列值均为十六进制。

| 标记 | 观察点 |
|---|---|
| 15 | 已通过请求条件检查，即将调用 makeUsable |
| 16、17、18 | 分别表示请求返回成功、返回错误、本轮跳过调用。三者只出现一种。请求返回成功不能证明供电完成 |
| 19、1A | 首个非零 setPowerState 回调进入和返回。1A 不代表返回值成功 |
| 1B | 100 毫秒观察步骤结束，下一步进入 900 毫秒等待 |
| 1C | 等待已返回，即将查询服务状态 |
| 1D | 服务状态读取和客户端扫描函数已返回，扫描结果是否有效见长字段 |
| 1E | 配置检查结束，准备判断是否可以读取寄存器。D 格数字出现时，1 秒观察结果才可用 |

使用 [live243.py](scripts/live243.py) 时可追加第三行中清楚可见的标记，例如模拟输入 `python3.14 hes/scripts/live243.py S37 P30 B3 D0 K0 P35C2 C032E S0BFF 15 16 19 1B`。没有拍到某标记不能直接断定该函数挂起。

C5 手动回到 Fastboot 后，A 槽重试次数为 0。KBL 确认清除错误计数后仍为 0，切到 B 再切回 A 后复查为 7。设备留在 Fastboot，未重启，未刷入 C6。[本地计数日志](../private/d243-work/c5-refresh-j41v688s/counter.jsonl)

[C6 诊断镜像](../private/d243-work/C6/hes-w00-d243-c6-debug-v4.img) 已通过主机验证、内核内容比对和 SHA-256 校验，尚未实机验证。[校验文件](../private/d243-work/C6/SHA256SUMS) · [验证日志](../private/d243-work/C6/verify-c6.log)

### C6 实测 · 手动返回 Fastboot

主机写入 boot_a 成功，发出一次重启。0.41 秒断开，125.04 秒首次重新看到设备，125.80 秒确认 Fastboot。用户确认手动进入。期间主机未观察到 XNU USB 枚举。A 槽写入后剩 7 次，返回和复查均为 0。未再次清计数或切槽。

录像第 8 秒的二维码仍为发布前快照，E 行 BFBFF00A 8000800F。独立字段 P35C2 C032E S0BFF 与 C5 一致。标题第三行可见 15 16 19 1B。makeUsable 返回成功，首次非零电源回调进入，100 毫秒观察结束。没有看到 1A、1C–1E 或 D/E/F 的数值。两条路径并发，录像时间不能代替内核时间。下一步应区分回调内的复位收尾、观察线程唤醒与显示更新停止，单帧无法确认死锁。

[二维码](../private/d243-work/c6-trial-ynn6jtE1/photo.json) · [标题](../private/d243-work/c6-trial-ynn6jtE1/live.json) · [USB](../private/d243-work/c6-trial-ynn6jtE1/usb.jsonl) · [测试](../private/d243-work/c6-trial-ynn6jtE1/trial.jsonl) · [复查](../private/d243-work/c6-trial-ynn6jtE1/recheck.json)

### C7 · 复位收尾与中断注册

新增两排浅黄色标记，位于 C7 字样与青色标记之间。[全亮布局示例](../private/d243-work/C7/preview.png) 只用于辨认位置，包含互斥状态。拍摄时应保留左侧标题及右侧三行。每格只记录至少一次到达，不表示各事件属于同一回调，也不能用格子顺序推断执行顺序。

| 标记 | 到达位置 |
|---|---|
| 1F | 首次控制器复位已执行完计时收尾，结果另看 0A、0B、0C、0D 和 S 格 |
| 20 | 已进入中断注册，尚未检查参数 |
| 21 | 中断注册成功，即将返回。未证明中断已启用或投递 |
| 22 | 注销已移除所有者并记录电源状态 |
| 23 | 注销清理已结束，即将释放 busy 标记。即使屏蔽失败也可能出现 |
| 24 | 观察线程即将等待 900 毫秒，等待返回看 1C |
| 25 | 已进入非零电源状态的 powerStateDidChangeTo |
| 26 | 注销路径已通过 readers 等待，位于 22 和 23 两处代码之间 |

示例输入为 `python3.14 hes/scripts/live243.py 1F 20 21 24 15 16 19 1B`。缺失标记不等同于代码未执行。新增标记使用已有显示函数，未增加控制器读写或调整等待参数。画面绘制有开销，实测时序可能变化。

[C7 诊断镜像](../private/d243-work/C7/hes-w00-d243-c7-debug-v4.img) 已通过[主机验证](../private/d243-work/C7/verify-c7.log)、内核内容比对及 [SHA-256 校验](../private/d243-work/C7/SHA256SUMS)。尚未刷入。C6 测试后已清除 KBL 错误计数，切换 B 再切回 A，复查剩余 7 次，保持 Fastboot。[计数日志](../private/d243-work/c6-refresh-9ghgg1br/counter.jsonl)

### C7 实测 · 主机记录

主机向 boot_a 写入一次 C7，发送和写入均成功，复查 A 槽剩余 7 次。仅发出一次重启命令。0.413 秒断开，106.824 秒首次重新识别设备，107.583 秒确认同一台 HES-W00 在 Fastboot。返回和随后复查均为 A 槽剩余 0 次。期间未观察到 XNU USB 枚举。仅凭主机记录无法判断设备实际重启次数或是否手动返回。

[测试日志](../private/d243-work/c7-trial-mfG5cgsi/trial.jsonl) · [USB 记录](../private/d243-work/c7-trial-mfG5cgsi/usb.jsonl) · [复查](../private/d243-work/c7-trial-mfG5cgsi/recheck.json)

用户确认本轮手动返回 Fastboot。二维码解码结果与 C6 逐字段一致。短状态与长字段仍为 `S37 P30 B3 D0 K0 P35C2 C032E S0BFF`。C7 实拍可见 `15 16 19 1B 1F 20 21 22 23 24 26`。至少一次注册成功，至少一次注销通过了 readers 等待且执行至清理尾部。未确认中断曾投递，也不能断言注册、注销均发生在首次非零电源回调内。首次复位计时结束，观察线程到达 900 毫秒等待前。没有看到 1A、1C–1E 或 25。下一步优先核对首次注销发生时的电源状态、事件源是否释放及注册与注销的先后关系。未清计数，未追加重启。

[二维码解码](../private/d243-work/c7-trial-mfG5cgsi/photo.json) · [实拍标记](../private/d243-work/c7-trial-mfG5cgsi/live.json)

C7 手动返回后，按授权清除 KBL 错误计数，切到 B 再切回 A。复查 A 槽由 0 恢复到 7 次，保持 Fastboot，没有再次刷写或重启。[计数记录](../private/d243-work/c7-refresh-qf0avdoc/counter.jsonl)

### C8 · 首次中断注销

拍摄时保留标题和金色长字段行的最右端。顺序为 P、C、S、D、E、F、A、B。最后两格与下方白色 A、B 行分开解读。[布局示意](../private/d243-work/C8/preview.png) 使用模拟值，含互斥标记。

首次成功移除中断所有者后，先记录电源事件，再从已有软件记录中读取 A 和 B 的内容，然后绘制 22、A、B。每项为独立读取，回调可能并发。后续注销不补写或覆盖首轮。没有额外 USB 寄存器读写。

| 金色字段 | 从高位到低位 |
|---|---|
| A | 四个十六进制数字分别是观察阶段、首次注销时最近的电源标记、首次注册时最近的电源标记、IRQ 历史。历史位从低到高为启用、处理函数进入、返回、禁用 |
| B | 高 5 位为事件源历史，从位 11 到 15 依次为进入 free、free 触发注销、挂接工作循环、进入脱离路径、脱离路径触发注销。低 11 位为首次非零电源回调的级别、返回类别和期间活动，省略原重复事件位 |

例如模拟输入 `python3.14 hes/scripts/live243.py A5220 BE064` 表示观察阶段 5，两处最近的电源标记均为非零回调进入，未记录中断启用或投递。事件源曾挂接并进入脱离时的注销分支，首次非零请求级别 4，采样时尚未记录返回。阶段 5 覆盖请求处理后至 1 秒配置检查之间的区间。阶段 0 表示尚无阶段标记。单独的 free 或脱离标记不证明已完成释放，也不能证明注销异常。空白格无读数。

[C8 诊断镜像](../private/d243-work/C8/hes-w00-d243-c8-debug-v4.img) 通过[主机验证](../private/d243-work/C8/verify-c8.log)、内核比对和 [SHA-256 校验](../private/d243-work/C8/SHA256SUMS)。尚未刷入实测。

### C8 实测 · 手动返回 Fastboot

写入 boot_a 一次，主机重启一次。0.418 秒断开，110.156 秒重新看到 Android，110.902 秒确认 Fastboot。用户确认手动返回，A 槽从 7 次降为 0 次，复查一致。未见 XNU USB 枚举。未清计数或再次重启。

二维码解码与 C7 完全一致。新增金色字段为 `A4220 BE064`。阶段 4 包括请求前的采样和请求返回后的标记绘制，不能仅凭它判断 makeUsable 是否已返回。首次非零电源回调级别为 4，记录注册和注销时均未记录该回调返回。至注销采样点未见启用、中断进入、返回或禁用历史。事件源记录为 0x1C，已挂接且进入 setWorkLoop(nullptr) 中的注销分支，未见 free 分支。此分支先注销再调用父类脱离，不能据此判定后续工作循环脱离完成。下一步追踪谁发起 removeEventSource，以及是否属于工作循环销毁或初始化失败清理。

[二维码](../private/d243-work/c8-trial-w4zdWqXq/photo.json) · [实拍字段](../private/d243-work/c8-trial-w4zdWqXq/live.json) · [USB](../private/d243-work/c8-trial-w4zdWqXq/usb.jsonl) · [测试](../private/d243-work/c8-trial-w4zdWqXq/trial.jsonl) · [复查](../private/d243-work/c8-trial-w4zdWqXq/recheck.json)

C8 实测后经授权清除 KBL 错误计数，切 B 再回 A，复查 7 次。保持 Fastboot，无刷写及重启。[计数记录](../private/d243-work/c8-refresh-jd5twdzb/counter.jsonl)

### 原厂 USB 设备模式 · 复位后至 EP0 使能

本次继续逆向 HES-W00 本地原厂 UEFI 卷中的 UsbfnDwc3Dxe。已有的 [20 组回放](../private/d243-work/C9/stock-replay.log) 覆盖板级配置。新增 [原厂指令回放](scripts/test-stock-ep0243.py) 校验模块哈希及其在 volume1.fv 中的存在性，执行模块 RVA 3C9C 至 3EF8 之间的初始化代码及 8A7C、9058 两个子程序。覆盖两种 SUSPHY 初值、新分配与复用、分配失败、事件缓冲区数量不足、五个等待失败位置及两个端点初始化失败位置。[回放结果](../private/d243-work/C9/ep0.log)

| 原厂模块 RVA | 观察到的顺序 |
|---|---|
| 3C9C–3D08 | DEVTEN 写 1277，EP0 OUT 发 409，轮询命令活动位清零 |
| 3D0C–3D50、8A7C–8BC0 | 新建时申请 4096 字节并按 4096 对齐。按高地址、低地址、大小、计数的顺序写入第 0 组事件缓冲区。大小为 80001000，带 INTMASK。计数写 0 |
| 3D54–3ED4、9058–918C | 依次为 EP0 OUT、IN 写 401 和 402，每条命令后轮询。五次命令提交若发现 USB2 SUSPHY 置位，均在提交前临时清除，提交后恢复。传给等待例程的参数为 500000 微秒 |
| 3ED8–3EE4 | 两个方向初始化成功后 DALEPENA 写 3。在所测 18 个模拟失败路径上均未到达这次写入 |

复现命令为 `/usr/bin/python3 hes/scripts/test-stock-ep0243.py`。分配、清零、复制、MMIO、等待和端点软件对象初始化等外部服务在主机模拟。回放日志中的总线地址为合成值，不能用于设备。没有测试真实 DMA、IRQ 投递、SETUP 响应或数据传输。这个结果适用于所测 EFI 初始化路径，不能外推至原厂 Android 运行期或所有模式。GEVNTSIZ.INTMASK 与 XNU 的 enableInterrupt 观察点在不同层级。屏蔽中断的缓冲区仍可有事件，不能由此认定中断是故障原因，也不能直接替换 XNU 的所有权和内存映射。

### C9 · 对照原厂事件缓冲区及 EP0 状态

保留 C8 的观察点，新增读取已记录的调用点和快照。未增加硬件寄存器读写。首次注销时显示两排金色长字段，第一排 P C S D E F，第二排 A B 6 7 8 9。[模拟布局](../private/d243-work/C9/preview.png) 使用演示数字，位置标记包含互斥状态。

- 6、7 依次为首次匹配 removeEventSource 调用点相对偏移的高低 16 位。两格均有数据才合并。0 表示没有可解析记录。用与实机镜像配套的内核和 [resolve-loop243.py](scripts/resolve-loop243.py) 解析。最近符号只提供定位线索。
- 8、9 对应注册与注销时已有的快照，记录事件地址是否非零、屏蔽、设备事件使能、RunStop、软复位、停机、EP0 方向、OUT 命令状态、事件大小是否非零及两端是否启用。8 的高两位分别记录工作循环链销毁和显式移除，9 的高两位分别标识注销和注册快照有效。缺少 9 时不解读寄存器。
- 只对照两个采样点。事件缓冲区大小非零无法证明等于 4096，地址非零无法证明映射有效。注销时已清空也不能证明此前从未配置过。不会因某一位不同而改写硬件。

[C9 诊断镜像](../private/d243-work/C9/hes-w00-d243-c9-debug-v4.img) 已完成[主机验证](../private/d243-work/C9/verify-c9.log)、打包内核比对和 [SHA-256 校验](../private/d243-work/C9/SHA256SUMS)。尚未刷入。

### C9 实测 · 首次移除发生在事件处理器初始化内

写入 boot_a 成功，主机只发一次重启。0.421 秒断开，122.015 秒重新看到设备，122.774 秒确认 Fastboot。用户确认手动返回，A 槽由 7 降至 0，复查一致。未看到 XNU USB 枚举，未清计数或追加重启。

二维码解码与 C8 一致。第二排金色字段为 `A4220 BE064 6FEF6 7F360 88420 9C420`。偏移 `FEF6F360` 按有符号 32 位定位到本轮 AppleUSBXDCI 的 AppleUSBXDCIEventHandler::initWithParameters + 0x1C4。显式移除标记置位，未见整条工作循环链销毁标记。静态核对该调用点后的分支汇合到缓冲区申请路径，调用点后 +0xB8、+0x15C、+0x190 与现有内存描述符、DMA 命令创建及关联观察点对应。单凭本轮数据无法判断后续调用是否返回成功。

两次快照有效，低 12 位均为 420。控制器停机，事件地址和长度为零，未启用设备事件或 EP0，OUT 命令状态字段为 4。快照没有捕获一次具体命令的提交和完成，不能将 4 单独认定为本轮错误。注册与移除均早于上述缓冲区申请路径，因而无需据此强行启用中断或复制 EFI 的事件环。下一步应核对后续缓冲区分配、DMA 命令关联和分段结果。

[实拍解码](../private/d243-work/c9-trial-dh0UIM9D/live.json) · [调用点](../private/d243-work/c9-trial-dh0UIM9D/caller.json) · [二维码](../private/d243-work/c9-trial-dh0UIM9D/photo.json) · [USB](../private/d243-work/c9-trial-dh0UIM9D/usb.jsonl) · [测试](../private/d243-work/c9-trial-dh0UIM9D/trial.jsonl) · [复查](../private/d243-work/c9-trial-dh0UIM9D/recheck.json)

### CA · 移除事件源后的 DMA 进度

C9 手动返回后复查 A 槽为 0。此次只在主机构建。CA 将原短状态行换成固定位置的 15 个单字符，保留 C9 两排金色字段与右侧检查点。[模拟布局](../private/d243-work/CA/preview.png) 展示分段失败样例。观察点以 C9 实测移除调用点为基准。已逐一核对 CA 内核中的调用指令与所属函数。观察过程没有改变控制器配置、映射、DMA 参数或中断策略。

| 标记 | 已观察到的步骤 |
|---|---|
| 1 / 2 | 缓冲区申请失败 / 成功 |
| 3 / 4 / 5 | DMA 命令创建失败 / 创建成功且未显式传入 mapper / 创建成功且传入 mapper |
| 6 / 7 | 关联内存描述符返回成功 / 错误 |
| 8 | 进入 getBytesNoCopy，尚不能证明返回了有效指针 |
| 9 / A / B | 进入 genIOVMSegments / 返回成功 / 返回错误 |
| C / D / E | 进入工作循环的 addEventSource / 返回成功 / 返回错误 |
| F | 进入事件源的 enable，不能据此确认硬件已投递中断 |

首个 7 或 B 还会在 CA 下方显示对应字符和返回码低 16 位。示例解码为 `python3.14 hes/scripts/live243.py DMA24689B ERRB02BD`。单字符从左往右合并，前缀 DMA 与 ERR 只用于解码输入。两排金色字段可另外追加。标记为本次启动累计观察结果，多个实例或重试可能使不同分支同时出现。空白代表未记录。编号 4 也可能使用系统默认映射，不能据此判定 DMA 失效。错误低位不能唯一确定完整返回值。

[内核观察补丁](patches/xnu/hes-d243-live-dma.patch) · [主机回放](scripts/test-dma-live243.py) · [调用点核对](scripts/test-counter243.py)

[CA 诊断镜像](../private/d243-work/CA/hes-w00-d243-ca-debug-v4.img) 已通过[主机验证](../private/d243-work/CA/verify-ca.log)、内核比对和 [SHA-256 校验](../private/d243-work/CA/SHA256SUMS)。尚未刷入实测。

### CA 测试准备与计数恢复

C9 返回后已按用户要求自动恢复 A 槽计数，0 → 7，复查通过。[恢复记录](../private/d243-work/c9-refresh-av85b544/counter.jsonl)

[CA 单次测试](../private/d243-work/ca-trial-wzotMiNb/once.py) 在 180 秒观测期内确认原端口同一设备返回 Fastboot，读到 A 槽耗尽后调用 [refresh243.py](scripts/refresh243.py)。持有原测试锁，复核设备及计数，核验 KBL 清除结果，切 B 再回 A 并确认剩余 7 次。非零计数保持不变，超时不会后台继续操作。恢复函数不会刷写或重启。后续同设备测试沿用此流程。[模拟测试](scripts/test-refresh243.py)

### CA 实测 · 手动返回，计数自动恢复

写入 boot_a 成功，主机只发出一次重启。0.415 秒断开，115.358 秒重新连接，116.123 秒确认 Fastboot，未看到 XNU USB 枚举。用户确认手动返回。脚本检测到 A 槽计数为 0，自动执行 KBL 清除和 B → A，复查 7 次。未再次重启。

照片可见 `2 4 6 8 9 A C D F`，未见错误码。缓冲区申请、DMA 命令创建（未显式传 mapper）、描述符关联、生成分段、重新添加事件源均有成功记录，并进入 enable。不能据此断言控制器能实际访问 DMA 地址或 IRQ 已投递。二维码与 C9 一致。第二排按字形和内核调用点交叉核对为 `A4220 BE064 6FEF6 7F360 88820 9C820`，仍指向 initWithParameters + 0x1C4。首次注册和注销快照均为停机，EP0 OUT 状态字段从 C9 的 4 变为 8，未捕获对应命令的完成过程。两次早期快照均不能代表后续重新添加时的配置。下一步应核对重新注册、enableInterrupt 返回和实际中断投递。

[实拍字段](../private/d243-work/ca-trial-wzotMiNb/live.json) · [调用点](../private/d243-work/ca-trial-wzotMiNb/caller.json) · [USB](../private/d243-work/ca-trial-wzotMiNb/usb.jsonl) · [测试](../private/d243-work/ca-trial-wzotMiNb/trial.jsonl) · [自动恢复](../private/d243-work/ca-trial-wzotMiNb/counter.jsonl) · [复查](../private/d243-work/ca-trial-wzotMiNb/recheck.json)

### CB · 首次移除后的中断路径

保留 CA 的 DMA 行。第二排从左到右为 A、B、6、7、8、9、K 和最右端的青色或橙色单字符。[模拟布局](../private/d243-work/CB/preview.png) 只展示位置，含互斥标记。拍摄时要保留画面右边缘。

K 复用首次移除后重新注册时已有的寄存器快照。其低 12 位含义同 8、9，位 12 表示事件长度非零，位 13 表示 EP0 双向使能。只显示第一份有效重注册快照。没有增加 USB 寄存器读写。没有改变中断策略。首次绘制标记会增加执行时间，尤其在中断上下文中。

| K 右侧 | 首次移除后观察到的事件 |
|---|---|
| 1、2 | 进入注册、注册成功 |
| 3、4 | 进入控制器启用函数、对象或中断序号未通过检查 |
| 5、6 | 请求解除 SPI 165 屏蔽返回成功、返回失败 |
| 7 | 共享分发入口被调用。即使没有可用处理函数，也可能出现 |
| 8、9 | 即将调用 USB 处理函数、处理函数已返回 |
| A、B、C | 禁用时屏蔽成功、再次注销已移除所有者、再次解除屏蔽成功 |

单字符代表累计事件，不能假定都属于同一次请求。解码示例为 `python3.14 hes/scripts/live243.py DMA24689ACDF K30E7 IRQ1235789C`。只应录入可见标记。对照首次注册与重注册快照时，应区分缓冲区地址是否非零、大小是否非零、控制器是否仍停机及 EP0 方向状态。不能仅凭中断启用成功推断主机完成了枚举。

[CB 镜像](../private/d243-work/CB/hes-w00-d243-cb-debug-v4.img) 已通过[主机验证](../private/d243-work/CB/verify-cb.log)、打包内核比对及 [SHA-256 校验](../private/d243-work/CB/SHA256SUMS)。

### CB 实测 · 重新注册时控制器已运行

一次写入 boot_a，主机发出一次重启。0.419 秒断开，111.107 秒重新连接，111.858 秒确认 Fastboot。用户确认手动返回。未观察到 XNU 设备枚举。计数 7 → 0，脚本自动恢复并独立复查为 7，保持 Fastboot。

二维码解码与 CA 相同。首次注册和注销时仍为停机状态，调用点相同。新读数 `K30CF IRQ1235` 表示重新注册时控制器运行且未停机，事件地址和长度非零，设备事件使能寄存器非零，EP0 双向已启用，OUT 命令状态字段为 0。此时 GEVNTSIZ0.INTMASK 仍为 1。随后 SPI 165 解除屏蔽返回成功。没有看到共享入口及处理函数标记 7、8、9。两处屏蔽状态属于不同层级和采样点。无法断言 INTMASK 此后一直置位，或已有事件待处理。下一步应对照启用后的事件屏蔽位、事件计数和链路状态，避免依据早期快照直接改写寄存器。

[实拍记录](../private/d243-work/cb-trial-nhjsu4te/live.json) · [调用点](../private/d243-work/cb-trial-nhjsu4te/caller.json) · [USB](../private/d243-work/cb-trial-nhjsu4te/usb.jsonl) · [自动恢复](../private/d243-work/cb-trial-nhjsu4te/counter.jsonl) · [复查](../private/d243-work/cb-trial-nhjsu4te/recheck.json)

### CC · 观察线程延迟读取事件缓冲区

CB 的 AppleUSBXDCIEventHandler::enable 先调用 IOInterruptEventSource::enable，返回后才准备偏移 0x408 + 16 × index、参数 0x7fffffff 并经虚表 0xb48 调用。该顺序符合清除 INTMASK 的操作，实际效果待测。K 仍记录重注册瞬间。CC 将原来的 900 ms 睡眠分为 10、90、800 ms，在观察线程累计请求睡眠 110 和 200 ms 时分别读取一次。调度和绘制会增加延迟。两个时间点均相对观察线程，不能用于测量 IRQ 启用后的精确延时。

第二排 0、1 为早期状态和计数，2、3 为稍后状态和计数，替代旧版 6 至 9。状态位 15 表示读数有效，14 为 INTMASK，13 为长度非零，12 为运行，11 为停机，10 为计数寄存器最高位，9 为计数寄存器掩码 0x7fff0003 命中，8 为软复位，6 至 3 为链路原始值，2 至 0 为速度原始值。计数保留低 16 位。连续只读访问不构成原子快照，不确认或消费任何事件。

无效状态 1 至 6 分别表示未见解除 SPI 屏蔽成功、无所有者、无映射、核心 ID 不符、全一读数、所有者变化。此时计数留空。只有标签时无法判断该时刻的硬件状态。仅输入拍到的完整字段，示例为 `python3.14 hes/scripts/live243.py 0F003 10000 2B003 30004 K30CF IRQ1235`，示例数值为模拟数据。

[CC 镜像](../private/d243-work/CC/hes-w00-d243-cc-debug-v4.img) 已通过[主机验证](../private/d243-work/CC/verify-cc.log)、打包内核比对及 [SHA-256 校验](../private/d243-work/CC/SHA256SUMS)。[模拟标题](../private/d243-work/CC/preview.png) 用于核对位置。

### CC 实测及原厂事件处理对照

主机写入 boot_a 一次并发出一次重启，0.419 秒断开，120.602 秒重新发现 Android USB 设备，121.555 秒确认 Fastboot。用户手动返回。监测期间未发现 XNU USB 枚举。A 槽 7 → 0，自动恢复后复查为 7。没有追加刷写。

二维码解码结果与 CB 逐字节相同。照片可见 24、K30CF、IRQ1235，0 至 3 只有标签，无 1C。24 记录在第一次 10 ms 睡眠前。无法区分线程未恢复、寄存器读取未完成或显示未更新。不能据此报告零事件，也不能断定重注册后 INTMASK 始终置位。

[照片解码](../private/d243-work/cc-trial-_od8lkvq/photo.json) · [标题读数](../private/d243-work/cc-trial-_od8lkvq/live.json) · [USB](../private/d243-work/cc-trial-_od8lkvq/usb.jsonl) · [计数恢复](../private/d243-work/cc-trial-_od8lkvq/counter.jsonl) · [独立复查](../private/d243-work/cc-trial-_od8lkvq/recheck.json)

#### 原厂 UsbfnDwc3Dxe 事件消费路径

[原厂指令回放](scripts/test-stock-events243.py) 校验本地 EFI 模块 SHA-256 和卷内归属。执行 `/usr/bin/python3 hes/scripts/test-stock-events243.py` 可重现 [20 组事件测试](../private/d243-work/cc-trial-_od8lkvq/stock-replay.log)。从连接条件已满足的分支进入，模拟寄存器和事件内存，止于空队列、未运行分支或首次确认。无真实外设访问。

| 模块 RVA | 指令行为 |
|---|---|
| 6348–6384 | 读取 DCTL，位 31 为零时跳过处理。运行分支可调用 4E0C。另有 4C98–4CD0 循环检查计数并调用该函数 |
| 4E50–4E74、A198–A258 | 选择第 0 组，读取 C40C，提取位 15 至 2。零时直接退出该路径。非零时调用 BE3C 执行 DMB SY，再调用 A28C |
| A354–A3F0 | 读取事件字并推进环形游标。若事件字与 0xF01 按位与得到 0xC01，另读 8 字节。尾部容不下扩展数据时从首部读取 |
| A424–A44C | 再读 C40C，保留高 16 位，低 16 位写入消费的字节数 4 或 12 |

原厂这条路径可以通过轮询发现事件，且在此分支内没有等待 SPI 回调。不能推断原厂所有路径都禁用中断。当前移植版由 XDCI 管理队列，不能并行照搬 EFI 的游标推进和计数确认，否则可能消耗原生驱动尚未处理的事件。优先沿启用返回后的实际调用链核对屏蔽位写入和后续等待点。若再次采样，应把睡眠返回、首次 MMIO 之前和之后分开标记。

### CC 离线对照 · EP0 OUT 首次传输

[原厂启动传输回放](scripts/test-stock-start243.py) 从 HES-W00 UsbfnDwc3Dxe RVA 9B58 入口执行至返回，包含 9058 的命令提交和 A7EC 的等待循环。用合成 EP0 OUT 对象、TRB 地址和寄存器，替代 MMIO 与固件延时服务。DCTL.RunStop、USB2 SUSPHY 各取两种状态，提交后活动位连续置位的读取次数取 0、3、1000、1005，共 16 组。DSTS 与命令状态字段模拟为零，不代表真实电气状态。

| 条件 | 原厂 EFI | CC 的 AppleUSBXDCI |
|---|---|---|
| 命令前 | 9CC8 读取 DCTL。90AC 检查 SUSPHY，若置位则在提交前临时清除、提交后恢复 | 本次核对的 sendEndpointCommand 提交段未见同样的 PHY 操作。不能据此推断进入函数前 SUSPHY 的值 |
| 参数与顺序 | C800、C804、C808，DMB SY 后写 C80C | 相对全局页 808、804、800，DMB ISH 后写 80C，再执行 DMB ISH |
| 控制器运行 | 9D0C–9D3C 把运行位映射到命令位 8，写 0506。9DD4 跳过本函数内的同步等待。首次 SETUP 的上层仍等待，见下节 | startEp0Out 在 +60C 至 +624 传入端点 0、命令 6、参数 0、等待 1、命令位 8 为 0，组合为 0406 |
| 控制器停止 | 写 0406。9DF4 传 10000 微秒，最多执行 1001 次模拟延时，每次请求 10 微秒 | 此调用点未按运行位选择命令，不能推断停止时一定到达此处 |
| 等待 | 停止分支在 9E00 重新读状态。活动位持续置位但状态位 15 至 12 为零的模拟案例仍返回 0 | 设定 500 ms 截止时间，先最多 100 次 IODelay(10)，仍忙时再检查时间并 IOSleep(1)。实际返回时间受调度影响 |

[CC 链接核对](scripts/test-xdci-start243.py) 比对打包候选内核摘要，解析 QcomDwc3Xdci 虚表和转发跳转，检查调用参数、等待函数及指令，并单独模拟命令组合。正常路径上 EventHandler::enable 在中断源 enable 返回后，经槽 B48 调用 andReg，对 408 + 16 × index 与 7FFFFFFF 后写回。initDeviceController 完成事件处理器循环后经 B08 调用 startEp0Out，随后可能经 B20 提交命令。以上为代码路径，CC 照片仅证实 SPI 解除屏蔽成功，尚无上述写回或命令实际执行的证据。

判断时应优先区分中断源返回、INTMASK 写回、EP0 命令提交、活动位清除及电源回调返回。在没有确定阻塞点及事件所有权前，不将 0406 直接替换为 0506。命令位 8 和等待方式需成对考虑，且控制器运行时的 EFI 路径不等同于所有原厂启动场景。

复查命令为 `/usr/bin/python3 hes/scripts/test-stock-start243.py` 和 `/usr/bin/python3 hes/scripts/test-xdci-start243.py`。[对照日志](../private/d243-work/CC/compare-start.log) 同时包含此前的板级、EP0 初始化及事件回放。本轮未修改设备。

### CC 离线对照 · 首次 SETUP 与 RunStop 的先后顺序

**修正**　9B58 的返回方式只描述底层提交函数。初始 SETUP 的调用方 6E3C 在提交成功后另行等待。不能将 0506 概括为整个启动流程不等待。

[连接路径回放](scripts/test-stock-order243.py) 从原厂 UsbfnDwc3Dxe 的 6124 进入，在合成的连接条件下执行 616C → 3858 → 3EEC → 6A6C。6AA8 通过 161B0 的函数指针调用 6E3C。队列为空且有可用请求时，6E94 至 6ED8 准备端点 0、方向 OUT、类型 2、长度 8，6F04 调用 9B58。以下时间为传给等待函数的参数，单位为微秒，不是实测时长。

| 合成输入 | 首次命令 | 内层等待 | 上层等待 | 后续顺序 |
|---|---|---|---|---|
| RunStop=0，队列空 | 0406 | 10000 | 500000 | 请求入队，6194 置运行位 |
| RunStop=1，队列空 | 0506 | 无 | 500000 | 请求入队，6194 再次置运行位 |
| 队列已有请求 | 无新提交 | 无 | 无 | 返回后置运行位 |

6F2C 对 C80C 位 10 等待清零。模拟该次等待超时时，6F48 记录错误，6F58 仍调用入队，最终仍执行运行位写入。上层返回不能证明命令已完成。测试替代 MMIO、复位完成、板级服务、内存分配、请求队列、TRB 映射和等待服务，假设复位只清 CSRST 并保留输入的 RunStop。没有测量真机复位后的 RunStop 或 TRB 内容。

[CC 链接检查](scripts/test-xdci-start243.py) 新增对 initDeviceController 的核对。+D80 至 +DA4 通过 B50 的 setBitsInReg 设置 DCTL 位 31。+E54 至 +E60 读 DSTS 并检查位 22，仍停机时跳过正常启用路径。正常路径遍历四个事件处理器槽位，对非空项调用 enable，随后调用 startEp0Out。因而在原厂停止态模型与 CC 正常路径上，首次命令都能是 0406，主要差异在于控制器何时开始运行。

[六项离线回归日志](../private/d243-work/CC/compare-order.log) 包含 12 组连接路径用例。复查命令为 `/usr/bin/python3 hes/scripts/test-stock-order243.py` 和 `/usr/bin/python3 hes/scripts/test-xdci-start243.py`。下一次定位应先证明 CC 是否从事件启用返回、是否到达 EP0 OUT 命令写入，再决定是否有依据改变时序。此轮没有刷写或重启设备。

### CC 离线对照 · 首次 SETUP 提交前的分支与描述符

[原厂顺序回放](scripts/test-stock-order243.py) 已将上节模拟的 9454 映射替换为原厂指令，使用合成的单段数据缓冲区、空 TRB 环和请求对象。在全部 8 个进入提交函数的用例中，9B58 入口处的首个 TRB 数据地址均为 0x400000，长度 8，控制字 0x0823。另 4 个队列非空用例不生成新请求。还核对了 C808 和 C804 组成的 TRB 总线地址 0x100401020，与数据地址不同。所有地址仅供离线测试使用。

[CC 分支回放](scripts/test-xdci-start243.py) 从链接后的 startEp0Out +8 进入，关闭日志，模拟池分配和 DMA 返回。对 SETUP 路径执行 prepareControlTRBs +84 开始的实际指令，成功分支止于取得 TRB 地址之前。其余分支止于错误处理、其他阶段或跳过提交的入口。覆盖 17 个状态输入、4 个端点或分配异常、6 个段长度和 1 个 DMA 错误。[六项回归日志](../private/d243-work/CC/compare-trb.log)

| 位置 | 条件及结果 |
|---|---|
| startEp0Out +24 至 +AC | 端点对象缺失、对象 +1A 的字节不等于 FF 或获取 TRB 块失败，均可提前退出 |
| +B4、+B8、+594 | 读取控制请求 +C。1、2、9 走 SETUP，3、8 走类型 4，5、6 走类型 5。其余已测状态跳过提交。IOUSBDeviceControlRequest 初始化和 reset 路径均找到写入状态 1 的指令，实机值未知 |
| +5C4 至 +5D4 | 返回长度必须恰为 8。单段长于 8 时截为 8，短段或本次合成 DMA 错误未到达地址查询 |
| prepareControlTRBs +104 至 +154 | 同一模拟数据地址和长度下控制字为 0x0C23，与 EFI 的 0x0823 相差 0x0400。此值属于内存描述符，和 C80C 命令字的位 10 是不同字段 |
| initDeviceController +EC0、+EC4、+F20 | 调用 startEp0Out 后无条件转向清零 w20 的路径。此处没有使用返回值区分提交成功或提前退出 |

结论限定在模拟输入和静态分支。控制字差异不能解释实机是否到达提交点，也不支持直接改写 TRB。若继续实测，优先记录事件启用返回、startEp0Out 入口及状态、准备长度和调用 sendEndpointCommand 前后，避免仅依赖延迟观察线程。本轮未写设备。

### CC 离线对照 · SETUP 的 DMA 证据范围

**照片只证明事件缓冲区的分段调用返回成功。** 现有 DMA 标记不采集 SETUP 缓冲区分段结果。[解码器](scripts/live243.py) 保留原字段，新增 `dma_scope=xdci_event_handler`。既有照片 JSON 不改写。

| 链接调用点 | 本次核对 |
|---|---|
| AppleUSBXDCI::start +30C、+374 至 +38C | withOptions 参数为 0x11、一个内核页、64 字节对齐。对象存入 +598，空值另走失败路径 |
| IOUSBDeviceController::start +474 至 +47C | 用传入的 provider 调用 copyMapperForDevice，保存到 +3F0 |
| activateEndpoint +6CC 至 +774 | AB0 经 QcomDwc3Xdci 转发到 getDMACommand。命令对象存入 +5A0。读取 +598 对象长度，调用 238 槽的扩展 setMemoryDescriptor，检查返回值 |
| getDMACommand +5C 至 +94 | 可复用已有命令。新建路径从 +3F0 取 mapper，使用 OutputHost64，地址位数参数 64。没有证据证明实机选了哪个分支 |
| startEp0Out +5B0、prepareControlTRBs +80 | 从 +5A0 取命令，经 178 槽调用 genIOVMSegments。相对本版锚点为 -1CB18，事件环的同名调用为 +778。链接内核的观察代码只匹配后者 |

本地 XNU 的 IOMapper.cpp 在 provider 缺少 iommu-parent 时返回空。IODMACommand.cpp 允许在没有显式 mapper 且映射类型不是 kUnmapped 时检查系统 mapper。实机选择和硬件可达性均未知。不能从事件缓冲区的标记 4 推断 EP0 也使用相同设置。

[CC 回放](scripts/test-xdci-start243.py) 让链接内核的 OutputHost64 把模拟段写入栈，再执行 prepareControlTRBs 的描述符生成段。两种地址 0x400000、0x100400000 分别配合 0、1、7、8、9、4096 六种长度。12 组均保留地址，写入长度取输入与 8 的较小值。短段随后不会进入正常提交路径。[原厂回放](scripts/test-stock-order243.py) 增加 4 个高地址用例，数据地址高位也保留。实验覆盖软件构造的描述符，不覆盖真机 DMA 总线和 IOMMU。后续应单独观测 SETUP 的分段返回值、有效段数和长度，保留事件缓冲区标记原义。

[离线对照日志](../private/d243-work/CC/compare-dma.log) · [标记筛选回归](scripts/test-dma-live243.py)

### CD · 同步观察首次 EP0 OUT 和控制传输分段

移除 CC 的两次延迟采样，恢复 900 ms 观察等待。第二排改为 A B 4 5 6 7 K。事件缓冲区的单字符 DMA 行保持原义。新标记只保留首次观测，不显示总线地址。4 和 7 来自第一次 startEp0Out，5 和 6 来自首次命中 prepareControlTRBs 的分段调用。后者也可处理其他控制传输，不能保证这些字段属于同一请求。绘制会增加时延。未改变原生运行顺序、命令、描述符或中断策略。

| 字段 | 解释 |
|---|---|
| 4CD01 | 进入 EP0 OUT 包装函数，尚未调用原生方法 |
| 5CD01 | 命中控制 TRB 分段调用点，准备进入原生分段遍历 |
| 6xxxx | 最高位置位表示错误，低 15 位为截断返回码。4000 表示指针或段数异常。2000 至 3FFF 表示成功返回一段，低 13 位为长度，上限 8191。2008 表示 8 字节，超过 8 也足够准备 SETUP |
| 7xxxx | 首次原生方法返回后读取 DEPCMD0 的低 16 位。FFFF 为不可用或全一，其他值可看命令码、活动位、状态。不证明此次实际提交过命令 |

解码须将 CD 放在首位，以区分旧版 6 和 7。模拟示例为 `python3.14 hes/scripts/live243.py CD 4CD01 5CD01 62008 70006 IRQ1235`。仅录入完整可见的字段。[模拟预览](../private/d243-work/CD/preview.png) · [控制分段补丁](patches/xnu/hes-d243-ep0.patch)

[CD 镜像](../private/d243-work/CD/hes-w00-d243-cd-debug-v4.img) 已通过[主机回归](../private/d243-work/CD/verify-cd.log)、[原厂及链接回放](../private/d243-work/CD/replay.log)、内核比对与 [SHA-256](../private/d243-work/CD/SHA256SUMS) 校验。

### CD 实测 · 控制传输数据段已返回，未看到返回后快照

写入 boot_a 一次并发出一次重启。0.419 秒断开，133.685 秒重新连接，134.454 秒确认 Fastboot。用户确认手动进入。监测期间未发现 XNU USB 枚举。A 槽从 7 次耗尽，自动恢复后独立复查为 7 次。未再次重启。

二维码解码结果与 CC 相同。照片可见 4CD01、5CD01、63000，7 只有标签。首次 EP0 OUT 已进入，首次命中控制 TRB 分段调用返回成功且段数为一，长度 0x1000 即 4096 字节。此为分段可用长度，SETUP 只需要其中 8 字节。没有观察到返回后快照，不能据此断言调用一定未返回。K30CF 和 IRQ1235 仍可见。

沿 startEp0Out +5D4 继续追踪，getTRBPhysAddr +6C 在相对锚点 -1CCB8 另行调用 genIOVMSegments，获取 TRB 本身的地址。该调用不同于数据分段 -1CB18 和事件缓冲区 +778。链接指令模拟 4 组结果表明，若此处返回错误，会在准备命令参数前选择地址零。当前无证据表明实机发生了该错误。下一步优先观察此调用是否完成、地址是否有效，以及 EP0 OUT 命令前后的活动位。避免仅凭分段长度调整命令或映射策略。

[标题读数](../private/d243-work/cd-trial-tjit___b/live.json) · [二维码](../private/d243-work/cd-trial-tjit___b/photo.json) · [地址查询回放](../private/d243-work/cd-trial-tjit___b/lookup.log) · [USB](../private/d243-work/cd-trial-tjit___b/usb.jsonl) · [恢复](../private/d243-work/cd-trial-tjit___b/counter.jsonl) · [复查](../private/d243-work/cd-trial-tjit___b/recheck.json)

### CE · 首次 EP0 OUT 的描述符与命令

[原厂与链接回放](../private/d243-work/CE/replay.log)中，原厂 Usbfn EFI 在控制器停止且队列空时提交 0406，运行时提交 0506。当前 XDCI 的 SETUP 路径预期写 0406。CE 保持原命令和参数，只在第一次 startEp0Out 调用期间观察。已验证原驱动虚表转发、28 条 EP0 分支以及描述符地址查询的 4 种模拟结果。[主机验证](../private/d243-work/CE/verify-ce.log)包含成功、忙及超时的模拟测试。[镜像校验](../private/d243-work/CE/SHA256SUMS) · [模拟画面](../private/d243-work/CE/preview.png)

- 4CE01 表示进入首次 EP0 OUT，5CE01 表示命中 getTRBPhysAddr 的分段查询。6 的结果字中，8000 表示错误，4000 表示指针或段数异常，2000 表示单段成功。成功时 1000 表示地址非零，0800 表示未对齐到 16 字节，低 11 位为长度，上限 2047 字节。
- D 表示进入 EP0 STARTTRANSFER，低六位依次记录等待、IOC、地址非零、未对齐、param 非零和 extra 非零。E 记录原 writeReg 返回后的写入参数低 16 位。它不能证明硬件已执行命令。F0000 表示原命令调用返回成功，错误时保存返回码低 15 位并置最高位。
- 7 是首次 startEp0Out 返回后的命令寄存器低 16 位，FFFF 为无法读取。只有字段标签时按缺测处理。各字段独立取首个样本，并发时不能保证对应同一笔操作。显示本身也可能影响时序。

### CE 实测 · 进入 STARTTRANSFER，未观察到命令写入返回

仅写入 boot_a 一次，发出一次重启。0.421 秒断开，118.423 秒重新连接，119.177 秒确认 Fastboot。用户手动返回，期间 Mac 采样未观察到 XNU USB 枚举。A 槽从 7 次降至 0 次，自动恢复并独立复查为 7 次。保持 Fastboot。

二维码与 CD 解码一致。标题可见 4CE01、5CE01、63020、D8005。首次 EP0 OUT 窗口内，描述符查询返回单段，长度 32 字节，地址非零且按 16 字节对齐。进入命令时参数也显示地址非零且对齐，等待开启，IOC 关闭。尚不能证明控制器能访问这段内存。E、F、7 只有标签，无法判定命令是否已写入、是否超时或是否返回。

链接回放已核对 sendEndpointCommand 的指令。EP0 的命令 6 先在 +B8 读取 080C，+BC 检查第 10 位，若忙则走 +3B0。否则依次在 +EC、+130、+174 调用 writeReg 写 0808、0804、0800，随后在 +1F8 写 080C。下一步先区分预读返回与三次参数写入，再判断是否需要排查等待路径。原厂 0406 与 0506 的区别依赖控制器运行状态，现有证据不足以支持直接改命令。

[标题](../private/d243-work/ce-trial-3dh8bl0p/live.json) · [二维码](../private/d243-work/ce-trial-3dh8bl0p/photo.json) · [USB](../private/d243-work/ce-trial-3dh8bl0p/usb.jsonl) · [计数](../private/d243-work/ce-trial-3dh8bl0p/counter.jsonl) · [复查](../private/d243-work/ce-trial-3dh8bl0p/recheck.json) · [指令回放](../private/d243-work/ce-trial-3dh8bl0p/linked.log)

### CF · 预读和参数写入

原厂 UsbfnDwc3Dxe 在 90EC 调用读取，90F0 检查第 10 位，忙时转到 91D0。4 组初始忙状态回放均在写参数前分支，回放在分支目标停止。空闲时原厂按 C800、C804、C808 写参数，执行屏障后写 C80C。链接的 AppleUSBXDCI 按 0808、0804、0800 写入，再执行屏障并写 080C。寄存器偏移基准不同。顺序差异尚未证明是故障原因。

CF 保留当前驱动顺序。D、E、F 延用 CE。4 记录首个 080C 预读返回值低 16 位，5CF04、6CF05、7CF06 分别表示 0808、0804、0800 的 writeReg 按顺序返回。E 只有在前三次写入均匹配后才记入。标记使用软件调用窗口，无法排除并发，屏幕更新带有屏障，可能影响时序。未额外读取命令寄存器。

[原厂与链接回放](../private/d243-work/CF/replay.log) · [模拟画面](../private/d243-work/CF/preview.png) · [主机测试](../private/d243-work/CF/verify-cf.log) · [镜像校验](../private/d243-work/CF/SHA256SUMS)

### CF 实测 · 三次参数写入均返回

boot_a 写入一次，重启命令一次。0.419 秒断开，113.606 秒重新连接，114.369 秒确认 Fastboot。未确认是否手动返回。Mac 采样未见 XNU USB 枚举。A 槽计数耗尽，自动恢复后独立复查 7 次。

二维码与 CE 相同。D8005 和 40002 显示进入 STARTTRANSFER，命令寄存器预读低 16 位 0002，活动位为零。5CF04、6CF05、7CF06 表示三个参数写入函数依次返回。E、F 仅见标签。此帧未证明 080C 的写入是否发出，也不能判定调用超时。下一步应在 080C 写入前单独记录入口，并区分原写入返回与后续首次轮询。注意 7 的绘制后还有 dsb sy，不能排除观测自身对时序的影响。

[标题](../private/d243-work/cf-trial-WKousNHO/live.json) · [二维码](../private/d243-work/cf-trial-WKousNHO/photo.json) · [USB](../private/d243-work/cf-trial-WKousNHO/usb.jsonl) · [计数](../private/d243-work/cf-trial-WKousNHO/counter.jsonl) · [复查](../private/d243-work/cf-trial-WKousNHO/recheck.json)

### D0 · 命令写入与首次轮询

新增原厂 UsbfnDwc3Dxe 寄存器访问函数回放。用普通模拟内存承接读写，执行 BE3C 的 DMB SY、BED8 写入及 BE64 读取。0406 和 0506 两组均观察到每次调用只有一次 32 位访问，写函数内部没有额外读回。此测试不模拟总线或控制器响应。链接的 XDCI 在 sendEndpointCommand +1CC、+1FC 使用 DMB ISH，+274 调用 readReg，+278 判断第 10 位。尚无证据表明屏障差异是根因。

D0 保留 4 的预读值、D 的入口参数、E 的命令写入返回和 F 的调用结果。5 显示调用原 writeReg 之前的命令值，6D006 表示将调用首次轮询 readReg，7 为首次轮询返回的低 16 位。轮询开始时活动位为 1 不能单独证明超时。D0 不再逐次显示参数寄存器写入，未增加寄存器读取。屏幕更新仍可能影响时序。

[模拟画面](../private/d243-work/D0/preview.png) · [回放](../private/d243-work/D0/replay.log) · [主机测试](../private/d243-work/D0/verify-d0.log)

### D0 实测 · 到达命令写入前

写入 boot_a 一次，发出一次重启。0.396 秒断开，114.294 秒重新连接，115.048 秒确认 Fastboot。未判定返回方式。Mac 采样未见 XNU USB 枚举。A 槽剩余 0 次，恢复后独立复查 7 次。

二维码与 CF 相同，D8005、40002、50406 可见。预读活动位为零，准备写入 0406。链接的 writeReg 包装函数在 +5C 调用屏幕标记 5，在 +88 调用原写入函数，+90 检查窗口状态，匹配后在 +C4 跳转到标记 E。E、6、7、F 未见数字。标记 5 绘制后的 DSB SY、原写入及返回后的状态检查仍无法相互区分，不能断言硬件卡死或轮询超时。USB 驱动的进度也不能单独解释固件为何重启。

[标题](../private/d243-work/d0-trial-WrrFyqbE/live.json) · [二维码](../private/d243-work/d0-trial-WrrFyqbE/photo.json) · [USB](../private/d243-work/d0-trial-WrrFyqbE/usb.jsonl) · [计数](../private/d243-work/d0-trial-WrrFyqbE/counter.jsonl) · [复查](../private/d243-work/d0-trial-WrrFyqbE/recheck.json)

### D1 · USB 发布未返回时的 Fastboot 倒计时

[对比 C4、C5、CF、D0 已链接内核](../private/d243-work/D1/compare.log)，均包含 USB 发布调用与重启路径。C4 有用户确认的倒计时和自动返回，但没有金色字段照片，无法证明与 D0 经过同一分支。D0 的 P35C2、S0BFF 表明子驱动启动和首次复位返回。24 表示即将休眠 900 毫秒，照片中没见到醒来标记 1C、发布返回 0F 或倒计时 11。仅凭照片不能区分线程阻塞、内核停止和画面未更新。

D1 不改变 D0 的 USB 命令。发布前创建独立线程，等待 5 秒。发布及时返回则正常路径独占重启流程。若备用线程先取得执行权，它独立运行 Reason146 的 15 秒倒计时，电源键取消、所有权检查和写后验证均保留。两条路径至多一条执行，无第二次尝试。备用倒计时在二维码右侧显示 F15 至 F01，E 加两位数表示 Reason146 状态。E16 代表重启原因校验通过，E17 表示复位请求返回。若线程创建失败则仍走原路径。若调度停止、系统过早复位或整机卡死，备用线程也可能来不及运行。

[原厂与驱动回放](../private/d243-work/D1/replay.log) · [主机验证](../private/d243-work/D1/verify-d1.log)

### D1 实测 · 仍然卡住后重启

仅刷写 boot_a 一次并发出一次重启。0.420 秒离线，113.836 秒重新连接，114.596 秒确认 Fastboot。用户观察到卡住后重启，未确认回到 Fastboot 的方式。A 槽从 7 耗尽到 0，自动恢复后独立复查 7 次。Mac 采样未见 XNU USB 枚举。

照片二维码与 D0 相同，依然可见 D8005、40002、50406，未见 E、6、7、F 的数值或二维码旁的备用倒计时。无法从单张照片确认备用线程是否已获调度、是否活过五秒或是否已执行重启。保留命令前的屏幕采样仍可能改变时序。下一步可先做不提交首次 STARTTRANSFER 的诊断对照，观察系统是否能过 900 毫秒唤醒点并正常倒计时。该对照不能用于实际通信。

[标题](../private/d243-work/d1-trial-zcQLfO1f/live.json) · [二维码](../private/d243-work/d1-trial-zcQLfO1f/photo.json) · [USB](../private/d243-work/d1-trial-zcQLfO1f/usb.jsonl) · [计数](../private/d243-work/d1-trial-zcQLfO1f/counter.jsonl) · [复查](../private/d243-work/d1-trial-zcQLfO1f/recheck.json)

### D2 · 首次 EP0 OUT 启动传输的对照实验

沿用 D1 的独立倒计时。仅首次 startEp0Out 窗口内第一个 EP0 OUT STARTTRANSFER 直接返回 kIOReturnBusy，跳过该次命令的预读、参数写入、命令写入及轮询。不会伪造成功。已核对链接的错误分支会调用 IOUSBDeviceController::hardwareException，若返回则归还 TRB 块。整个分支和执行时序都改变了，不能用此实验单独证明某次寄存器写入有问题。

- D 保留第一次命令的参数标志。4D201 表示将返回模拟错误，5D202 表示首次 startEp0Out 已返回。单独出现 5D202 不能证明发生过跳过。
- 6D203 表示再次进入原生 EP0 OUT STARTTRANSFER。7 为此次预读，E 为写入返回，F 为原生调用结果。重复调用不再拦截。标记位置不表示时间顺序。
- 重点对照 1C、0F 和 11 是否出现，及主机是否重新识别 Fastboot。此版本仅做故障定位，无法用于正常通讯。

[原厂与驱动回放](../private/d243-work/D2/replay.log) · [主机验证](../private/d243-work/D2/verify-d2.log)

D2 第一次只读预检时，原端口上同一序列号可见，KBL 调试接口的 help 正常，但 Fastboot 的 product、current-slot、slot-retry-count:a、is-userspace 查询均返回 unknown command。脚本在写入前退出。没有用 D1 的旧读数代替实测。

### D2 实测 · 首次调用已返回，仍循环重启

重新插线后只读预检通过。Fastboot 预读 super 失败，boot_a 发送和写入均为 OKAY。复查日志、摘要、设备与槽位后仅补发重启。共一次写入和一次重启命令。0.420 秒离线，111.501 秒重新连接，112.274 秒确认 Fastboot。用户报告仍循环重启。A 槽剩 0 次，自动恢复后独立复查 7 次。未观察到 XNU USB 枚举。

二维码与 D1 相同。4D201、5D202 表示已跳过命令且首次 startEp0Out 返回。照片新增 1A 和 25，现已看到首次 setPowerState 返回和非零 powerStateDidChangeTo 入口。未见 6D203、1C、0F 或备用倒计时。该帧不能证明后续无重试。首次命令的正常提交并非复现重启的必要条件，模拟失败自身也改变了后续路径。

核对已链接的 IOUSBDeviceController::powerStateDidChangeTo，device 等于 this 时才进入 IOCommandGate::runActionBlock。25 仅记录非零电源级别，未区分设备身份、回调返回或独立线程的唤醒。下一步先区分这些情况，不能直接断定命令门死锁。

[实测字段](../private/d243-work/d2-trial-nEEXKZW6/live.json) · [指令验证](../private/d243-work/d2-trial-nEEXKZW6/linked.log) · [USB](../private/d243-work/d2-trial-nEEXKZW6/usb.jsonl) · [计数复查](../private/d243-work/d2-trial-nEEXKZW6/recheck.json)

### D3 · 电源回调与备用线程

保留 D2 的首次 STARTTRANSFER 模拟忙错误。二维码左侧从上到下为以下独立标记，首个样本保留，缺失值表示未观察到。写屏和屏障会影响时序，标记顺序不代表发生顺序。

- P1 表示首次非零 powerStateDidChangeTo 的 device 等于控制器自身，P2 表示其他设备。E1 表示同一次原生回调返回零，E2 表示返回非零。与标题栏的 E 字段分开记录。
- S1 表示备用线程开始运行，S2 表示创建失败。A1、B1、C1 分别表示线程已从累计请求时长 100、1000、5000 毫秒的休眠中醒来，实际时间还包含调度和绘制开销。F1 表示拿到倒计时执行权。右侧保留原来的 F15 至 F01。
- 对应解码示例为 D3 4D201 5D202 SIDEP1E1S1A1。原生回调只在设备为自身时进入 IOCommandGate。非零电源级别在回调块 +50 跳过 +80 处的间接调用。入口没有返回标记时，也可能是系统整体停顿，不能直接判断为命令门死锁。

[原厂和驱动回放](../private/d243-work/D3/replay.log) · [主机验证](../private/d243-work/D3/verify-d3.log)

#### D3 实测

一次写入 boot_a 并发出一次重启命令。与 D2 二维码解码结果一致。4D201、5D202 可见，首次 EP0 OUT 命令被模拟为忙，外层已有返回。P1 E1 证明首次非零电源回调针对自身，且已返回零。S1 A1 证明备用线程启动并从 100 ms 休眠醒来。用户确认之后左侧未增加标记。两条路径分别缺少 B1 和 1C，均未观察到 900 ms 休眠后的进度。不能据此区分早期复位、调度停滞或显示停止。下一步先对比原厂复位原因、计时和 USB 上电顺序，再考虑改动传输命令。

Mac 在 0.418 秒观察到断开，102.443 秒重新发现设备，103.209 秒确认 Fastboot。用户手动返回。期间没有采到其他枚举。A 槽已从 0 恢复到 7，保持 Fastboot。

[诊断字段](../private/d243-work/d3-trial-CIOmBW6Q/live.json) · [二维码](../private/d243-work/d3-trial-CIOmBW6Q/photo.json) · [USB 采样](../private/d243-work/d3-trial-CIOmBW6Q/usb.jsonl) · [测试记录](../private/d243-work/d3-trial-CIOmBW6Q/trial.jsonl) · [复查](../private/d243-work/d3-trial-CIOmBW6Q/recheck.json)

### D4 · 错开电源请求与备用线程唤醒

[原厂 PMIC 离线回放](scripts/test-stock-pmic243.py) 核对 volume0.fv 内 PmicDxe 的摘要和内容，在模拟内存执行 0x1e318 和 0x10ea0。版本读数、总线、计时服务和日志由主机模拟。0x102 起的两个字节为 00 01 或读取失败时走备用分支。其他测试版本先配置 0x1511～0x1514，再按顺序写 0x154A 的 4C 1D、0x1550 的 07，最后操作 0x1547。对七个写入点逐一注入错误，返回码均保留。未由此推断本轮芯片版本、实际超时时长或复位来源。

XNU hes_timer_thread 在服务成功后 IOSleep(10000)，服务失败则退出。D99 的签名检查与原厂常规分支写入的 4C 1D 和 07 相符。D3 的两次 900 ms 唤醒点均未显示，不能假设此时该线程还在执行。未调整 PMIC 或改变服务周期。

D4 在 publish231 返回后、observe232 前加入 IOSleep(1400)。观察循环仍在相对 100 ms 重新读取申请条件，约 1500 ms 才可能主动请求 makeUsable。原生异步回调可能提前执行。保留 D3 跳过首个 EP0 OUT 命令的负对照。保持备用线程时间线不变。

- 录像先见 B1 后见 15，说明至少一次 900 ms 等待在主动请求前可以完成。对比 1C、C1 和倒计时判断后续进展。
- 若 15 缺失，需同时检查配置、资格与返回标记 16～18。若 B1 也缺失，优先检查发布早期和调度进展。
- 若见 C1 F1，继续观察二维码右侧倒计时。只凭静态照片不能推断先后顺序。

[主机回放](../private/d243-work/D4/replay.log) · [镜像验证](../private/d243-work/D4/verify.log)

#### D4 重写实测

第一轮第 12.306 秒确认 Fastboot，重试 7，未收到蓝屏证据。重写前 A 槽变成 successful=yes、重试 4，原因未知。重新启动主机 ADB 服务后恢复测试计数至 7，重新核对设备与镜像，写入一次 boot_a 并发送一次重启命令。预读 super、发送、写入、重启均 OKAY。

D243 D4 照片的二维码解码结果与 D3 一致。左侧 P1 E1 S1 A1 B1。备用线程完成 100 和 900 ms 两次等待，不能由单帧确定 B1 与主动请求的顺序。未见观察线程的 1C、备用线程的 C1 或 F1。不能据此断言 900 ms 休眠本身有问题。Mac 采样在第 0.416 秒断开，113.018 秒重连，113.867 秒确认 Fastboot。中途未采到其他 USB 枚举。A 槽从 0 自动恢复到 7。

[重写记录](../private/d243-work/d4-retry-sRVd12tF/trial.jsonl) · [现场标记](../private/d243-work/d4-retry-sRVd12tF/live.json) · [主机采样](../private/d243-work/d4-retry-sRVd12tF/usb.jsonl) · [复查](../private/d243-work/d4-retry-sRVd12tF/recheck.json)

### D5 · 保持 D4 的时序，省略主动电源请求

D4 拍到 B1，证明备用线程可以完成第二次休眠，照片不能确认它与 P1 的先后。C2 曾自动返回，但当时没有匹配的客户端，配置也不同。D5 保留 D4 的 1400 ms 额外等待、客户端检查、备用线程以及首次 EP0 OUT 命令模拟忙的设置。仅在本版 D243 编译时启用 HES_SKIP_USABLE243，省略观察代码的 makeUsable 调用。IOKit 的其他电源请求和回调仍可发生。

- 15 和 18 同时出现意味着符合请求条件但本次主动跳过。只有 18 时可能未满足条件或电源已经非零。D5 不应有 16 或 17。
- 对比 P1、E1、1C、0F、11 和二维码右侧倒计时。若没有主动请求也发生回调，需单独查找其发起路径。
- 自动返回仅验证返回路径。未观察到测试系统的枚举和控制传输前，不能据此认定 USB 已能通讯。

[原厂与驱动模拟](../private/d243-work/D5/replay.log) · [请求条件测试](../private/d243-work/D5/xdci.log)

#### D5 实测 · 用户确认自动返回 Fastboot

一次写入 boot_a 和一次重启。Mac 第 0.405 秒断开，第 75.967 秒重新发现设备，第 76.736 秒确认 Fastboot。A 槽从 7 降到 6，独立复查一致。未重置计数。中间未采到其他 USB 设备。

照片显示 15、18、1B–1E、24、0F–11 和 S1 A1 B1 C1。观察线程与备用线程都完成 900 ms 等待。二维码显示原生 start 返回成功，standardBringup，四次采样均匹配到两个客户端，控制器保持停机、RunStop 为零、EP0 掩码为零。未记录原生电源或中断申请，未提交 SETUP。

D4 的主动请求已返回成功，D5 省略该请求后能自动返回。当前优先排查请求触发的后续异步工作。一次对照不能确认具体故障函数，也不能说明 USB 已可通讯。

[二维码](../private/d243-work/d5-trial-T2JtmPaH/photo.json) · [现场标记](../private/d243-work/d5-trial-T2JtmPaH/live.json) · [主机采样](../private/d243-work/d5-trial-T2JtmPaH/usb.jsonl) · [复查](../private/d243-work/d5-trial-T2JtmPaH/recheck.json)

### D6 · 恢复主动请求和原生 EP0 传输

D5 可自动返回，控制器保持停机。D4 的首次 EP0 请求带有模拟忙错误。原生失败路径会经过 hardwareException，链接检查定位到日志调用及条件返回，单凭函数名不能认定它触发重启。原厂 EFI 回放有参数写入、屏障、命令提交的顺序。AppleUSBXDCI 在命令写入前已有 dmb ish。本次不改写命令、等待策略和寄存器参数，不增加硬件访问。

保持 1400 ms 延迟并恢复 makeUsable。首次 startEp0Out 作用域内首个 EP0 OUT STARTTRANSFER 与所有后续命令均转发。D 是调用前的参数摘要。读写包装只在内存中保存匹配的控制器访问，调用返回后先显示 F，再绘制 4（预读）、E（写返回）、7（首次轮询）。5D605 表示首次 startEp0Out 返回。若没有 F，仅凭 4、E、7 缺失无法定位命令内部停在哪个步骤。观察窗口为单控制器共享，无法区分相同寄存器的并发访问。

D6 同时改变了请求、首次命令及绘制时机，只评估原生路径能否前进，不将结果归因于单一改动。若反复启动，以 D5 作自动返回的已验证对照。

[原厂回放与模拟](../private/d243-work/D6/replay.log) · [链接检查](../private/d243-work/D6/linked.log)

#### D6 首次实测 · 启动前检查拒绝交接

预读 super 返回 unknown command，boot_a 发送与写入均 OKAY，照片确认 D243 D6。用户确认全程未按键，73.239 秒确认 Fastboot，重试次数写入前 6，写后 7，返回 6。二维码 A5070085、BE000110，两个样本相同，EP0 OUT 命令忙且继承事件地址非零。未执行地址清理或原生驱动启动。不能据此评价首次传输。启动前仅 Fastboot，D4 重写及 D5 启动前是双接口。

[照片解码](../private/d243-work/d6-trial-UATjjxDS/photo.json) · [USB 记录](../private/d243-work/d6-trial-UATjjxDS/usb.jsonl)

#### D6 双接口复测 · 首次 EP0 OUT 入口后未见返回

在同一设备启用 KBL 调试接口，复查 Fastboot 和 A 槽后只重启一次，没有重写分区。用户报告循环重启。第 100.939 秒确认 Fastboot，A 槽为 0，自动恢复并独立确认 7 次。

二维码与 D4 重写轮相同，为发布前快照。现场 15、16、19、D8005、IRQ1235、S1 A1 B1 可见。首次 makeUsable 已成功返回，首次非零电源回调已进入。EP0 OUT 进入等待式 STARTTRANSFER 包装，未见 F 数值、5D605、1A、P1 或 E1。D6 仅在调用返回后绘制 4、E、7，所以当前证据不能区分命令写入、轮询或其他等待。未采到测试系统 USB 枚举。两次 D6 进入不同路径，尚不能证明只由启动前接口差异导致。

[现场标记](../private/d243-work/d6-dual-6R965vib/live.json) · [二维码](../private/d243-work/d6-dual-6R965vib/photo.json) · [主机采样](../private/d243-work/d6-dual-6R965vib/usb.jsonl) · [槽位复查](../private/d243-work/d6-dual-6R965vib/recheck.json)

### D7 · EP0 实时进度和提交前状态

保留 D6 真实请求和原生命令。首次命令前检查活动状态和原有时钟、映射、设备标识，再只读采样 GUSB2PHYCFG0、DCTL、DSTS、DALEPENA。金色 6 的低 7 位从低到高记录 SUSPHY、RunStop、Halted、EP0 OUT/IN 使能、控制器和 USB2 PHY 复位。最高位表示采样有效，60000 表示无有效样本。该样本早于命令寄存器访问，不能假定各位之后不变。

二维码右侧倒计时下方五条短线从上到下为命令预读返回、调用写入前、写入函数返回、第一次轮询返回、首次轮询到活动位清零。第一和第四条金色表示忙，青色表示空闲。其他条均为青色。每条仅首次写 80 × 12 像素，没有额外屏障，可能改变时序。没有显示不能证明未执行。写返回不代表硬件已处理。命令中间不绘制数字，D6 的返回后字段继续保留。

模拟解码可用 python3.14 hes/scripts/live243.py D7 6801A D8005 BARSCCCG?，五位分别用 C、G、? 表示青色、金色、未见。原厂 EFI 运行且队列为空时用 0506，停机时用 0406，测试目标是先确认提交前条件。本次没有替换命令值、等待策略或 PHY 配置。

[离线回放](../private/d243-work/D7/replay.log) · [主机验证](../private/d243-work/D7/verify.log)

#### D7 实测 · 写入函数已返回，尚未观察到首次轮询返回

双接口启动，boot_a 写入一次并发出一次重启命令。用户确认右侧三条，手动回到 Fastboot。Mac 第 0.418 秒断开，109.020 秒重新发现设备，109.981 秒确认 Fastboot。期间未采到测试系统枚举。重试次数耗尽后恢复，独立复查 A 槽 7 次。

照片的二维码与 D6 双接口轮相同。6801A 表示提交前 RunStop=1，Halted=0，SUSPHY=0，EP0 双向启用，复位位均为零。D8005 表示等待、IOC=0、地址非零且低四位为零，额外参数为零。照片中三条线的可见高度约 10、10、3 像素，第三条部分可见，按 CCC?? 记录。预读未忙，写函数已返回，尚未看到轮询返回、F 数值或 5D605。不能将可见高度直接换算成指令停止位置。

据链接指令回放，D7 这组参数对应 0406 并同步等待。原厂 EFI 在运行且队列为空的模拟路径提交 0506，不在该函数内同步等待。队列状态和后续事件处理仍需对照，不能单独认定命令位差异是原因。

[现场标记](../private/d243-work/d7-trial-X6v7Qtya/live.json) · [二维码](../private/d243-work/d7-trial-X6v7Qtya/photo.json) · [USB 采样](../private/d243-work/d7-trial-X6v7Qtya/usb.jsonl) · [计数复查](../private/d243-work/d7-trial-X6v7Qtya/recheck.json)

## D8 首次 EP0 OUT 的命令完成事件

原厂 EFI 在运行且队列为空的回放路径提交 0506，上层仍等待完成。链接后的 XDCI 在 startEp0Out 返回路径直接读取资源编号，取消等待可能读到旧值。D8 只在首次 EP0 OUT 的启动命令符合 D7 的状态和参数检查时开启 IOC，保留同步等待、超时和返回码处理。链接测试确认 EP0 OUT 的类型 7 事件转到函数尾部，不走类型 1 的 TRB 出队路径。

D8007 表示已请求 IOC，D8005 表示未开启。仅凭请求值无法确认写入或命令完成。需分别看写返回、轮询、E 和 F 读数及主机枚举。

[链接测试](../private/d243-work/D8/linked.log) · [离线回放](../private/d243-work/D8/replay.log) · [镜像摘要](../private/d243-work/D8/SHA256SUMS)

### D8 实测与纠正

单次写入 boot_a 并重启一次。手动返回，Mac 在 103.544 秒重新看到设备，104.298 秒确认 Fastboot。期间没有采到测试系统枚举。A 槽从 0 恢复至 7，已独立复查。

二维码与 D7 一致。现场 6801A、D8007、F82C2、5D605，左侧 P1 E1 S1 A1 B1，未见右侧横条。此前只回放了命令拼装段，漏测入口。链接函数 sendEndpointCommand 在 +0x50 和 +0x54 检查 wait 与 IOC，同时置位则直接返回 0xe00002c2（kIOReturnBadArgument），早于首次读寄存器。5D605 只证明函数返回。D8 没有提交 0506，也无法回答 D7 的首次轮询问题。

D9 源码已撤销强制 IOC，保留原生等待。补测了实际链接入口四种标志组合。后续应先离线核对原厂上层等待与资源编号读取的顺序，避免仅改变调用标志再上机。D9 尚未构建或刷入。

[现场](../private/d243-work/d8-trial-N1MBROPj/live.json) · [入口回放](../private/d243-work/d8-trial-N1MBROPj/gate.log) · [复查](../private/d243-work/d8-trial-N1MBROPj/recheck.json)

### D9 离线对照：运行中启动 EP0 OUT

使用本机原厂 UsbfnDwc3Dxe 和 D8 构建内的 AppleUSBXDCI 指令，寄存器、时间和事件由测试提供。未连接平板做新的启动测试。所有编号均为十六进制模拟值。

| 阶段 | 原厂 EFI | AppleUSBXDCI |
| --- | --- | --- |
| 提交 | 运行、空队列时提交 0506 | 首次 SETUP 路径等待且 IOC 关闭，拼出 0406 |
| 等待 | 6F2C 调用 A7EC，参数 500000。每次忙时调用延时服务，参数 10 | +238 起使用 500 ms 截止时间，最多 100 次忙读各延迟 10 µs，再读，仍忙时检查时限并休眠 1 ms |
| 完成 | 模拟两次忙、一次空闲。入队并置运行位后，状态仍为 4，编号 00 | 即使首次即空闲，回放也观察到共四次读取，最后一次取状态。截止后仍忙返回 E00002D6 |
| 编号 | A450 检查事件，A580–A590 将状态改为 2，保存事件位 16–22 | startEp0Out +7B8–7BC 保存寄存器位 16–22。EP0 OUT 类型 7 分支转向函数尾部 |

原厂回放沿用提交后的同一份端点状态。注入寄存器编号 35、事件编号 2A。事件 062A01C0 和 06AA01C0 均得到 2A，错误状态事件 062A11C0 得到状态 1、编号 FF。替换命令、类型或端点则 EP0 OUT 仍为 4、00。两种初始 PHY 配置共 12 例。测试人为安排事件在轮询结束后到达，未测量实机中断先后。

结论：不能用关闭同步等待来直接复现原厂处理。D7 第三条部分可见，只说明写函数已返回并开始画条。D8 在入口拒绝。两次均不足以判断控制器忙位是否长期置位。下一轮应先区分写后绘制、屏障及首次轮询读取，保持原生参数。

[原厂回放脚本](scripts/test-stock-order243.py) · [链接回放脚本](scripts/test-xdci-start243.py) · [十组离线测试](../private/d243-work/D9/replay.log)

### D9 首次轮询读回标记

保留原生 EP0 OUT 参数和同步等待。D7 在命令写返回后立即绘制第三条横线，最多写 960 个像素。D9 将这次绘制延至第一次 DEPCMD 轮询读返回并记录低 16 位之后。写返回至轮询前仍包含观测状态更新、原生 DMB、条件日志和截止时间计算。未额外读写 USB 寄存器。

| 右侧位置 | D9 含义 |
| --- | --- |
| 1 | 预读返回，青色空闲，金色忙 |
| 2 | 即将调用原生写函数 |
| 3 | 首次轮询读已返回，青色只代表到达 |
| 4 | 首次读到的忙位，青色空闲，金色忙 |
| 5 | 观察到空闲，可能与第 4 条来自同一次读 |

只有两条时，无法仅凭截图区分写操作、屏障、条件日志、截止时间计算和第一次读取。第三条出现也不等同 USB 枚举成功。解码示例为 `python3.14 hes/scripts/live243.py D9 BARSCCC??`。

### D9 实测

双接口启动，单次写 boot_a，单次发出重启命令。Mac 第 0.419 秒断开，114.004 秒重连，114.772 秒确认 Fastboot。用户确认一直三条、手动返回。期间未采到测试系统枚举。A 槽 0 次，已恢复并独立确认 7 次。

照片与 D7 二维码相同。D8005、6801A、S1 A1 B1，右侧 CCC??。照片中在 x=850..919 内至少 30 个青色像素的行分别为 1051–1061、1088–1098、1126–1127。第三条很细，仍说明第一次 DEPCMD 轮询读已经返回。没有第 4 条，忙位未知，不能据此确认命令完成或超时。

第三条按设计位于面板 x=1200..1279、y=1654..1665，字节偏移 0x9171c0..0x926a7f，落在 1440×2304×4 的范围内。显示测试验证了内存中的完整矩形，尚未证明实机刷新或映射异常。D7 与 D9 第三条位置相同但触发时机不同。后续可将忙位编码到第三条本身，避免依赖第四条可见性。

[链接核对](../private/d243-work/D9/d9-linked.log) · [现场](../private/d243-work/d9-trial-almBXOvN/live.json) · [二维码](../private/d243-work/d9-trial-almBXOvN/photo.json) · [USB 采样](../private/d243-work/d9-trial-almBXOvN/usb.jsonl) · [复查](../private/d243-work/d9-trial-almBXOvN/recheck.json)

### DB 双码诊断

DA 仅做离线验证。DB 延用原生 0406 等待路径，第三条直接显示首次 CMDACT，青色为空闲，金色为忙。第四条青色表示已观察到空闲。右侧标记不再依赖第五条。

左码 HES243 保留原有报告；右码 HES2DB 使用独立 CRC32，十个 32 位字编码 13 个带有效位的数值、38 个阶段、12 个 IRQ 位、7 个侧边标记、15 个 DMA 阶段和 4 条线的颜色。滚动日志和 DMA 错误详情未包含在右码。各字段独立原子采样，不能当作同一时刻的硬件快照。

现有后备线程在 B1 后每轮检查变化并睡眠 100 ms，共 40 轮，C1 时再检查一次，后备倒计时中也会检查。绘制和调度可能延长实际间隔。线程停止运行时右码会停留在最近一次刷新，优先参考屏幕上已出现的新增标记。

解码使用 `uv run --with pillow --with zxing-cpp python hes/scripts/read154.py --image PHOTO`。右码字段见 live_db.fields，只有右码时标注 snapshot_missing。只有左码时保持旧格式。

[双码验证](../private/d243-work/DB/qr.log) · [链接检查](../private/d243-work/DB/linked.log) · [主机验证](../private/d243-work/DB/verify.log)

### DB 实测

boot_a 写入一次，重启一次，0.410 秒断开。用户确认三条、手动返回。Mac 在 104.387 秒重新发现设备，105.151 秒确认 Fastboot。其间未采到测试系统枚举。重试次数已从 0 自动恢复至 7，已独立复查。

两个码均通过校验。左码与 D9 一致。右码为 DB P35C2 01 02 03 04 05 06 07 0E SIDES1A1B1 BARS????。此时未采到 EP0 提交。照片另有 D8005、6801A 和第三条细线，表明首次读取已返回。第三条颜色受压缩和线宽影响，按未知记录，不能从右码或第三条确定 CMDACT。右码未覆盖最后几个标记，无法据此判定后台任务具体停在何处。

下一步优先将首次读取的忙位同时编码为位置差异，避免依赖细线颜色。保留二维码与屏幕标记的采样时差。

[双码原始解码](../private/d243-work/db-trial-0xWZda1o/photo.json) · [屏幕标记](../private/d243-work/db-trial-0xWZda1o/visible.json) · [USB 记录](../private/d243-work/db-trial-0xWZda1o/usb.jsonl) · [槽位复查](../private/d243-work/db-trial-0xWZda1o/recheck.json)

### DC 首次轮询的横线位置

保留 DB 原生 USB 路径与双码布局。右码版本 HES2DC，左码 HES243。前两条横线均从面板 x=1200 开始，第三条 y=1654。首次读回 CMDACT 为 0 时第三条从 x=1200 开始，为 1 时从 x=1312 开始。第四条仍表示观察到空闲。一次读到忙不能证明超时，读到空闲也不能证明命令状态正常。

解码脚本以右码的四角为基准，独立输出 live_dc 和 dc_stripe。取前两条与第三条两个候选位置的亮点数，每行 28 点。参考线不足、裁剪、缺线、两个位置都有亮线均返回 unknown。已测试两像素细线及上述缺失和冲突情况。旧版 DB 不按新位置解释。

[主机双码测试](../private/d243-work/DC/qr.log) · [链接检查](../private/d243-work/DC/linked.log) · [离线回放](../private/d243-work/DC/replay.log)

### DC 实测

双接口启动，写入 boot_a 一次，发送一次重启。用户确认一直三条，手动返回。Mac 第 0.419 秒断开，106.210 秒重连，106.990 秒确认 Fastboot，未采到测试系统枚举。A 槽重试次数从 0 恢复至 7，已独立复查。

两个二维码均通过校验。左码与 D9 相同，右码仍停在 B1、BARS????。屏幕另见 D8005、6801A。右码定位后，前两条、第三条对齐与错开位置的亮点分别为 28、28、28、0。第三条虽细，但已确认首次轮询返回值的 CMDACT 位为 0。此结果未说明命令状态或资源编号。

链接指令 readReg +AC 从返回值提取位 10，+B8 调用第三条绘制。若位 10 为零，返回后走 +D0，尝试以原子操作将观察状态 6 改为 7，成功则 +F0 画第四条。两条可以出自同一次读取。未见第四条不能证明等待超时，也无法区分绘制中断、状态转换或显示刷新问题。下一轮宜移除读回调中的逐像素循环，独立记录返回及命令状态。

[双码和横线](../private/d243-work/dc-trial-o2H5kdkA/photo.json) · [屏幕读数](../private/d243-work/dc-trial-o2H5kdkA/visible.json) · [USB 记录](../private/d243-work/dc-trial-o2H5kdkA/usb.jsonl) · [槽位复查](../private/d243-work/dc-trial-o2H5kdkA/recheck.json)

### DD 原生返回后再绘制

首次 EP0 OUT 的读写回调只保留原生访问和内存采样。原生 sendEndpointCommand 返回后依次显示 F、4、E、7，再绘制原有横线。F0000 表示该次原生调用返回成功。若 F 为非零，去掉最高标志位后只保留错误码低 15 位。若未见 F 或横线，不能由此推断未提交命令。

原生成功后，在首次 startEp0Out 返回前观察下一次已有的 DEPCMD0 读取，取位 16–22，不增加寄存器访问。后续 EP0 命令会关闭采样窗口。5D680 至 5D6FF 的低七位为采样编号，5D605 表示函数已返回但没有编号样本。该观察依赖调用顺序，未证明并发时读取者的身份。右码使用 HES2DD，沿用 DC 横线位置规则。

[链接检查](../private/d243-work/DD/linked.log) · [模拟回放](../private/d243-work/DD/replay.log)

### 原厂与 DD 链接代码的后续对照

原厂模拟运行中、空队列、DEPCMD 忙位清零。继续向同一份端点上下文注入事件。下表的“通过”仅指类型 1 事件到达 A5D4 的 TRB 处理入口。

| 输入 | 状态 | 编号 | 通过 |
| --- | --- | --- | --- |
| 匹配成功，编号 00 或 7F | 2 | 00 或 7F | 是 |
| 匹配但状态码为 1 | 1 | FF | 否 |
| 命令号不匹配或直接收到类型 1 | 4 | 00 | 否 |

成功或失败后注入另一条完成事件，原编号未被覆盖。独立回放原厂 9EE8 到 EndTransfer 参数组装处，编号 FF 跳过组装，00 会参与组装。这段回放未调用硬件。

XDCI 对 startEp0Out 和 stopEp0Out 的两个入口各回放 256 个字节值，只有 FF 走未持有资源的分支。类型 1 成功弹出活动 TRB 后写 FF。编号 00 本身不能判失败。另在 CMDACT 从首次读起即为零、日志关闭、命令 6 的模型下，四次读取后返回如下结果。DD 的 7 字段记录首次读取，状态判定用的是后一次读取，真实硬件上两者可能不同。

| 最终状态位 12–15 | 返回 | DD 字段 |
| --- | --- | --- |
| 0 | 成功 | F0000 |
| 1 | E00002BE | F82BE |
| 2 | E00002C9 | F82C9 |
| 3–F | E00002BC | F82BC |

这是从状态到返回值的映射，不能排除其他分支也返回相同错误。DD 镜像已校验，未写入平板。优先观察 F 和 5，再判断是否已进入事件处理阶段。

[原厂实验](../private/d243-work/DD/order.log) · [XDCI 实验](../private/d243-work/DD/linked.log) · [DD 校验](../private/d243-work/DD/verify.log)

### DD 实测

从双接口状态写入 boot_a 一次，发送重启一次。用户确认始终没有横线，手动返回。Mac 第 0.417 秒断开，106.601 秒重新发现设备，107.375 秒确认 Fastboot。期间未采到测试系统 USB 枚举。A 槽 0 次，自动恢复并独立复查为 7 次。

两码校验通过。左码与 D9 相同，右码只记录到 P35C2、01–07、0E、S1 A1 B1、BARS????。照片另见 D8005 和 6801A。四处横线亮点数均为 0，未见 F、5、7 的数值。屏幕短码来自照片转录，不能视作右码内的同期数据。

核对链接后的 QcomDwc3Xdci::sendEndpointCommand。+1D8 调用原生命令，返回后观测路径 +1FC 更新状态，+210 调用 F 字段显示，+244、+254、+264 为 4、E、7，+274 才开始第一条线。因此缺少四条线仅是一次返回路径没有显示出来，不能把 DC 的首次空闲样本套用到 DD，也不能仅据此判定命令超时。移走读写回调中的绘图未恢复枚举。

下一项对照建议保留原生时序，用独立的内存记录分别标识首次、复读、状态读取及命令返回。显示任务无法刷新时应将数据标为缺失，避免把缺失读作 0。

[双码与亮点数](../private/d243-work/dd-trial-BBlXaemu/photo.json) · [屏幕转录](../private/d243-work/dd-trial-BBlXaemu/visible.json) · [USB 记录](../private/d243-work/dd-trial-BBlXaemu/usb.jsonl) · [复查](../private/d243-work/dd-trial-BBlXaemu/recheck.json)

### DE 首次空闲后的复读

原厂运行态 96 组模拟，改变首个空闲值的状态码、前置忙读次数和后续事件状态。轮询在第一次空闲时返回，端点状态随完成事件改变。XDCI 命令 6、关闭日志时，若前三次读均空闲，第四次才取状态。独立改变四处的状态位共 60 组，只有第四处影响返回值。另模拟第 2 次变忙，观察到检查时限及睡眠；第 3 次变忙则走超时返回。实机尚不能假设每次读都空闲。

DE 不新增控制器读取。右码标记 HES2DE。在 EP0 预读后用第 8 个字替换原有 01–20 标记，记录预读、写返回、最多四次写后读取的有效位、忙位及状态码、命令返回和错误。解码字段为 live_de.ep0_trace。缺失的样本解码为 null。未采到 trace 时保留原进度标记。采样按观察到的读取顺序排列，不鉴别并发读取者。B1 后后台检查从 40 轮每轮休眠 100 ms 改为 400 轮每轮休眠 10 ms，仅在数据变化时重画，调度和绘图均可能增加实际用时。

[原厂回放](../private/d243-work/DE/stock.log) · [链接回放](../private/d243-work/DE/linked.log)

### DE 实测后暂停 USB

[双码记录](../private/d243-work/de-trial-FuEj3AnA/photo.json) 右码最后可见 S1 A1 B1，无 ep0_trace。用户确认后续画面无变化，手动返回 Fastboot。不能据此判定最后一次寄存器访问是否完成。[恢复后复核](../private/d243-work/de-trial-FuEj3AnA/final.json) A 槽剩 7 次，boot_a 保留 DE。后续先离线推进触控。

### DF · 2026-12-17

DF 使用原有 DE 二维码格式，标题显示 D243 DF。首次 EP0 OUT 写命令后，前四次已有的 DEPCMD0 读取各自占一行，右码右侧从上到下排列。每行五格，金色为 1，青色为 0。首格是 CMDACT，其余四格是状态码（高位在左）。未显示的行没有可用样本。采样使用原子比较交换抢占独立位置，避免并发读取的状态码按位混合。回调直接写屏，不依赖后台二维码刷新，不增加控制器读取，可能影响命令时序。

镜像 private/hes-d243/hes-w00-d243-debug-v4.img，SHA-256 9bebbef89c8c5b95acfb8dace2074a25d4a1c2933499f5a91989f005250a5f07。重置 A 槽为 7 次，boot_a 写入和重启成功。Mac 首次监测未识别扩展坞下的序列号，已改为遍历嵌套设备并隔离各设备接口。重启初段有观测缺口。

DF 实拍 F24 OK、D8005、6801A、S1 A1 B1，右码旁只见第一格局部青色，无法读出完整状态码。底部 PROCESS SIGNATURE MACHINE CHECK 是调用 proc_process_signature 前打印的标记，不能判定签名失败。监测期间未见 XNU USB 枚举，随后 Fastboot 再次在线，A 槽剩余 0，不能据此判断自动返回。修复后的观察脚本已在实际扩展坞下定位到 Fastboot 设备。

后续 USB 构建保留 24 帧呈现与顺序检查，将每帧主动休眠从 350 ms 改为 1 ms，合计从 8.4 秒降为 24 ms。绘制、拷贝和调度耗时另计。已刷 DF 不含此改动。

### E0 · 原厂 EP0 提交顺序

UFS 读盘已验证 SID 0x60 到 CB0 的路径。USB 的 SID 是 0x40。hes/ufs/handoff138.h 只确认交接时 CB3 空闲，没有取得正在工作的 USB 映射。D243 看到软件侧分段成功不能证明控制器已经读取对应描述符。本轮沿用原映射，不改 SMMU。

在 private/boot-input/volume1.fv 中核对 UsbfnDwc3Dxe 后，用 hes/scripts/test-stock-order243.py 回放真实指令和模拟寄存器。新增断言覆盖 SETUP 准备后的 0x99EC 和写命令前的 0x9154，两处均调用 0xBE3C 的 DMB SY。顺序是屏障、C800、C804、C808、屏障、C80C。XDCI 的 prepareControlTRBs +130/+144 及 sendEndpointCommand +1CC/+1FC 使用 DMB ISH，参数寄存器写入顺序相反。原厂运行态空队列命令 0506，XDCI 为 0406。

E0 在第一次 EP0 OUT STARTTRANSFER 转发前和命令寄存器写入前补 DMB SY。保留 XDCI 参数顺序、等待、IOC、返回码及 DF 采样。屏障不会清理缓存，也不能修复无效地址。彩条每帧主动休眠改为 1 ms。时序变化可能影响对比，尚不能归因。

E0 已刷 boot_a，SHA-256 a0eaa696dc146c26ea83c3f786b1ed55b9cf2df5e85cb4b8ffc1f72e783706d9。链接结果 sendEndpointCommand 包装 +19C、writeReg 包装 +44 均见 DMB SY。A 槽重置为 7。Mac 全端口采样，重启后 0.52 秒断开、63.37 秒同端口恢复 18D1:D00D，接口 FF/42/03，fastboot devices 确认。中间没有采到 XNU USB 设备。未确认是否人工干预或是否进入 EP0，不能认定这两处屏障解决了问题。

E0 双接口复测。未重刷。确认 KBL ADB 与 Fastboot 同端口后重启，0.52 秒断开，86.86 秒回到 Fastboot，A 剩余次数从 6 变为 0。照片 A5030085、D8005、6801A，右码旁首格部分青色，说明 EP0 首次写后采样 CMDACT=0，未得到完整返回状态。未采到 XNU 枚举，增加屏障未解决此现象。

### E1 · 首次提交前的 USB 路由

复用 hesRoute，默认 UFS SID 保持 0x60，在首次 EP0 OUT STARTTRANSFER 前读取 USB SID 0x40 的 GR0 流匹配。仅读寄存器，不修改路由，不访问目标上下文。S 行替换 D。左值最高位十六进制数字为状态，位 27–20 为匹配数，低 18 位为首个 S2CR 的类型及上下文信息。状态 4 为无匹配且 USFCFG 置位，5 为无匹配且该位清零，6 为多重匹配，7 为故障路由，8 为转换，9 为直通。右值位 31 表示 TRB 地址高 32 位非零，位 30 表示超出 36 位，位 27–24 为地址低四位，位 20 为 USFCFG，低 16 位为全局故障寄存器低位。采样发生在提交之前，不能当作本次传输的故障记录。

E1 6d44b593e5bac53f0a4fd1373db31a631aa93c36b7ec800ebd493dddf65c72b0 已刷 boot_a。A 槽恢复为 7 次，双接口状态下 fetch super、发送、写入与重启成功。0.53 秒断开。

E1 实拍 S 40000000 80100000。首次提交前 SID 0x40 没有匹配项、USFCFG=1，采样时全局故障低 16 位为零。TRB 地址大于等于 4 GiB、小于 64 GiB、16 字节对齐。Mac 第 102.12 秒重新看到 Fastboot，A 槽剩余 0，期间未见 XNU 枚举。结合 D60.md 第 568 行的 D135 实拍，PlatformInitialize 前槽 3 指向 CB3，之后匹配消失。prepare_sec112.py 只为 UFS 条件保留 0x60。E1 没有采到传输后的故障综合信息，不能证明此次停顿的唯一原因。

E2 源码在首次 EP0 OUT 提交前遇到无路由、故障或不确定读数时，返回 kIOReturnNotReady，记录 5E20x 并阻止本轮剩余 STARTTRANSFER 重试。模拟状态 0–7 均未进入原生提交，含重试。尚未刷入。下一步需要将 XDCI 事件环、TRB 和 SETUP 缓冲区接入独立 USB DMA 域。不能仅保留固件的旧页表，Trial192 的两页演练没有发布给原生 XDCI。

### daily2 源码对照与移植

本地 [参考目录](../private/ylp-daily2/) 保留原路径和许可，199 个文件，5,209,350 字节，按原包 SHA256SUMS 逐个核对。项目 7cccfbccbc247792548d4c80029a60c93fdcc89d，内核 81aaf44bf54aca738868d7b859eb66b18802861b。目录仅作参考，未加入内核链接。三份 ylp181h UFS 文件与已有 private/ylp181cf 逐字节相同，沿用原件。

- kaanapali.dtsi 的 usb@a600000 使用 apps_smmu SID 0x40，掩码 0。HES 的 private/running.dts 第 34576 行也是 0x40/0，属性位于 dwc3 子节点。YLP 限定 HS peripheral，HES 支持 OTG 和 SuperSpeed Plus。不能直接替换设备树。
- Linux drivers/usb/dwc3/core.c 第 525 行及 gadget.c 第 4919 行使用同一 sysdev 的 coherent DMA 分配。ep0.c 第 77 行使用 DMA 地址拆分命令参数。Linux 依赖 IOMMU 框架分配域，不能从 DTS 得出固定 CB3 所有权。arm-smmu.c 的 ylp_map_frame 是显示映射，不能给 USB 套用。
- [HES 首包适配](usb/xdci_setup243.h) 将事件环和 TRB 分开放在两个映射页。SETUP 数据在第二页偏移 64，沿用 XDCI 控制字 0xC23。提交及回写前复核四页页表、两页数据、域标识和物理地址。只处理单个 EP0 OUT 完成事件。17 个模拟场景与 USB 页面测试通过，arm64e 编译通过。调用方仍需持有页面直至停止 DMA 并完成失效处理。尚未接入真实 XDCI 分配和中断分派，也未启用硬件路由。
- Linux core.c 第 2605–2616 行休眠时阻止事件处理、排空共享中断，2682 行核心恢复后再开放。gadget.c 第 4741 行在访问寄存器前检查。HES 的电源回调时机和 SPI 165 共享分派需另行对接。

### E2 · 启动前路由检查和首包页面生命周期

将 SID 0x40 的检查提前至原厂交接预检之后、板级启动和发布 XDCI 之前。状态 0–7 进入正常倒计时路径，A 右 A5090085、E 左 E200000x，x 是路由状态。状态 4 表示未匹配且 USFCFG 置位。此时不会提交 SETUP。状态 8 或 9 只表示路由类型，不能证明映射归属。现有 EP0 提交前复查仍保留。

SetupDomain243 在同一对象中持有四页页表、事件页及 TRB 页，检查域标识、代次和六页归属。挂接返回后重新核对页表。已尝试挂接的页面仅在平台确认停机、解除路由及失效完成后释放，失败时由原对象保留以便重试。8 个生命周期模拟场景、17 个首包场景、UsbPages 和诊断码回放通过。arm64e 编译仅覆盖编译检查入口，不代表真实平台已接入。

尚缺提供真实 CB3/ASID3 独占、挂接、事件应答和停机回收的 XNU 平台实现。当前硬件状态预期为路由拒绝，仅刷 E2 不能恢复枚举。此次未打包或刷入。

E2 候选已打包，private/hes-d243/hes-w00-d243-debug-v4.img，SHA-256 2542955f15822d60aebadcb16f017b21b5c08fb7166e29f376c79079b5859ff5。E1 回退件 private/d243-work/E1-6d44b593.img。未刷入。

A509 时 E 左为 E2 SS P M RR。SS 为 Start152 交接阶段，P 为本地 CB3/ASID3 预留进度，M 为实际 XNU 私有页检查，RR 为路由状态。E2575904 表示 SID 0x40 无匹配、交接与本地预留释放完成、四页页表及两页数据建表和撤销均通过。E2000004 表示未进交接试验。SS=3F 表示本地互斥失败。M=1/2 分配失败，3/4 地址查询或映射失败，5/6 描述符准备或复核失败，7/8 页表审核或撤销失败，A 释放检查失败。该分支不发布页表、不启动 XDCI，不要求出现 USB 枚举。链接内核已确认包含 checkSetupPages243<XnuPages> 和 XdciSetup243::valid。

E2 实机结果：2542955f 已刷 boot_a，KBL 双接口启动。照片 A=00000038/A5090085，E=E2575904/80008001。交接阶段 57，本地 CB3/ASID3 预留与释放进度 5，XNU 私有页表建立、核验及撤销结果 9。SID 0x40 仍无匹配，USFCFG=1。未发布硬件页表，未启动 XDCI 或提交 SETUP。Mac 第 0.35 秒断开，63.30 秒确认同端口 Fastboot 回连，A 槽剩余 6 次。下一步仍需平台实际授权和挂接，不能把本地预留当成硬件所有权。

### E3 开发进度（未打包）

hes/usb/cb3_243.h 复用 UFS ContextIO 和 syncAsid。SetupSession243 在外部平台独占锁下持有槽 3、SID 0x40、CB3、ASID3。只接收已停机且事件环为空的 DWC3，采用两页私有映射和屏蔽中断的轮询事件环。仅处理单个 4 字节 EP0 完成事件。未确认停机、撤销路由、同步和恢复寄存器时，调用方必须保留会话及授权。模拟已覆盖高地址页表、SETUP、停机失败和同步忙后重试、事件环和注册表恢复。arm64e.cpp 显式实例化通过编译检查，未链接进启动镜像。

实机接入缺口：Detach139 只记录 FreeContextBank 后的位图。Start152 写入本地 Registry 的只有实例、寄存器和 SID。未找到提供独占域、代次和物理页归属的 XNU 平台分配器。不得将 rel139 当作授权。还需在原生 XDCI 初始化事件环之前取得平台域，并接入 EP0 命令、事件分派及后续数据阶段。E2 首次 STARTTRANSFER 拦截点已晚于事件环配置，不能在那里替换活动环。当前未刷机。

### E3 候选（未刷）

private/hes-d243/hes-w00-d243-debug-v4.img，40902656 字节，SHA-256 630203c662dccbb630c9ad4ae886d5c6b4e445cec8e7e86e71d685c9af77adb3。E2 回退件 private/d243-work/E2-2542955f.img。已完成内核链接、镜像回读和摘要检查。模拟覆盖预发布挂接、无主机超时及回收，实际枚举未测。

路由状态 4 且符合 D183 双停用样本时，在发布原生驱动前进入一次性 EarlyUsb243。该试验假定专用 RAM 启动期间只有本平台管理释放的 CB3 和 ASID3。检查 IOService、保留路由、控制器及六页分配记录，仍不能排除未登记的固件并发访问。将修改 SMMU 和 USB 硬件，若无法完成停机或失效则保留内存到重启。USB2 临时测试标识 1209:0001，仅 EP0，空闲轮询预算约 2 秒。不会提供 ADB 或桌面。

E 左 E301 入口条件未满足，E302 重入，E303 路由不符，E304 控制器未停稳，E305xx 挂接阶段，E306xx 控制传输，E307/08 复位准备或等待失败，E309 交接失败。E306 第三字节 0A 等待连接，0F 总线复位，11 已提交 SETUP，20–27 或 30–37 为命令错误，40/41/50 分别为端点事件、已有地址、已配置。低字节 bit7 置位表示回收异常。C0 前缀沿用原厂初始化错误码。

E3 实机 630203c6 已写入 boot_a 并重启。Fastboot 不支持预取 super，boot_a 发送、写入及重启均 OKAY。Mac 在 0.40 秒断开，63.47 秒同端口回连 Fastboot，剩余 6 次，采样未见 1209:0001。照片 A5090085、E3050300。SMMU 页表寄存器回读、ASID3 首次同步及停机检查通过，向 SCTLR 写入 0x1067 后，控制字回读、配置复核、路由复核或持有检查之一失败。未写入 S2CR/SMR，未提交 SETUP，无回收失败位。D170、D171 验证过 0xE1，未验证 0x1067。下一版需区分四项并记录真实 SCTLR 回读，保留故障保护。

### E4 候选（未刷）

private/hes-d243/hes-w00-d243-debug-v4.img，40902656 字节，SHA-256 b00a651129220ca1df27ed850c52a1f7cac576e6326595bd4046dea5e1a61416。E3 回退件 private/d243-work/E3-630203c6.img。模拟、内核链接和镜像摘要检查通过。

CB3 用 0x1027 请求转换和故障记录，轮询模式不打开故障 IRQ 或停顿。D170 的 0xE1 只验证无设备路由的开关。E4 试验允许两次一致的 0x21、0x27、0x1021、0x1027，实际支持哪些位仍待实机确认。运行中若控制字改变则停止提交。E3 的根因未证实。

C 行为两次 SCTLR 回读，D 行为 FSR 与 EP1、EP0 命令低 16 位拼接值。E40530xx 为控制字不符或不稳定，31 为配置，32 为路由，33 为持有检查，34 为故障或控制器未停机。E406 沿用 E3 的 EP0 结果码。保留 E3 独占假设和硬件风险。

E4 实机 b00a6511 已写 boot_a。Fastboot 预取 super 不支持，boot_a 发送、写入和重启成功。Mac 0.40 秒断开，64.08 秒同端口回到 Fastboot，A 槽剩余 6 次，未见 1209:0001。照片 C=27/27，D=400/00020006，E=E4062500/80008009。CB3 和路由挂接成功，事件环收到了连接完成，首次 EP0 OUT STARTTRANSFER 进入 Command163::rejected。D 右只保留两个端点低 16 位，无法确认资源索引。下一步捕获命令完成瞬间完整 32 位，区分状态异常和资源索引为零。

### E5 候选（未刷）

private/hes-d243/hes-w00-d243-debug-v4.img，40902656 字节，SHA-256 7b01fbc77295c63c0e986cbd527d8d28ba33cbb599b77c7d1005a46aa69cc97d。E4 回退件 private/d243-work/E4-b00a6511.img。

daily2 drivers/usb/dwc3/ep0.c 第 1131–1136 行明确允许 EP0 OUT 资源号 0。Command163 保留命令码、状态、超时和 IN 索引检查，用 active 独立记录在途状态。零索引 OUT 模拟跑通读描述符、设地址、设配置和 96 字节报告，IN 零索引仍拒绝。B 左为首次完成轮询的 OUT STARTTRANSFER 全值，B 右为最后事件，D 右为最近一次完成轮询的 STARTTRANSFER 全值。E506 沿用 E406 阶段。E4 未记录高位，原因尚待实机确认。内核链接和镜像回读、摘要校验通过。

### E5 实机 USB 枚举成功

7b01fbc7 写入 boot_a 并重启成功。Fastboot 不支持预取 super，未写该分区。Mac 同端口 0.39 秒断开，33.71 秒识别 1209:0001，33.83 秒出现接口 0（FF/00/00），37.06 秒断开，67.25 秒自动回到 Fastboot，A 槽剩余 6 次。照片 B=00000006/0000C042、C=27/27、D=400/6、E=E5065000/80008008。确认 EP0 OUT 零索引有效，设备完成 SET_CONFIGURATION，无回收异常标志。本轮是独立 EP0 限时枚举，未验证报告读取、持续通信、ADB 或原生 XDCI。

### E6 候选（未刷）

private/hes-d243/hes-w00-d243-debug-v4.img，40902656 字节，SHA-256 887b2b55a9d7eb209a7ff0496fe3f9496fcf6e8c1494e594616ee04c9d5ea7ce。E5 回退件 private/d243-work/E5-7b01fbc7.img。

配置后最多再轮询 80000 次，空闲每次 50 微秒。Mac 在重启前启动 python3 -B hes/scripts/watch190.py --serial ${ANDROID_SERIAL} --e6 --seconds 110，限定同端口 1209:0001、接口 0 FF/00/00。临时编译 IOKit 只读程序，间隔 100 ms 读取五份 96 字节快照，检查 HES243 前缀、E6000243 标记、CRC32、序号和轮询计数。包括启动帧状态、交接阶段、驱动加载位、CB3、DSTS、传输命令、设备地址与配置。没有开放任意内存读取或系统控制。这是限时状态快照，不含完整控制台日志。B 左为已完成回传次数，E60651 表示至少完成一次，E60650 仅配置成功。镜像校验和五次模拟控制传输通过，实际 Mac 读取待测。

### E6 实机连续回传成功

887b2b55 已写入 boot_a 并重启。Fastboot 不支持预取 super，boot_a 发送及写入均 OKAY。Mac 在 33.77 秒识别 1209:0001，33.89 秒发现接口 0，连续收到 5 份 96 字节报告。CRC 全通过，序号 0–4，tick 9187、10142、11130、12155、13133。帧状态 8，帧数 24，交接 0x57，loads 0xC4，SCTLR 0x27，FSR 0x400，地址 6，配置 1。41.19 秒断开，71.14 秒同端口返回 Fastboot，A 槽剩余 6 次。已验证限时 EP0 诊断快照，未覆盖完整启动日志和桌面。

### 切回系统根卷启动

已核实 D8 候选 private/ufs-active.leGfqd/D8.img 的 SHA-256 为 c3d72a6472f4301500c6a82f91373cc6d1651399573b0fd26d1451779d28330b。尚未刷入。D8 的 hes/display/batch.inc 第 79–92 行要求槽 3 为 0x40/0x20003、USB 匹配数为零且仅有两个有效流。E6 运行时使用 0x80000040/3，会触发读盘保护，hesReadPages 将错误锁存到 storageFail。因此本轮保持 D8 原有路由，禁止直接并行启动 E6。如需回传，应在读盘前完成 USB 撤销，或设计双方共同持有的映射并在整个读盘期间核对。D8 的 P 为含预读的累计页数与最近 LBA，E 为 PID 1 调用数、fcntl 子命令和空闲秒数。达到 1900 次后面板停止更新，不代表桌面已启动。

D8 实机已刷入 c3d72a64，目标 ${ANDROID_SERIAL} 当前槽 a。fetch super 不支持，boot_a 发送、写入、重启均 OKAY。Mac 第 0.66 秒观察到端口断开。未启用 E6，需以实拍判断 launchd、登录界面和桌面状态。

D8 首张照片 B=1/1、C=6/0，P=000043FD/03A671BE，E=00000036/00610000。根卷与缓存检查通过，第 54 次系统调用正在处理 F_ADDFILESIGS_RETURN，空闲 0 秒。180 秒端口观察未回 Fastboot。尚无桌面证据。

后续源码修改（不在已刷 D8 中）：HesWindow 对跨越预读尾部的请求复用缓存前缀，只读取剩余页，仍逐页核验。在 3 个卷的 8/12 页模式模拟中，4 页请求命中前两页时底层只读后两页，损坏缓存与后缀读取失败均拒绝交付。test_window_io.py 共 942 次回调通过，实际启动耗时收益未测。

D8 第二张实拍 P=00050395/03A51F95，E=00000138/00610000。累计 328597 页，约 1283.6 MiB。PID 1 从第 54 次调用推进到第 312 次，当前未观察到持续空闲。底部 256 后改为稀疏输出，不能据此判断卡死。D8 在第 256 次调用后不再因长时间无进展自动重启。private/d105-work/dyld.txt 显示 81 个子缓存，无法仅凭累计读量估算启动百分比。

后续 hes-init-progress.patch 在两处成功 EXEC 通知及退出路径增加 WindowServer、loginwindow、Setup Assistant、Finder、Dock 记录。仅在早期屏幕日志仍可用时显示，进程执行不证明桌面显示。新增补丁在当前源码上试应用成功，未编译或刷入。

### D9 合并启动

D8 后续自动重启，用户手动回 Fastboot，原因未确定。D9 已编译并打包上述进程记录和读取优化。HES_JOINT_USB=1 配合 HES_ACTIVE_BATCH、HES_SYSTEM_ROOT、HES_DATA_ROOT 启用。根卷和缓存就绪后启动独立 USB 线程，CB3 路由切换与 UFS 请求互斥，原始路由快照保留。模拟测试覆盖正常接入、根表变化、CB3 故障、其他路由变化和恢复。主机 watch190.py --d9 按端口读取带 CRC 的 PID 1 调用数、页数、末次 LBA、读盘错误、fcntl 和 USB FSR。USB 为限时诊断接口。构建时用 CCC_OVERRIDE_OPTIONS='#+-Wno-incompatible-sysroot' 关闭跨目标 SDK 警告。private/ufs-active.leGfqd/D9.img SHA256 b6e8b50dddaccf4bf98ba59000c1785430c552958fd682e0796c1c0d9e0ad779。尚待实机确认。

D9 已刷 boot_a 并重置 A 槽，实拍 B=1/1 C=6/0。private/ufs-active.leGfqd/d9.log 记录首次观察第 63.973 秒 USB 枚举，PID 1 从 39 推进到 659，最后 tick=300833、页数 642020、fcntl=50、storage_error=0，随后断开，符合配置后 300000 tick 限时。第二段观察重新计时。未确认桌面。

### DA 至 DC 启动故障定位

D9 后续用户确认循环重启。DA 延长 USB 观察期，private/ufs-active.OTRdyU/da.log 显示第 1021 次 PID 1 调用附近进入 panic，未记录 GUI 进程执行。361 是最后一次采样的 bsdthread_terminate，不能据此推断原因。

DB 的 private/ufs-active.Io9OrH/db.log 收齐 17 段首条 panic，原文为 userspace panic: boot task failure: mount-phase-1 - exited due to SIGABRT。只读检查 26C5035r 的 /sbin/launchd 内嵌配置确认任务为 /sbin/mount -P 1，RequireRun 和 RequireSuccess 均为 true。具体中止程序和原因待查。

DC 在首条 panic 后追加第一次子进程 abort_with_payload 或 SIGABRT 发送记录。该记录可能属于其他子进程，需核对名称和原因。private/ufs-active.jWMdqr/hes-d121/hes-w00-d121-debug-v4.img SHA256 d2beae59a6b48706b0a255028b2775d9acc950c434c8bf94e8bf73133d7cb913。首次尝试时平板已离开 Fastboot，未写入。再次连接先确认槽位，保留 Android 所在槽。

### DD 只读根卷与启动日志

2026-12-17 更新 UniXNU 036dcad、XnuPrelink cece654、Sheng d2e65cc、NativeMetal 9ab2d5a。对照 Sheng 和 Iceland 的 macOS 配置发现此前只有 apfs-boot-shim=1，未提供配套 addon。DD 使用上游 build_boot_shims 编译只读根卷专用 apfs_boot_util，原有三个信任模块内容保持不变，追加单个辅助程序 CDHash。仅适用于内核挂载 Data 且只读 System 无需其他角色卷的布局。实机需检查 data_status、shim_status、addon_failed 和后续进程，不可仅凭参数确认挂载。

参考 sqlsec/Snapdragon-Hackintosh b7eb8dd 的 0018、0019 补丁诊断思路。HES 保留签名校验和 UFS 只读限制，使用 256 条、每条 96 字节的内存队列。早期 PID 小于 128 的 exec、退出、挂载和 spawn，以及 mount/apfs 失败路径、部分中止调用栈、异常信号退出。队列竞争或覆盖会增加 dropped。DD 每条四段，DE 回报挂载与丢失计数，DA 回报进度，DB 优先回传 panic。非完整控制台日志。USB 实机高频读取稳定性待测。

private/ufs-active.qVz1W0/hes-d121/hes-w00-d121-debug-v4.img SHA256 b9b0dd8d06ab99df31d9a8fbe5f14ed384e1f0e399f29c3b25b04f2e7673a9c5，已校验，未刷入。先在 Fastboot 核对序列号和槽位，启动 bash hes/scripts/record-boot.sh ${ANDROID_SERIAL} 1800。仅记录原端口，无刷写或重启。输出 private/boot-log.*/raw.jsonl、live.txt、events.txt、error.log。可随时 python3 -B hes/scripts/boot-events.py < raw.jsonl 恢复摘要。USB 断开期间无数据。离线测试 python3 -B hes/scripts/test-boot-events.py。

### DE、DF

DD 原始记录 private/boot-log.FofrJ0/raw.jsonl 仅 704 个有效样本，事件 1 缺段 0、2。DE 的 preparedSeq 避免同一 delivered 多次推进分段。DE 已刷入，private/boot-log.SwzVBv/raw.jsonl 显示 inflate=0 write=16 read=0 match=1 bytes=33616，源文件回读内容及权限匹配。src=0 dst=0 same_vnode=0，不能单凭路径验证挂载层文件身份。fsck 和 fsck_apfs 均退出 0。大量 FeatureFlags 缺失查询导致 dropped=32。首条 panic 为 applekeystored[11] exited -- exit reason namespace 2 subcode 0x6，末尾 applekeystored pid 11 call 328。原有 mount-phase-1 panic 未重现。连续读取拖慢缓存扫描，实测以间隔采样恢复速度。DE 中途有意暂停过 Mac 轮询，未暂停平板。

DF 镜像 private/ufs-active.ViSkXS/hes-d121/hes-w00-d121-debug-v4.img SHA256 2bb64905e4a550bdf4dfa609998e1abcb078f103c1116b57c2b22de03df7825c。接入上游 AppleKeyStoreState 和 Iceland 的软件探针，非硬件保护，仅限测试。启用 offline-key-events=1 aks=1，添加 AKS 注册与前 12 次调用统计。过滤 FeatureFlags 的 ENOENT。验证编译、镜像摘要、内核符号及配置，尚未实机确认。watch190.py 在已知早期缓存扫描中改用 15 秒间隔，之后恢复连续采集。

### E1 离线整合

见 [SM8850-E1.md](SM8850-E1.md)。尚未刷入。

### E2 只读多路预读与自适应 USB 采集

见 [SM8850-E2.md](SM8850-E2.md)。仅离线验证。

### E3

见 [短跳读与重连](SM8850-E2.md#e3-短跳读与重连)。离线校验通过，未刷入。

### E3 刷机前复核

private/ufs-active.GzCKRz/release 已准备候选和独立原厂 boot_a 备份。详见 README.md、preflight.txt 和 SHA256SUMS。未刷入。

E3 实机已写入 boot_a，A 槽激活、重启成功。private/boot-log.pgvpQR/live.txt 记录 AKS stage=3 status=0、EN0 state=1，两次 apfs_boot_util 均退出 0。applekeystored PID 11 调用 328 后 SIGABRT，仍触发 panic。priority-26 至 28 保存用户栈，163.876 秒 USB 断开。未确认桌面。

### HES-W00 E4 刷机前复核

E3 的 applekeystored 用户栈减去 0x1171000 并回退一条指令，得到 0x10002e090（abort）、0x10000f964（sandbox_init 失败分支）。反汇编见 private/boot-log.pgvpQR/aks.asm。系统卷有 com.apple.applekeystored.sb，E3 内核缺少 com.apple.security.sandbox。

E4 加入原版沙盒组件，增加 MAC 策略调用和 applekeystored 错误记录。离线检查已通过，见 preflight.txt 和 SHA256SUMS。HES-E4-boot_a.img 为候选，HES-original-boot_a.img 为原厂备份，仅对应本机 boot_a。复核命令为 python3.14 -B hes/scripts/preflight-e4.py。

实机待验证。记录启动全程，检查 applekeystored 是否仍退出、AKS 是否被打开、WindowServer 和 loginwindow 是否启动。

### E4 实机

private/boot-log.1jjrip/flash.log 确认 boot_a 写入、激活 a 和重启成功。63.858 秒 USB 枚举。live.txt #175 Sandbox err=2，#176 Sandbox err=0，#177 dslocal 路径 open err=2（路径截断）。priority-25 applekeystored status=1 sig=0，未复现 E3 的 SIGABRT。随后运行 BootCacheControl、usermanagerd、init_featureflag 和 auearlyboot。尚不能认定钥匙串可用。

E4 后续记录中 priority-216 为 EXEC 107 WindowServer，未见 loginwindow。最后一次采样 tick=94650，storage_error=0，panic=False。529.390 秒 USB 断开，605.808 秒再次枚举并重置序号，645.494 秒进入 fastboot。用户确认自动重启。117 次 EndpointSecurity 调用均返回 103，无法单凭此判定重启原因。

### E5 组件核对

以 upstream/profiles/os/macos-27.3-26C5035r/profile.toml 的 kernel.prelink.roots 为准，保留上游四个显式排除项。用 python3.14 -B hes/scripts/audit-hes-components.py <kernel.macho> 检查预链接元数据和可执行入口。E4 的对照结果在 private/boot-log.1jjrip/components-e4.json。组件进入镜像不保证硬件匹配或服务已加载。

### HES-W00 E5 更新后候选

使用 private/ufs-active.EfjM6Y/release，SHA256 前缀 737b724bee47b78d。旧版 private/ufs-active.PQ6OTf 仅用于对照。仅适用于目标机 boot_a。原厂备份与候选已分开校验。尚未上机。

UniXNU 5bb4488，Sheng 6631a6b，NativeMetal 91d38c1，ShengHidInput d283092。ArmCpu 1e2da72 保留本地 SPI 改动。上游 70 个指定组件及依赖共 88 项，打包元数据 89 项。已验证代码入口和无代码驱动匹配规则。排除项见 preflight.txt。为容纳开发内核，关闭 CONFIG_XNUPOST 并缩短日志源路径。新版启动页表为 34 页。上游 macOS 配置新增无 SEP 的 insecure_hpr 默认项，候选限开发调试使用。

保留单 CPU、定时器刷新、易失性 Data。没有启用 Sheng 的硬件垂直同步、深度空闲或持久化并行读取。ShengUfs 主机测试和 HES 窗口读取测试独立通过。待实机验证自动重启、EndpointSecurity、WindowServer、loginwindow。离线复核命令为 python3.14 -B hes/scripts/preflight-e5.py private/ufs-active.EfjM6Y。

### E5 实机重启

private/boot-log.GSsMNX/live.txt 记录 EXEC 73 opendirectoryd、EXEC 105 WindowServer、EXEC 116 loginwindow，随后 PANIC userspace panic: Failed to open /Search。最后状态 storage_error=0，panic=True，594.13 秒 USB 断开。只读检查 private/hes-data/data.dbr 发现 private/var/db/dslocal/nodes/Default 存在，Library/Preferences/OpenDirectory 缺失。尚待区分首次启动自动生成、配置缺失与服务初始化失败。

### E6 搜索节点与配置

原始 OS.dmg 的 System/Library/Templates/Data 下未提供 Library/Preferences/OpenDirectory，不能凭这一点认定 Data 制作遗漏。System/Library/OpenDirectory/Configurations/Search.plist 存在，487 字节，SHA256 5bf8e06856d538becc769da0d4741c88c6406c1ea72d737e147729f1096613a4。策略要求 /Local/Default。search.bundle 存在。private/boot-log.GSsMNX/od.asm 的 0x100048170 调用 __open_node_or_panic，0x100048830 调用 _odnode_open_name_with_options，返回空时转入 0x1000488b4，0x1000488c0 调用 _od_panic。

E6 在启动挂载阶段由 apfs_boot_util 读取系统默认 Search.plist，按需在易失性 Data 的 Library/Preferences/OpenDirectory/Configurations/ 创建同名文件。通过独占临时文件与 RENAME_EXCL 发布，文件模式 0600，已有配置不覆盖。复制失败保留原启动行为。宿主机使用真实系统卷副本测试，逐字节一致。未修改原 Data 镜像。检查 OD seed 的 renameatx_np 返回值和 OD 事件中的 Configurations、Modules、dslocal 记录。未观察到事件不能单独判定文件缺失。尚需实机验证。

YLP 9551d5d 的 kernel/0001-linux.patch 在 DWC3 恢复时先发布 core 状态再放行事件，适用于未来的电源恢复路径。ylp181h-transfer.inc 仅做描述符分配实验，不是实际 HCI 读路径。本轮不更改 HES 的存储时钟、SMMU 或 USB 电源管理。

### E6 启动重试计数

private/boot-log.dGYtcf 仅捕获 Fastboot 断开和返回。屏幕显示 E6，P 左 0x9A61，E 左 0x749。check118.inc 在 PID 1 调用数达到 1900 后停止更新这两行。签名提示发生在 proc_process_signature 调用之前，不代表校验失败。

private/boot-log.uAZWtq 首次 reboot 7.226 秒回到 Fastboot，current-slot a，slot-retry-count:a 0。fastboot set_active a 后读回 7，slot-unbootable:a no。按用户要求，后续刷入前核对当前槽和剩余次数，写入 boot_a 后重新激活 a 并读回剩余次数再重启。单独重试启动也先核对计数。

### E6 再次重启及离线存储验证

private/boot-log.uAZWtq 中重置 A 槽后 131.135 秒重新枚举。两次 OD seed mkdirat err=1，未观察到配置发布。446.538 秒 USB 断开，用户确认重启。最后样本 tick=69257 storage_error=0 panic=False，不能确认重启原因。

python3 -B hes/system/test_store_layout.py 复核保存的双份 GPT、SHNGROOT、部署记录和 16 GiB 种子。模拟存储区为 [120162687,124357120)，末尾预留 1 GiB。仅测试模拟介质和命令编码，未接入实机控制器。历史分区表不能证明当前区域无占用，实际写入前需读回实时分区表和区域状态。

### E7 实机
private/boot-log.Wh59VV/flash.log 确认 boot_a 写入并重新激活 a，重启前剩余 7 次。63.803 秒 USB 枚举，priority-12/13 和 20/21 分别为 PID 4 和 7 的 mac_vnode_check_create 返回 EPERM 后 mkdirat 失败。尚未确定具体 MAC 策略。

E7 实机记录见 private/boot-log.Wh59VV。WindowServer 已执行，496.806 秒 USB 断开，未捕获 panic。A 槽重试次数从 0 重置到 7。E8 离线候选 private/ufs-active.uPq4V0/release，未刷入。

### HES E8 读取对照

对照 ShengUfs 86a85bb NativeUfs.cpp 和 RamBlock 847e720 NativeRamBlock.cpp。HES 已报告固态介质。参考 RamBlock 设置读请求上限为 1 MiB，保持 8/12 页的底层 DMA 限制。ShengUfs 多槽提交需要独立的描述符、缓存同步和映射验证，未移植到单槽 HES。

HesWindow 的每卷哈希表缓存由 8 个直接映射槽改为 64 个全相联槽，满时按先进先出替换，分配失败时回退到 8 槽。每卷最多多用 896 KiB。仍验证每个交付页。除指定进程外，普通 MAC 成功调用仅记录前 32 次，保留原有错误采集范围。

在仓库根目录重跑以下命令。测试比较同一镜像的实际读取循环，不包含设备等待、系统调度或真实启动时间。

```sh
CHECK_AHEAD=1 CHECK_ADAPTIVE=1 HES_WINDOW_SOURCE=private/ufs-perf-e8/E7.cpp python3 -B hes/system/test_window_io.py
CHECK_AHEAD=1 CHECK_ADAPTIVE=1 CHECK_TABLES=1 python3 -B hes/system/test_window_io.py
CHECK_AHEAD=1 CHECK_ADAPTIVE=1 CHECK_TABLES=1 CHECK_EVICTION=1 python3 -B hes/system/test_window_io.py
```

before.log 与 after.log 各 17118 次回调，底层读取由 15630 降至 13980。特意构造的跨组冲突模式由 512 次降至 260 次。eviction.log 加入缓存替换与损坏检测。
