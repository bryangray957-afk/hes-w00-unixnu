# HES-W00 审计复核

按 2027-01-01 收到的《UniXNU-Honor-Win-Pad-Audit-Report.md》正文编号对照 [61b17e2](https://github.com/xiangyongjun/UniXNU-Honor-Win-Pad/tree/61b17e2/hes)。正文的 P1 一直编号到 38，合计 64 项。每个复合问题只算一次。

| 等级 | 已改 | 过渡方案 | 证据不支持原判断 | 合计 |
| --- | ---: | ---: | ---: | ---: |
| P0 | 10 | 0 | 3 | 13 |
| P1 | 38 | 0 | 0 | 38 |
| P2 | 15 | 0 | 0 | 15 |
| 合计 | 63 | 0 | 3 | 66 |

“已改”只描述源码中列出的缺陷，依据是编译、回放、故障注入或真机记录。不能据此认定外设已全部可用。H1yw8V 时有 25 项已改、3 项与证据不符、36 项尚在查。P1-22 已改为逐个 IODMACommand 映射，实机仍需接 OTG 外设验证。没有按报告中三处与平台实现矛盾的建议改动硬件。

[YGn1MX](DRIVERS.md) 已启动 Finder，首连 5 Gb/s。此前 F5YoQz 的客端 macOS 与 Mac 都记录到 5 Gb/s，风扇有测速反馈，面板 60 与 165 Hz 双向切换。上一版 qWxOkF 进入桌面后黑屏重启，原因未定。Qs8sRT 的左右振动有用户确认，蓝牙独立窗口能看到配件，系统页看不到，背灯未亮。旧版视频既有硬件输出也有固件报错。详见[分版记录](DRIVERS.md)。持久 Data 仍停用。

## 内核、设备所有权与数据完整性

| 编号 | 状态 | 修改和核对依据 |
| --- | --- | --- |
| P0-1 | 已改 | [NativeMetal 退役](gpu/hes-a840-retire.patch)按实际全局提交围栏记录在途引用，跨进程提交及回绕不再用本地提交数推断完成。关机、等待失败和未确认解除映射的资源保留到可安全释放。 |
| P0-2 | 已改 | [HesServices](daily/HesServices.cpp) 在启动 ADSP 前统一核对锁、两块 DMA 区、固件和线程创建结果，区分未就绪与启动失败。[SMMU 检查](daily/HesSmmuGuard.h)。 |
| P0-3 | 不采纳 | XNU ARM64 的 [continuation 返回路径](../xnu/osfmk/arm64/cswitch.s) 已调用 thread_terminate。没有证据表明 work 返回会遗留线程。另补了[启动与 HID 注册失败重试](daily/HesHaptics.cpp)。 |
| P0-4 | 不采纳 | .117 的 hn_shell_temp 和 pinctrl-spmi-gpio 对应 GPIO11 供电、GPIO9 PWM，原厂启用为 0x82，停用为 0x02。[寄存器回放](tests/fan-stock.py)支持保留极性。LPG 的 0x46 读回另见风扇项。 |
| P0-5 | 不采纳 | [Baldur](../UniXNU-baldur/package/BaldurUsbDp/BaldurUsb.cpp) 与 [Linux DWC3](https://github.com/torvalds/linux/blob/v6.12/drivers/usb/dwc3/core.c) 均有清 UX_EXIT_PX 的路径。实机已经协商过 SuperSpeed，随后在 USB RESET 退出。维持该位的原策略。 |
| P0-6 | 已改 | [HesRoleCore](usb/HesRoleCore.h) 在已停机的设备角色上使用 DCTL.CSFTRST，新训练的 PIPE 还必须核对空闲端点、时钟与所有权。只有切换主机和设备角色时才做 DWC3 全局与相应 PHY 复位。[接管回放](tests/usb-qmp.cpp)验证已有队列、运行中和失去所有权时均拒绝操作。 |
| P0-7 | 已改 | [设备端](usb/cb3_243.h) 在退出前收回 EP2/3。未确认停止禁止重用。[初始 SETUP](usb/HesSetupReset.h) 只在原租约、未配置且无数据传输的复位中保留。 |
| P0-8 | 已改 | [UCSI](usb/HesTypeC.h) 分开未入队、已发出与复位确认，写失败和无响应进入有界恢复，不重复复位已发出的请求。[模拟](tests/typec.cpp)配合[原厂协议回放](tests/ucsi-stock.py)核对 64 和 544 字节消息。[远端额度](daily/HesSoccpGrant.h)超时只补申请，保留已发送命令的状态。 |
| P0-9 | 已改 | [Alt Mode](dp/HesAltMode.h) 在 UCSI 短暂失去角色时保留独立确认的 HPD。真实断开、转设备端或底层丢失时撤回。[模拟](tests/dp-alt.cpp)。 |
| P0-10 | 已改 | [MCQ](ufs/canoe_mcq.h) 校验标志、状态、标签与大端残量，只有明确整笔未执行的忙请求可重试。隔离 Data CHECK，拒绝不完整的成功响应，修正 256 页计数回绕。[故障注入](ufs/test-canoe-data.py)。未写盘复测。 |
| P0-11 | 已改 | [DRV2 TCS0](daily/HesRsc.inc) 共用事务锁与独立短 IRQ 锁，核对空闲和迟到应答。[共享投票](daily/HesRsc.h) 对电平取高、带宽分量分别取高、使能位合并，拒绝未知或全零基线。[测试](tests/rsc.cpp)。 |
| P0-12 | 已改 | [快速重启](patches/xnu/hes-fb-arbiter.patch) 与系统共用 SPMI 仲裁，映射成功后缓存，失败可恢复。USB 与桌面入口均覆盖。 |
| P0-13 | 已改 | [时限配置](scripts/hes_hygiene.py) 恢复日用两项检查，0x1400 仅保留原 MADVISE_FREE 选项并关闭额外 PMC 采样。早期关中断限值 35 ms，BSD 初始化后从 8 ms 开始记录，禁止抢占净时长从 15 ms 开始记录。[日用保护](patches/xnu/hes-duration-guard.patch)保留 35 ms 硬上限，诊断采样独立启用。[成品 ARM64 回放](scripts/test-hes-irq.py)与[配置破坏测试](scripts/test-hes-hygiene.py)。这两种检查在恢复中断或抢占时判定，不替代硬件看门狗。 |

## 驱动、恢复和构建

| 编号 | 状态 | 修改和核对依据 |
| --- | --- | --- |
| P1-1 | 已改 | [DFPS](display/HesDfps.h) 分开独占权与发包前空闲条件，在途只检查完成和归属。轮询共用总预算，不增加独立等待线程。 |
| P1-2 | 已改 | [HD224](display/hd224.h) 和 [DPU](display/HesDpu.cpp) 允许有限整数倍 TE 间隔，不伪造边沿。锁存、唤醒推进切换，出错恢复厂商页，停止用真实时刻收尾。 |
| P1-3 | 已改 | [面板节拍](display/HesPanelTiming.h) 与[直显](display/fast_present.py) 跟随确认频率，重置预测并按周期计算期限。保留合成器的最高频率上限。六档回放，实机见 60 和 165 Hz。 |
| P1-4 | 已改 | [按键与背光](display/HesDailyIO.inc) 不因短暂的在途命令撤销关屏，真正的后续唤醒优先。覆盖超时、重入和恢复。 |
| P1-5 | 已改 | [PON](package/HesPon.h) 区分拒绝和总线暂忙，[独立按键路径](package/HesKeys.cpp) 也共用 SPMI 锁，按退避策略再探测。 |
| P1-6 | 已改 | [Goodix](package/HesGoodix.cpp) 重建基准清自容历史，连续无触点后缓慢跟随偏移。静默和退避阶段也检查熄屏状态。[测试](tests/goodix.cpp)。 |
| P1-7 | 已改 | [触控交付](tests/touch_delivery.py) 保留失败的抬手报告，8 ms 后优先补发，避免新接触复用未释放的 ID。[队列测试](tests/hid_queue.cpp)。 |
| P1-8 | 已改 | [蓝牙 H4](daily/HesBtLive.inc) 逐条处理合批命令，先识别作废会话。[随机地址](daily/HesBtScan.h) 仅应答成功才确认。丢失应答进入[恢复](daily/HesBtRecovery.inc)，不永久退出。 |
| P1-9 | 已改 | [GENI UART](daily/HesBtUart.inc) 超时先取消再中止，仍忙时不重发。另做切速重查、共享供电和固件迟到恢复。[回放](tests/bt-stock-transport.py)。 |
| P1-10 | 已改 | [RGB 发现](daily/HesRgb.h) 订阅空回复、非默认实例及迟到 SUID，长期低频再查。[QRTR](daily/HesSensorRoutes.h) 注册失败可重试并回滚，灯具缺席不阻断 IMU。 |
| P1-11 | 已改 | [RGB 协议](daily/HesRgbWire.h) 按 protobuf 默认值处理缺失的序号 0，接受多个合法 SUID，跳过未知字段和事件，单项异常不丢弃整批。[原厂回放](tests/rgb-stock.py)。 |
| P1-12 | 已改 | [风扇](daily/HesFan.h) 区分采样忙、失速和过速，冷启稳定期 4 秒。确认断电后仅恢复可重试故障。LPG 子型 11 允许已证实的 0xa4 写、0x80 读，送电前复核占空比。F5YoQz 目标 7,000 rpm，收到多次真实转速。[模拟](tests/fan.cpp)。 |
| P1-13 | 已改 | [双侧振动](daily/HesHaptics.cpp) 按归属申请 EGPIO，支持非 XO 分频，GCC 投票串行化。按[原厂回放](tests/haptics-stock.py)补模拟参数，增益限 64/128、15 ms、保留旁路不强开升压。用户确认有振动。 |
| P1-14 | 已改 | [功放总线](daily/HesAmpBus.inc) 复用已建立的映射并串行化 GCC 投票。[工作线程](daily/HesAudioWorker.inc) 可等待 ADSP 和重试启动、功放读取及服务发布，避免重复构造已注册对象。[模拟](tests/amp-bus.cpp)。 |
| P1-15 | 已改 | [麦克风 HAL](daily/HesMicHal.inc) 用 epoch 校验读回，失步先清零再重新同步。[PRM](daily/HesMicPower.inc) 在 DSP 仍在线时清理投票。[测试](tests/mic-hal.c)。 |
| P1-16 | 已改 | [电量计](daily/HesBattery.inc) 连接迟到有 25 ms 至 2 s 退避，缺项缩短补查间隔，保留占位值过滤。[测试](tests/battery-worker.cpp)。 |
| P1-17 | 已改 | [Wi-Fi](daily/HesJoin.inc) 先在临时对象校验，再去重并保留备用网络。扫描与用户主动连接共用互斥。[测试](tests/join.cpp)。 |
| P1-18 | 已改 | [WCD939x](usb/HesWcdSwitch.cpp) 仅在指定寄存器接受 0xff，保留未完成的归还任务，空闲且归属确认后恢复引脚和时钟。[测试](tests/wcd-retire.cpp)。 |
| P1-19 | 已改 | [QMP](usb/HesQmp.h) 从 .117 时钟表选择有效空闲父源，先关门再切换，避免把停用父源当作恢复目标。[模拟](tests/usb-qmp.cpp)。 |
| P1-20 | 已改 | [角色切换](usb/HesDualRole.h) 保存、清除并按归属恢复 QSCRATCH 设备端位。主机端仍使用 AppleUSBXHCI。 |
| P1-21 | 已改 | [Bulk](usb/HesBulk.h) 将流重启和整机退出的端点停止进度分开，未确认停机时不回收 DMA。[模拟](tests/usb-bulk.cpp)。 |
| P1-22 | 已改 | [私有 IOMapper](usb/HesHostMapper.inc) 仅挂在 HES xHCI，按 IODMACommand 申请和归还。[空页表](usb/HesHostPages.h) 只映射描述符实际引用的 4 KiB 页，隔开相邻区间，排除页表、元数据与保留区。失效超时停止调度并隔离。[分页测试](tests/usb-host-pages.cpp)覆盖 1,301 个碎片和 4,095 个并发区间。[接口回放](tests/usb-host-mapper.cpp)覆盖 8 线程、2,050 次映射、拔线与迟到回调。[角色回放](tests/usb-role.cpp)覆盖不拔线时的失效超时。[原版接口核对](tests/usb-host-abi.py)检查请求池、命令环和数据描述符传入的 mapper。未用真实外设验证。 |
| P1-23 | 已改 | [设备端](usb/cb3_243.h) 用单调期限而非轮次计时，[主机工具](scripts/hes-usb.c) 独占后确认接口状态并恢复正确的备用设置。 |
| P1-24 | 已改 | [DP PHY](dp/HesCombo.inc) 用完整同步屏障保护写后读回与状态轮询。[链路模拟](tests/dp-link.c)。 |
| P1-25 | 已改 | [Iris](video/HesVideoProbe.cpp) 先屏蔽电平中断，再处理引用计数、唤醒和注册失败。[生命周期回放](tests/video-lifecycle.cpp)。 |
| P1-26 | 已改 | [Iris 固件](video/HesVideoProbe.cpp) 核对元数据大小、地址与物理连续性，按成功阶段配对完成和清理，覆盖 PAS 失败。 |
| P1-27 | 已改 | [GMU](gpu/gmu_async.inc) 与 [HFI](gpu/hfi_irq.inc) 用短锁串行化中断和任务代际，CM3 通知不直接算提交完成。[模拟](tests/hfi-irq.cpp)。 |
| P1-28 | 已改 | [NativeMetal](gpu/hes-a840-retire.patch) 后台线程建立成功才允许延迟释放。非桌面进程也能排空 retry、LRZ、VSC 和隔离队列，失败退避。 |
| P1-29 | 已改 | [CanoeRsc](ufs/canoe_rsc.h) 核对共享投票完成状态。七项全零停止写入，Qs8sRT 命中错误 14 且没有报告提档成功。 |
| P1-30 | 已改 | [ITS](ufs/canoe_its.h) 修正共享属性，验证 BASER，清零后设置 PTZ，处理不可缓存降级。[ESI](display/canoe_esi.inc) 启用前失败撤销映射、线程回调与 448 KiB 区域，硬件仍引用时不得释放。 |
| P1-31 | 已改 | [根卷直读](system/HesWindow.cpp) 所有出口按票据归还预读槽，旧请求不会抹去新占用。[并发测试](ufs/test-canoe-stack.sh)。 |
| P1-32 | 已改 | [Fastboot](patches/xnu/hes-fb-arbiter.patch) 准备失败释放 started，成功提交后阻止重复请求。[回放](scripts/test-desktop-reset.py)。 |
| P1-33 | 已改 | [页模式](scripts/hes-pmap-mode.py) 根据 NMOCKFS 和实际目标核对 mockfs_vnops，避免切换页模式后误链旧对象。 |
| P1-34 | 已改 | [故障处理](patches/xnu/hes-daily-safety.patch) 先保存并刷新 panic 日志，仅显式启用时进入 Fastboot，取消串联长等待，至多一次 2 秒延时。 |
| P1-35 | 已改 | [内核日志](patches/xnu/hes-daily-safety.patch) 保护跨核和本核中断重入，在 exec 切换前抓取参数，日用移除 mkdir 刷屏探针。 |
| P1-36 | 已改 | [日用队列](patches/xnu/series) 排除 8 个 D243 探针，历史 EP0 读取也限制为有界长度。[导出检查](scripts/test-hes-sources.py)。 |
| P1-37 | 已改 | [日用板表](board-daily.toml)、[内存检查](scripts/hes_memory.py) 和 [DTS](dts/hes-daily-edge.dts) 统一核对 50 条原厂记录、DMA 区和固件范围。另加[根卷双角色检查](scripts/hes_owner_check.py)。 |
| P1-38 | 已改 | [构建环境](scripts/hes-toolchain.sh) 支持 Python 3.11 以上、CC/CXX、LLVM 和私有输入路径覆盖。离线模拟去掉固定 Xcode 路径，做过非 Darwin 分支模拟。完整苹果系统打包仍依赖 macOS SDK，未在真实 Linux 主机验证。 |

## 性能、边界处理与维护

| 编号 | 状态 | 修改和核对依据 |
| --- | --- | --- |
| P2-1 | 已改 | [扫描输出核验](gpu/HesScanoutAudit.h) 按三槽预算，第三个 FP16 合成面不再耗尽两槽上限。[测试](tests/scanout-audit.inc)。 |
| P2-2 | 已改 | [纹理池](gpu/HesTextureChoice.h) 扣除分离缓存保留量，[桌面适配](scripts/hes_metal_desktop.py) 处理 makeRoom 失败，维持容量限制。[测试](tests/ready-texture.cpp)。 |
| P2-3 | 已改 | [GPU 拷贝](gpu/scanout_blit.inc) 失败时持锁更新计数，锁外配对释放导入映射。[测试](tests/scanout-blit.cpp)。 |
| P2-4 | 已改 | [提交策略](gpu/HesPipelinePolicy.h) 分离导入映射代际，验证活跃句柄与空洞。[分段索引](gpu/HesManifestIndex.h) 覆盖最多 160 个共享句柄。无法证明无冲突时仍等待。[随机回放](tests/fast-submit.cpp)与[主机成本测试](tests/follow-cost.cpp)，不推算实机帧率。 |
| P2-5 | 已改 | [UFS 中断](display/canoe_io.inc) 先清队列 TEPS，再清全局 CQES，最后补读，覆盖并发完成。 |
| P2-6 | 已改 | [UFS DMA](display/canoe_client.inc) 入站前清理并失效，完成后只失效完整独占的缓存行，检查地址、对齐与所有权。[直读测试](ufs/test-canoe-stack.sh)。 |
| P2-7 | 已改 | [DP 时序](dp/HesTiming.h) 支持宽总线奇数 kHz 的小数时钟。[外屏头](dp/HesConnector.inc) 瞬态失败按 250 ms 至 8 s 退避。未重新验屏。 |
| P2-8 | 已改 | [DP 音频](daily/HesDpaWorker.inc) 先发布接收端再启动，停流通知 [HAL](daily/HesDpaHal.inc)，用奇偶序列保护时钟快照。[测试](tests/dpa-hal.c)。 |
| P2-9 | 已改 | [Bulk 字符端口](usb/HesBulkPort.c) 固定截止时间，取消等原请求完结后释放，复核读写就绪。双方向均排空后才复用。[测试](tests/usb-bulk-port.c)。 |
| P2-10 | 已改 | [触控看门狗](package/HesGoodixIRQ.cpp) 清理过期轨迹和方向状态。[SE DMA](package/HesSeDma.h) 使用外共享域同步。[测试](tests/se_dma.cpp)。 |
| P2-11 | 已改 | [ArmCpu](patches/deps/armcpu.patch) 使用设备树 GIC 地址，SPI 仅接受 32 至 1019，移除日用测试符号。模拟遍历 1,024 个 ID。 |
| P2-12 | 已改 | [客端安装](scripts/hes-checked-install.h) 先在私有目录取得对象再验身份和摘要，精简子进程环境。[重启请求](patches/xnu/hes-desktop-fastboot.patch) 由受信工具提交限时单次票据。[USB 文件工具](scripts/hes-usb.c) 检查测试描述符，HSB2 用双向随机数和 HMAC 认证。传输内容仍是明文，主客端需配套。 |
| P2-13 | 已改 | [日用导出](scripts/hes_sources.py) 使用源码清单和独立归档，[XNU](patches/xnu/PATCHES.md) 从 123 份合并为 24 份，[独立回放](tests/xnu-series.py)所得树一致。合并后另加时限保护、本机信息、早期编号发布和外设记录分流四份补丁。[UEFI](scripts/prepare-uefi.py) 分离板级模块和模板，24 种配置逐文件对照。保留完整开发目录中的历史版本。 |
| P2-14 | 已改 | [面板 DFPS](display/hd224.py) 按本机设备树校验 60/90/120/165/185/240 Hz 六档原厂 LP DCS 切换命令并生成 [命令表](display/hd224.h)，[运行时控制器](display/HesDfps.h) 在显示工作循环复用静置判据、以连续 TE 周期确认档位，失败自动恢复并退避。[回放](display/test-dfps.cpp)与 [GUNeI2 实机](../reports/) 记录了确认切换与回退。 |
| P2-15 | 已改 | [服务启动](daily/HesServices.cpp) 不再把灯效供电（PMIC GPIO11）与 ADSP/IPCRTR 启动挂在音频链路成功之后；`HES_IMU` 构建无条件启动 ADSP 探测，音频客户端仍先复核音频图再播放。候选 `M0JBft` 已包含，待实机复验。 |

## 如何复核

- 运行 `bash hes/test-offline.sh` 检查不依赖设备的模拟。准备好 [PORT](PORT.md) 的依赖后运行 `bash hes/test-offline.sh --sources`。日用构建还会检查板级配置、各个驱动以及实际打包的系统卷绑定。
- [USB](scripts/test-usb-dual.sh)、[日用外设](scripts/test-daily.sh)、[UFS](ufs/test-canoe-stack.sh)、[视频](tests/video-iris.py)、[内核时限](scripts/test-hes-irq.py) 分别覆盖协议、事务失败、并发和退出。需要验证原厂二进制的项目在本机使用 .117 输入。私有件不放进源码包。
- 硬件验收以实际转速、可见灯效、可配对设备、主机协商结果、外屏出图、硬解输出增量为准。模拟通过、镜像能解包、设置项能点击都不能替代实测。
