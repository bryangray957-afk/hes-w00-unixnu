# HES-W00 外接显示器

## F5YoQz 回接记录与 YGn1MX 检查点

[回接记录](../../private/boot-log.i8bd3oin/dp-return/boot/live.txt)中 `DPTRACE 4 3 643 0 0 0 0 0 0` 表示 HPD 有效、引脚分配 C、4 通道，三次均停在板内 AUX 开关选择阶段。还没有发起 AUX 读，不能据此判断显示器不应答。YGn1MX 针对 GPIO44/45、GENI 分频、standby 退出和引脚归还做了修正。仅归还本驱动确实接管的资源。见[开关实现](../usb/HesWcdSwitch.cpp)、[原厂 ARM64 对照](../tests/dp-wcd-stock.py)及[失败回放](../tests/wcd-retire.cpp)。

接回电脑时看 `WCDPATH`、`DPTRACE`、`DPAHIST`、`DPHEAD` 与 `USBSPEED`。确认顺序为开关接通、DPCD 可读、EDID 和链路训练通过、DPU 锁存帧，再核对显示器实际画面。

平板「USB 文件传输.command」顶部有[连接状态](../usb/README.md#插着扩展坞时看实际状态)。收到 HPD 后，需确认 DPU 已锁存首个缓冲才显示时序。第一份桌面直显缓冲被硬件接收后才显示「已接收桌面帧」。拔线后保留的历史数据只发给调试端，不继续显示在状态栏。

日用镜像接入 USB-C DisplayPort Alt Mode，目标为一台外接屏和内屏各自输出。现有证据为离线驱动回放。实机扩展、镜像、声音和热插拔还需接屏确认。

| 阶段 | 来源与实现 | 成功依据 |
| --- | --- | --- |
| 识别 | [PAN 通知](HesAltMode.h)核对端口 0、SVID 0xff01、方向、HPD 和通道分配 | C/E 时 DP 用四通道，保留 USB 2。D/F 时 DP 用两通道，可同时用 USB 3。由端口固件协商 |
| 训练 | [WCD939x AUX 选路](../usb/HesWcdAux.h)、[DPTX0 链路](HesLink.inc) | 训练结果和 DPCD 同时有效，上限 HBR2，按线缆和接收器退档 |
| 模式 | [EDID](HesEdid.inc)、[模式表](HesModes.inc)、[时序限制](HesTiming.h) | 只发布显示器实际报告且通过 DP 带宽、转接器 TMDS 和 DPU 约束的时序。离线覆盖 1080p60、2160p30 和 2160p60 |
| 扫描输出 | [独立显示服务生成器](build.py)、[扫描路径](HesScanout.inc)、[路由](HesRoute.h) | CTL1、LM4/5、DMA2/3、PP4/5、MERGE2、INTF0。内屏的 DSI 和 DSC 不转作外屏。超过 2560 像素宽或 340 MHz 像素时钟时使用双管线 |
| 声音 | [能力和时钟](HesDpSound.inc)、[AudioReach](../daily/HesDpaGraph.inc)、[CoreAudio](../daily/HesDpaHal.inc) | 接收端声明基本音频或支持 48 kHz 立体声 LPCM 后，按需提供声音输出。更换接收端使旧会话失效，显示链路和音频独立计数 |

生成器逐文件核对 [Iceland](../../iceland/package/dp/IcelandDp.c) 和 [Baldur 模式解析](../../UniXNU-baldur/package/BaldurUsbDp/BaldurDpModes.inc) 的版本。扫描分配参考 [Baldur](../../UniXNU-baldur/package/BaldurDpuDisplay/BaldurDpScanout.inc)。构建时校验当前系统 IOMobileFramebuffer 绑定。支持单路 SST，接收端 RGB888。源缓冲可为 BGRA 或 RGBA16F。没有声明外屏 HDR、MST 或固定 4K60。

## 原机 .117 的发射时序

[HesPll.inc](HesPll.inc) 对应原机 `msm_drm.ko` 的 3nm v1 时钟和 v420 通道控制。收到 HPD 后，先完成 AUX、DPCD 和 EDID，再通过 `DP_PHY_SPARE` 传方向和通道数。先设置通道供电再写频率系数和两路 TX。只有五项锁定检查全部通过且 LINK、LINK_INTF 时钟打开，才驱动通道和切换 PHY。每次调电平先写原厂初值，再写设备树给出的摆幅与预加重。已去掉通用表对两个 TX 偏移 `0xc8` 的额外写入，DP PHY 自身的 `0xc8` 仍用于方向和通道数。

[离线对照](../tests/dp-stock-pll.py)调用 .117 ARM64 代码片段，模拟寄存器、时钟请求和锁定应答。与[本机生成的 C 驱动](../scripts/test-dp-link.py)逐项比较正反插、1/2/4 通道和 RBR/HBR/HBR2 共 18 组，每组包括 1 次通道配置、58 次 PLL 与 TX 配置、6 次启动和 12 次时钟就绪后的写入。另比较 30 组有效电平和 18 组非法组合的拒绝。范围为单路、无扩频的配置，不含 HBR3、MST 和 DSC。接收器锁定、出图和回接需看实机。

## HES-W00 单线转 HDMI 或 DP

用户反馈 8eERIU 上插入转接线后无反应，同一根线和显示器在安卓能出画面。这条反馈能验证外屏场景，不能据此判断 U 盘或鼠标的 OTG 枚举。以下改动已做离线检查，仍需实机接屏。

- [通知处理](HesAltMode.h)按 .117 `msm_drm.ko` 的 `dp_altmode_notify` 读取端口、方向和有效载荷第 8 字节。C/E 分四通道，D/F 分两通道。DP 标识、热插拔高电平、方向和引脚都有效时，不再要求另一个字节也给出视频路由。显式冲突、非法端口或截断报文仍拒绝。[原厂 ARM64 对照](../tests/dp-alt-stock.py)覆盖四种引脚分配和两种方向。字段位置亦可参考 [Linux 高通 PMIC GLINK 显示通知](https://github.com/torvalds/linux/blob/v6.16/drivers/soc/qcom/pmic_glink_altmode.c)。
- 先收到明确的外屏接通信号、还没有首份 USB 角色时，允许单独走显示路径。USB 角色随后确认为供电连接时，保持相同屏幕会话。已确认的拔线和设备模式优先，断线清掉旧屏幕。启动时订阅失败，检测到新接入后可重新订阅。该路径不申请供电切换，不启动 USB 主机。
- [角色查询](../usb/HesTypeC.h)区分实际回复长度与后续写请求长度。2.x 连接器的短回复仍要通过报文大小、返回码和有效载荷边界检查。旧版可能把有效的短回复当作通信故障。未采到这次转接线的原始通知，具体阻塞点待定。
- 平板的「USB 文件传输」窗口按当前连接显示最新阶段，依次区分外屏服务、接口启动、AUX、读取显示器信息、模式选择和视频链路。只有控制器已锁存首个缓冲才显示分辨率。拔下转接线后，重新连接电脑可以读上一次训练及换帧记录。

### YLP 的通道选择与 HES 的差异

[honor-ylp-linux 7164134](https://github.com/ydog0654/honor-ylp-linux/blob/716413450530a2bcdeab38847b168a46cbbb83ef/kernel/0087-ylp-dp-altmode.patch#L3299-L3357)中，控制器的通知决定分配 C/E 或 D/F，GPIO60 给出插头实际方向。[HES 的通道控制](HesCombo.inc)在共享 USB 3 时沿用这个方向，独占 DP 时按原厂 PAN 方向配置。两次读 GPIO 相隔 60 微秒，如果引脚配置、输入或当前连接发生变化，就中止本次配置。角色、通道数和 HPD 仍须有效。

- C/E 向外屏分配四条通道，先退出 SS。原厂 .117 `msm_drm.ko` 的 `dp_catalog_get` 为 0x800 选用 v420 的 AUX 和通道配置。独占 DP 时，按 `dp_catalog_ctrl_usb_reset` 写 8 次，先设复位覆盖 0x0a 和模式 2，再完成软复位、方向、上电和解除覆盖。D/F 与 SS 共用时检查模式 3、方向、复位和供电，全程不写共用寄存器。DPTX 复位后只配置一次 AUX，若发现共用配置已变则停止。
- [WCD939x](../usb/HesWcdAux.h)只切换 SBU 和 AUX。检测到 D+ 或 D− 单边接通、非 USB 路由或音频配件时停止切换。
- [链路回放](../tests/dp-link.c)覆盖四种分配、正反插、通知和 GPIO 方向不一致、GPIO 波动、冲突的共用通道、HPD 变化和恢复。模拟的接收端仅检验软件顺序。yRhQQY 和 i96QAL 直连时均没有画面，回接分别报 `E6106307` 和 `E6106318`，尚无法确定显示器端在 AUX、EDID、链路训练或扫描输出中的哪一步停止。

### 与 USB 挂起状态衔接

JKT5Ej 的 `E60B0000` 指向[启动外屏前的通道交接](../usb/README.md#jkt5ej-切换到显示器时退出)。[回放](../tests/dp-link.c)同时覆盖冷态和 USB 刚挂起时留下的 `MODE=1`、`PWRDN=1`。正反插均验证训练成功或锁相失败后恢复原来的 6 个公共寄存器。共享两通道模式不写 USB 公共寄存器。

[构建](build.py)接入本机 .117 `dp_catalog_aux_clear_hw_int_v420` 的异常处理。仅在 AUX 硬件错误时读 PHY 状态并依次写 `0x1f, 0x9f, 0` 清中断，正常应答和 NACK 不做此操作。等待时检查当前连接，避免拔线后继续请求。[原厂对照](../tests/dp-stock-pll.py)覆盖 AUX 清中断和发射时序。

## 从断点判断故障

- [驱动报告](../scripts/daily-report.py)按 `DPALT`、`DPTRACE`、`DPLINK`、`DPHEAD`、`DPDPU` 区分插线、AUX、链路、屏幕服务与 DPU 提交。训练成功和提交成功都不足以证明外屏亮起。
- 重新接回电脑时，`DPHIST` 的 frames_latched 才表示控制器已确认过换帧。`DPAHIST` 的 confirmed_10ms 只表示 DSP 确认了音频块。仍须确认显示器实际输出。
- [驱动回放](../scripts/test-dp-link.py)模拟接收器、拔线及超时，调用构建用的链路和扫描代码。遇到 DMA 没有停稳，保留对应缓冲与页表，不把未确认的页面交给新设备。
- 内屏仍保持横屏。多屏时[方向服务](../scripts/hes-landscape.h)只选择内建显示器或已匹配的平板产品，避免因主屏切换旋转外屏。
