# HES-W00 Adreno 840 内核侧适配

在工作区根目录执行 `bash hes/gpu-check.sh`。本地输入包括 private/live.dtb、private/gpu 下的 frequencies、default 和 fw/，以及下载目录的 UniversalMac_27.3_26C5035r_Restore.ipsw（可用 HES_IPSW 指定）。离线检查不访问设备。依赖 Xcode 工具链、dtc、LLVM objcopy 和本工作区源码。固件及含固件的静态库仅保留在 private。

## 实机差异

### 日用 HWSCHED 时钟门控

[HesClockGating.h](HesClockGating.h) 对照 [HES 原厂模块](../scripts/audit-stock-gen8.py) 的 gen8_2_0_ao_hwcg_regs 和 Baldur 的 gpu_enable_hwcg。HES 的 AO 模式为 `0x02220000`。仅日用桌面 HWSCHED 接管成功后、开放图形客户端前执行一次。[驱动](hwsched_render.inc)要求队列已消耗、退休与 EOP 对齐、GPU 空闲、无故障且默认寄存器窗口生效。P2S 未确认时保留强制时钟。启动日志 `MARK HWS HWCG` 后的结果为 0 跳过、1 完成并回读、2 未知寄存器状态、3 读写失败、4 超时、5 未确认。成功只证明配置写入，不能代替温度或功耗实测。

### 设备与固件

- HES-W00 的 KGSL 节点是 gen8_2_1，基础 ID 0x44050a01。核对了 GPU、GMU、GPUCC、GX、SMMU、AOP 命令库和 ZAP 预留区，GPU SPI 300 对应 GIC INTID 332。用户、LPAC、secure、GMU 的流 ID 依次为 0、1、2、5。secure 未分配给普通 GPU 上下文。
- 已从本机读取四个 gen80200 固件。GMU、ZAP 和一加哈希不同。firmware-test.c 通过一加驱动的 igm_plan 解析 GMU，另做截断拒绝测试。ZAP 校验 ELF 分段、元数据和 8 KiB 区间，尚未执行平台认证。
- 18 个安卓频率和 default_pwrlevel=15 唯一匹配 qcom,gpu-pwrlevels-1。hes-profile.json 每行依次是 kHz、ARC 等级和带宽索引。反序加入关机档后，HFI 默认索引为 3，即 222 MHz。移除一加启动期固定最高带宽与显示保底投票。实机命令库不足以覆盖整张表时停止初始化。
- prepare.py 从 iceland 生成 private/gpu/src 下的板级源码。初始池选 128 MiB，关闭自动启动。保留一加 18 MiB GMEM、6 CCU、三切片假设，切片掩码不为 0x7 时不发布服务。必须在目标实机复核。两轮客户提交检查及 SMMU 故障状态通过后才允许进入可选 Metal 发布和调频路径。
- 26C5035r 的 mac17j 内核缓存解压后哈希与 IOAccelerator 地址计划一致。未验证全部 XNU 符号、虚表、目标模块加载或 GPU 实际运行。

## 构建边界

默认产物 private/gpu/build/adreno740/libAdreno740.a 沿用上游库名，包含 33 个源文件对应的目标文件、荣耀固件及两个地址绑定目标文件。编译使用本机 SDK 和锁定的 XNU 私有声明。external-symbols.txt 列出仍需其他组件提供的符号。此库只用于离线检查，不能作为可加载驱动或启动镜像。

目标构建入口为 hes/scripts/build-hes-adreno840.py --tree <UniXNU 工作树>。该模式需要真实的 IOPlatformExpert.cpo.json，调用一加构建流程重编，不能用 SDK 归档替代。已用 HES 26C5035r 的构建记录生成 36 个目标文件及静态库，日志见 private/ufs-perf-e9/gpu.log。预链接还需配置 CONFIG_XNU_NATIVE_ADRENO、ArmSmmu4K、AdrenoFirmware、AdrenoPM4、ArmCpu、GOP，完成板级启动调用 hes_adreno840_probe。未授权启动时保留禁用状态。未在设备执行 MMIO、时钟、供电或固件加载测试。

当前使用本地 NativeMetal 的 hes/metal-gen8 分支及工作区修改。构建记录的 driver_rev 只标识基线，请以插件文件哈希区分实测版本。GOP 显示回执只验证帧传输接口。

## QdvEAH 原生 FP16 直扫（离线验证）

[成品预检](../../private/ufs-active.QdvEAH/release/preflight.txt) · [28 组模拟与成品测试](../../private/ufs-active.QdvEAH/release/display-tests.txt) · [镜像校验值](../../private/ufs-active.QdvEAH/release/SHA256SUMS)

沿用下方构建命令，当前 HES_DPU=1 产生 hes-dpu=3。原厂 msm_drm.ko 中线性 AB4H 的元素次序与小端 RGhA 一致。check-hes-display.py 对照原机模块摘要、格式表和 VIG 节点核对 SSPP v1 格式 0x23fff、通道顺序 0x03010002 和行距 11520。原有显示初始化、面板时序、色彩曲线和 DSC 保持不变，实机仍需验证颜色、亮度和带宽。

全屏单平面 RGhA 在 GPU 栅栏完成、缓存维护和整帧 6480 个 4K 页面映射后，使用一条 CTL0 刷新提交所有活动分片的格式、通道顺序、行距和地址。退出 FP16 时恢复启动配置。MARK DPU HALF 和 INPUT 仅说明资格及输入参数。RGBA16 表示原页换帧通过驱动读回检查，FP16 仍表示经转换的备用路径。直扫跳过旧的转换统计，缺少 PIX 记录无法推断屏幕颜色。

上次实机 4C1Gos 使用带 -v 的调试启动链。WindowServer 早期已采样帧 RGB 全黑，第 64 帧 84 个非黑像素集中在 (13,10) 至 (23,27)。更换扫描路径不会自动添加启动图标，也不会改变合成器提交的内容。

## BGmgpk 显示候选（离线验证）

[镜像及校验值](../../private/ufs-active.BGmgpk/release/SHA256SUMS) · [成品预检](../../private/ufs-active.BGmgpk/release/preflight.txt) · [显示驱动](../display/HesDpu.cpp)

HES-W00 原机设备树和面板记录匹配 HD224 ver_002，1440×2304，命令模式，拓扑 2/2/1。两路 DSC 共用一个 DSI 接口。原机 msm_drm.ko 的 SHA256 为 86caa0a2822cc3628d148a3024f3b505e2a6a26623f016d1afb922e5acde9f82。核对了 sde_hw_intf_get_panel_vsync_timestamp、sde_hw_intf_v1_get_status、sde_hw_sspp_setup_sourceaddress_v1、sde_hw_sspp_setup_rects_v1 及 sde_hw_ctl_update_bitmask_sspp 的刷新位表。沿用固件时序、亮度和 DSC 参数，不发送面板切档命令。

BGmgpk 构建入口执行原厂设备树检查和驱动模拟。该版启动参数 hes-dpu=2 允许探测后开启直扫。要求 DSI0 帧计数持续推进、VIG 横向无缝覆盖启动帧缓冲、CTL0 无待处理刷新，且显示流独占未启用一级转换的 64 位上下文。保留启动页等址映射。若检测到控制权变化，停止切换。换帧失败时仅在确认地址归属后尝试恢复。不能确认回退时保留页和映射，画面可能停住。

- MARK DPU START 的末项为 1 表示地址转换已就绪。需要 FP16 或 ZERO 换帧记录才能确认寄存器刷新和帧计数推进。仍需肉眼检查屏幕。
- VSYNC 的第二项 1 代表面板时间戳，2 代表接口帧计数。按 60 Hz 目标节流轮询，无独立中断。TE_FAIL 会改试接口计数，TIMER 会退回软件定时器。
- ZERO 仅适用于通过检查的整屏线性 BGRA，直接映射原页面。FP16 先转换到交替扫描缓冲，省去再写 GOP 的整帧复制。局部更新或格式不匹配沿用原显示路径。
- 使用 `python3 -B hes/scripts/frame-report.py < live.txt` 解读采集。原始 DPU 三字段记录用十六进制，PRESENT 单独用十进制计时。缺失记录不能作为成功证据。

构建命令

```sh
HES_DPU=1 HES_AUTO_LOGIN=1 HES_A840_ONLY=1 HES_HWSCHED_RENDER=1 HES_HWSCHED_PROBE=1 HES_PAGE_SIZE=4096 HES_DESKTOP=1 HES_EDGE=0 HES_METAL=1 bash hes/build-hes16.sh
```

## 4C1Gos 差分写屏和自动登录（已实机）

[刷入记录](../../private/boot-log.IZsXmb/flash.log)确认只写 boot_a，恢复 A 槽重试 7。[采集重放](../../private/boot-log.IZsXmb/replay.txt)的同一 USB 会话在恢复监听时缺少 seq 3488–3505，复制 8 像素记录缺失。末次状态 tick=89319 未报告 panic，随后 USB 断开，原因未知。

[写屏对照](../../private/boot-log.IZsXmb/comparison.md)中首帧整写 727.181 ms。第 17 次转换 9.620 ms，比较与写屏障 0.981 ms，零写入。3jWHDB 同编号写屏 731.723 ms。不同启动画面内容可能不同。差分跳过重复写入有效，本轮尚无变化区域非零且小于整帧的写入量样本，不能推算动态帧率。

[帧记录](../../private/boot-log.IZsXmb/frames-4C1Gos.txt)显示 f=5–16 和 24 的首次绘制裁剪覆盖 1440×2304。复制 64 时 sub=hw=31（十进制），仅 (13,10) 至 (23,27) 有 84 个非黑像素。未采到桌面。成品 root.img 账户和设置复核通过。usermanagerd PID 96 报 _gPersonaManager != nil 断言失败，96、397、399、408、414 均以信号 6 退出。未见 Finder 或 Dock 启动，不能确认自动登录。尚未确定断言原因。

运行 python3 -B hes/scripts/check-hes-display.py 可离线对照设备树。HES 非安全显示 SID 为 0x800，掩码 0x2。DSI 偏移为 0x18f000 和 0x190000。Iceland 探测的 0x18e000 在 HES 为 DP，且未覆盖第二个 DSI。实际活动接口和 VIG 分片尚需验证。4C1Gos 使用 60 Hz 软件定时器和 CPU 暂存复制，未启用硬件垂直同步或 DPU 零拷贝。

## GE1aqL 光标出现后黑屏的离线诊断（已刷入）

[刷入记录](../../private/boot-log.depUVk/flash.log)确认 boot_a 发送和写入成功，A 槽重试恢复到 7，已重启。[启动日志](../../private/boot-log.depUVk/live.txt)单独采集。

本轮运行期 USB 于 61.126 秒接通。WindowServer 的 f=4、5、6 均完成，首次 surface transfer 和 swap retired 已记录。[帧报告](../../private/boot-log.depUVk/frames.txt)前 7 次复制均为左上角 (18,16) 到 (38,51) 的 21×36 区域内 271 个非黑像素。第 7 次复制前 sub 和 hw 均从 5 前进到 6，但区域和数量未变。与光标大小和位置相符，未验证形状。USB 在线时查看 BOX 和 PIX，不显示离线诊断文字。

用户观察到光标消失。复制 7 → 8 非黑像素 271 → 0，源 RGB 非零像素同时降到 0，Alpha 非零仍为 3317760。复制 8 在 f=7 成功之后，gen=2，sub=hw=7。复制 16 在 f=15 成功之后，gen=5，sub=hw=f，仍 raw=lit=0。复制 9–15 无整帧统计。到 tick=52937 未见 WindowServer 或 loginwindow 退出。f=6 的 resolve/group/clean 各 1，f=7、8 均为 0。需核对绘制目标和合成输入，不能单凭这些计数断定缺少同步或消隐原因。

同次启动后续记录显示全黑是阶段性现象。主机在采集开始约 314、379、485 秒收到复制 8、16、32 的统计，包含采集延迟。复制 32 时 gen=d，sub=hw=0x51，全部 3317760 个像素非黑。复制 64 时 gen=1d，sub=hw=0x78，3317717 个像素非黑。两次 BOX 均覆盖 1440×2304，首个非黑颜色从 #2d2d32 变为 #898296，GOP 源和目标 384 个抽样点均相符。复制 17–31 未做完整统计，不能确定恢复时刻。内存统计不能证明面板显示或用户已登录。

后续源码诊断（未编入 GE1aqL）从 IB1 直接写入的 Type 4 和 CP_CONTEXT_REG_BUNCH 提取首次绘制前 MRT0 格式、行距、窗口裁剪。mask 位 1、2、4、8 分别表示 info、pitch、左上和右下，缺项不能按零解读。仅观察 WindowServer，前 16 个全局提交后至 128 每 8 个序号选一次，最多 2048 字，原 f=4 保留 8192 字上限。test-gen8-clear.py 和 test-gen8-plan.py --source 已通过。未改绘制命令。

E6MWoo 实机先出现光标，随后黑屏。USB 在重启后约 341 秒再次枚举为 fastboot，期间没有运行期日志。前一版 krMCI1 的 271 个非黑像素可能属于光标，跨次启动无法确认。

E6MWoo 遇任一非黑像素即关闭后续离线黑帧提示。GE1aqL 在 USB 诊断线程已退出时，对前 256 次半浮点复制保留首个小区域记录（最多 1024 个非黑像素，范围最多 128×128，阈值仅作诊断筛选）。小区域画面不写字。后续转换全黑时显示 FIRST SMALL、复制编号、像素数及左右上下边界，配合 BLACK 和围栏行拍照。出现更大区域后沿用旧逻辑关闭提示。全图层关闭、没有新复制或面板停止刷新均可能看不到提示。

[校验清单](../../private/ufs-active.GE1aqL/release/SHA256SUMS)和[离线预检](../../private/ufs-active.GE1aqL/release/preflight.txt)通过。主机测试包含边界、活动 USB、崩溃提示、首次小区域保留、后续黑帧和生成的显示代码检查。未改 GPU 发包或 USB 时钟策略。

## E6MWoo 非黑像素范围诊断（已刷入）

[刷入记录](../../private/boot-log.ejX4Gj/flash.log)确认 boot_a 发送、写入、激活 A 槽和重启成功，重试次数为 7。设备不支持 fetch:super。[采集日志](../../private/boot-log.ejX4Gj/live.txt)记录重启后 0.485 秒 fastboot 断开，前 100 秒没有收到诊断事件。

本次实机照片 T 33 显示 GPU PROBE LOAD 1 CLASS 1，GUI 3，SWAP 0，REJECT 0。WindowServer 和 loginwindow 均已执行，拍摄时没有已接收或拒绝的换帧记录。USB D9010502 对应 [jointStart](../display/joint.inc) 的状态 2，[Usb148](../display/usb148.h) 的掩码 0x05 表示 USB30_PRIM GDSC 与 MASTER 初始读数不匹配，首次投票前已退出。未获得 BOX/PIX。无法用这一张照片判定随后是否提交或显示。

[校验清单](../../private/ufs-active.E6MWoo/release/SHA256SUMS)和[预检](../../private/ufs-active.E6MWoo/release/preflight.txt)通过。修改 HES 显示转换的采样统计，保持原有颜色转换、提交、等待与显示策略。主机逐像素比对、缓冲区边界、显示交接和帧报告测试通过。

在同一 USB 会话里按复制编号配对 BOX、PIX 和 GEN。BOX 记录转换后非黑区域的左上角和右下角（含端点）、按行扫描的首个非黑颜色及颜色不同的非黑像素数。全黑时不发 BOX，缺失 BOX 不能单独判定全黑。检查后续 sub、hw 和 gen 是否前进，比较非黑区域是否移动或扩展。仅凭范围和颜色无法判断具体图案。

krMCI1 的 SRC f=0 未设置抢占位。NativeAdrenoSubmit::softwareFenceStatus 从 fence_issued_ 读取全局软件序号，常规提交仅在开启抢占时更新该字段。fenceProgress 还会读各环的 lastSubmitted。因此 sub=5 hw=5 sw=0 不能证明回收停滞。

## krMCI1 修复 A840 管线缓存键（已实机，仍黑屏）

第二次[刷入](../../private/boot-log.2S0prB/flash.log)后用户仍看到黑屏。[实机日志](../../private/boot-log.2S0prB/live.txt)显示 WindowServer f=4（1953 字）和 f=5（851 字）均 rc=0，EOP 和 retired 分别为 1、2。GOP 等到 5/5，随后记录 surface transfer 和 swap retired。[帧报告](../../private/boot-log.2S0prB/frames.txt)中前 3 次复制均 raw=lit=271，alpha=3317760，非黑占比 0.0082%。转换前源表面已接近全黑。384 点抽样全部为黑，无法验证其余位置或面板。三次复制均 sub=hw=5，不能视为三个独立渲染结果。最后状态 tick=37210 未报告 panic，随后 USB 断开。下一步确认后续提交和源表面更新，并记录非黑像素范围。hes_black_frame 遇到任一非黑像素就返回，本次不会显示全黑诊断文字。

首次采集如下。[刷入记录](../../private/boot-log.SqAJZE/flash.log)及[启动日志](../../private/boot-log.SqAJZE/live.txt)确认前三次任务完成，f=3 pre/post 为 3/3，EOP 和 retired 均为 1。WindowServer 与 loginwindow 已执行。采集中断于 tick=17980，早于 k8L7IF 首条管线报错的 tick=18993。不同启动的时间仅供参考。无法据此确认管线已恢复，也无法判定第 4 次任务卡住。下一次保留同一镜像，连续采集到管线报错、f=4 完成或超时及显示交接。

k8L7IF 的 [USB 日志](../../private/boot-log.buNgNH/live.txt) 有 16 条 Metal failed to build render pipeline，未见第 4 次提交。专用模式的 nm_v2_pipeline_cache_key_digest_ex 仍传 A740，compute_digest 拒绝型号后返回 -5，创建渲染管线提前返回 nil。主机复现相同错误，修正默认型号后渲染与计算缓存键均返回 0。此前能提交第 4 个任务却不完成的问题仍待验证。

HES 专用构建统一使用 0x44050a31，Mesa 只保留 840，PM4 只链接 Gen8。共享 ABI 仍有 nm_a740_* 符号，通用构建保留其他设备支持。首次预检要求连续的 8 字节 Mesa ID，单行表编译后已折叠为立即数。核对链接图与 _fd_dev_info_raw 反汇编后，预检也接受装入完整 0xffff44050a31 并比较的指令序列。

[镜像校验](../../private/ufs-active.krMCI1/release/SHA256SUMS)、原厂备份比对、显示交接测试、重新解包和签名检查通过。插件 SHA-256 d3fc3f2867b50937a14205b6f4843cd17c5a00223629be4e56077517bb469127。FFI 主机测试专用版 35/41，通用版 40/41。两版等待预算均为 15000，测试期望 45000。专用版另有两项 4× MSAA 提交返回 -3，三项 GMEM 统计或融合断言失败。尚未确认这些失败对桌面的影响。下次实机先核对管线错误和第 4 次提交，再看 POST 和 EOP。

### krMCI1 测试复核

只改主机测试与诊断，镜像未变。等待预算的默认值与无效输入回退按 15 µs 检查。A840 的三项统计测试分别要求 2、3、2 个系统内存渲染通道，GMEM 与融合计数均为 0。通用配置保留原 GMEM 断言。重跑通用 41/41，专用 39/41。

两项失败保留。300×150 和 256×256 的 4× MSAA clear 均在首个 pass 返回 -3，clear pre-pass 也被 a840_sysmem_only 拒绝。单独编译运行实际 nm_v2_effective_sample_count 函数确认 A840 默认把 1、2、4 转成 1，NATIVE_METAL_SINGLE_SAMPLE=0 会保留 4。该检查未覆盖完整 Metal resolve 和真实 WindowServer 输入。未在 hes 或 upstream/scripts 中找到设置此变量的代码。没有证据将两项失败归因到实机黑屏。

## k8L7IF 荣耀专用显示路径清理（已实机，取代 CLd9P5）

HES_A840_ONLY=1 编译时排除 OPD2404 的 3000×2120、3000×2030 和 12032 行距判断、伴随 IOSurface 标签读写、压缩扫描输出切换、旧面板刷新率与 DPU 查询。没有对应刷新率提供者时沿用未知值 0。外部 IOSurface 沿用普通导入，内部 UBWC 纹理保持可用。共享源码中其他设备的独立路径保留。两种配置均经 Clang 语法检查，预处理输出确认荣耀不含上述尺寸条件。预检已验证能拒绝旧插件。

Rust 模拟传输原先固定报告 A740，专用模式下改为 A840 和 18 MiB GMEM。模拟层调整与新增测试在插件编译后完成，不影响实机 IOKit 路径。专用与通用后端单测各 24 项通过。对三份纹理描述符的六个重定位点分别测试环形缓冲区、独立缓冲区、预提交和直接提交，核对 64 字节对齐、实际写入内容及模拟拒绝后的回退。没有验证实机 SMMU 映射或第 4 个任务完成情况。

首次打包遗漏桌面和调度开关，已淘汰。最终为 4K SMP HWSCHED Render，沿用临时 RAM Data。[校验清单](../../private/ufs-active.k8L7IF/release/SHA256SUMS)与[预检](../../private/ufs-active.k8L7IF/release/preflight.txt)通过。解包核对默认内核和插件，均无 OPD2404 标识。插件 SHA256 为 `cd7036a24e1090b95b9a0efb1551f61f1e3870dfab55cd3ab5928c592871f2f1`。

[本次刷入记录](../../private/boot-log.buNgNH/flash.log) 显示 boot_a 写入成功，A 槽重试 6 → 7，重启成功。自动预读 super 不受支持。[实机日志](../../private/boot-log.buNgNH/live.txt) #critical-20 至 28 显示私有 VM 写入和前三项提交完成。#critical-42 至 217 已有 12 次 WindowServer 报 Metal failed to build render pipeline，首次 PID 106，sig=6、ns=13、code=4。截至 tick 40482 未记录 f=4。与 tiuP42 不同，优先获取管线创建具体返回值。缓存文件初次未命中后已有成功打开，不能仅凭 err=2 判定失败原因。

## CLd9P5 荣耀 A840 光栅状态（离线，替代 ZuJZTd）

实机 tiuP42 的 F=4 在 PRE=4、POST=0、SOP=1、EOP=0 停住。没有证据证明具体哪条指令导致停顿。

对照 Mesa freedreno/vulkan/tu_pipeline.cc 第 3555、3580、3777 行。修正前主机测试首个三角形 draw 前，0x930e、0x9812、0x9306 写入 3，缺少 0x8211 和 0x820c 写入，无法推断硬件旧值。0x8871 为 0x3c。
修正后 Gen8 两条路径都设置 GRAS_RAST_CNTL，四处模式一致（三角形 3、线框 2），单视图 GRAS_SU_STEREO_CNTL 清零，默认深度控制为 0x13c。同步增加命令空间预算。

独立组合填充模式、fetch 和 pass_load，A840 专用及通用测试均通过。模拟 6 draw、2 blit 共 1940 字，why=0 仅表示主机检查通过。显示交接测试通过。
HES_A840_ONLY=1，已从[镜像校验清单](../../private/ufs-active.CLd9P5/release/SHA256SUMS)对应的 boot 镜像解出默认内核和插件，核对 A810 名称和 ID 排除项、签名及插件逐字节一致性。插件 SHA256 为 `b50c34cd86ecb44c1d6c8ccd49ffa9c2e9a6c7a94df89072f81d93ec3532136b`。尚未刷入。实机先核对 F=4 POST 和 EOP，再看源帧像素。

### F=4 首次 A2D 的离线对照

[旧实机日志](../../private/boot-log.TfHlVC/live.txt) #critical-113/114 的 flags=211330 低 16 位为 0x1330。按 RB_A2D_DEST_BUFFER_INFO 解码，格式为 0x30，tile=3，FLAGS=1。TL=0、BR=0x00d205b0 对应含端点的 1457×211 区域，行距 5888 字节。区域可能裁剪过，无法推出实际分配高度或 flag 地址。

[发包测试](../scripts/test-gen8-clear.py) 用同尺寸线性 BGRA8 得到 0x210430，改用 UBWC 后匹配 0x211330、坐标和行距。默认与强制 A2D 两种设置都得到 6 draw、2 blit、why=0。对照组线性 FP16 1440×2304 默认走两次 resolve，why=1 表示未分段。分块读取与连续读取的判断和切点一致。合成 UBWC 流仅 1940 字，首 draw/blit 位于 861/911，原流为 2527 字、666/722。不能代替实机重放。尚需区分首次 draw 前后和首次 A2D 前后的执行进度。本轮只更新测试与记录，CLd9P5 不变。

### UBWC 地址与清屏同步回归

对照本地 Mesa 的 fdl/fd6_layout.c、fdl/fd6_view.cc 和 vulkan/tu_clear_blit.cc 第 5426–5435 行。[测试](../scripts/test-gen8-clear.py) 逐包检查每次绘制的 MRT 和每次 A2D 清屏的目标寄存器。两组均为单层单采样 BGRA8，清屏范围固定 1457×211，像素行距 5888 字节，元数据行距 128 字节。测试地址由合成资源指定。

| 分配尺寸 | 元数据基址 | 像素基址 | FLAG_BUFFER_PITCH |
| --- | --- | --- | --- |
| 1457×211 | 0x19b000000 | 0x19b002000 | 0x8002 |
| 1457×272 | 0x19b000000 | 0x19b003000 | 0xc002 |

两次清屏与各自相邻的绘制之间均按顺序观察到 CCU_CLEAN_COLOR、CCU_INVALIDATE_COLOR、WAIT_FOR_IDLE。HES_A840_ONLY=1 和通用构建均通过。两组产生相同的日志几何摘要，但像素偏移差 4096 字节，旧实机摘要不足以验证真实偏移。尚未覆盖外部导入纹理、显式 mip 偏移或硬件实际执行。未改镜像。

### 显式 UBWC 视图和 framebuffer fetch

按 NativeAdrenoMetalV2.mm 的视图注册、metal-plan/src/batch_builder.rs 的颜色附件打包和 ubwc_a740.cpp 的解析顺序核对。显式附件 va 是像素地址，array_pitch_bytes 字段保存像素地址减去元数据地址。普通附件则传分配基址。外部 IOSurface 的 UBWC 根视图偏移为零，导入选择依赖配对信息和系统配置，未取得本次实际导入记录。

[发包回归](../scripts/test-gen8-clear.py) 直接构造显式附件，像素地址与元数据地址相差 64 KiB，元数据层间距 16 KiB，刻意分开两个数值。三次渲染共三份纹理描述符和六个地址重定位项，逐项核对包头、数量、像素地址、元数据地址及其行距和层间距。开启 framebuffer fetch 时清屏后到下次绘制之间额外出现一次 WFI。已通过 A840 专用和通用测试。未在实机执行 Rust 地址重定位或验证映射。

另有 3000×2120 / 3000×2030、行距 12032 的旧设备判定，位于 IOSurface 压缩扫描输出策略。未找到荣耀启用 hw.opd2404_dpu_ubwc_scanout 的依据。该分支不能解释 F=4 的 5888 行距，未改常量或开启压缩扫描输出。

## ZuJZTd 荣耀 A840 构建清理

取代 UDvnCi。HES_A840_ONLY=1 同时启用 Rust hes-a840-only、C++ 与 Objective-C++ 专用分支。使用独立临时目录重编 Mesa 设备表，不修改共享 Mesa 库。去掉内核提交摘要的旧型号计数，ccu 字段改为 A840 匹配数和其他值计数。

从打包插件检查设备名、Rust 布局标识、缓存环境变量和 Mesa 设备 ID。旧插件未能通过，新插件通过，保留 0xffff44050a31。Rust 单测确认 18 MiB GMEM，错误型号不受支持。插件 SHA-256 a2cea6ab0f80de941fbe014d303ab5522eccd282d4071adaab940613ae0231f7。[镜像校验](../../private/ufs-active.ZuJZTd/release/SHA256SUMS)通过。尚未刷入，不能据此判定黑屏已修复。

## UDvnCi 荣耀 8E5 专用构建

一加平板 3 Pro OPD2513 的 iceland 8119df1 中，porting.toml 第 132 行列出 A840 适配寄存器，full-6subsys-v15-boot.log 第 1553 行记录 sub=7 ret=7。该版本有内核 Ring 实现，未找到对应的 NativeMetal 用户态发包源码。荣耀 .117 的 msm_kgsl.ko 复核通过，不能据此推定 WindowServer 用户态指令内容。字段取自本地 Mesa 的 A840 0x44050a31 条目和 Turnip。

- tu_shader.cc 1989、2281、2389 与 tu_pipeline.cc 3459 对应 RB_PS_CNTL、PC_VS_INPUT_CNTL、RB_LB_PARAM_LIMIT 和 SP_MRT_BLEND_CNTL。修改前合成 A840 首次 draw 前找不到 0x881f、0x9b0c 和 0xaa04。修改后同步像素 LOD、顶点输入和系统值计数、分配阈值 7、颜色掩码与混合状态。无效 MRT 清零。
- 预编译管线此前选中 Gen8 后仍用默认 A810 上限，分支栈 64 可复现拒绝。现在使用 A840。运行 HES_A840_ONLY=1 python3 -B hes/scripts/test-gen8-clear.py 验证隐式芯片、拒绝 A810、直接与预编译状态、动态顶点绑定及混合命令。通用版不设变量。
- 调用 upstream/scripts/build-native-metal-plugin.py 时设置 HES_A840_ONLY=1。荣耀专用插件 SHA-256 fdbe24c8e3c638c433dfb53242f6bd1c1ce74098c97c737b08775cacd9360e48。共享源码仍支持其他设备，二进制内有设备名称字符串。专用版不编译 A810 缓存布局函数，预检拒绝含 A810 两个缓存覆盖变量的包。保留 A840 的 SYSMEM 路径。Ry9CFR 为已废弃的通用中间构建。

尚无实机验证。合成命令未重放真实着色器，不足以确认超时根因。

## mA3482 混合绘制分段

tiuP42 照片 59f1105d 显示 BLACK 135、RAW/ALPHA 0，F=4 的 DW=2527，WHY=1。屏幕 LATE 16 与 USB LATE 32 都为 SOP=1、EOP=0。BR 的 init=0x9df、left=0x63f 相差 928 字，取指可能超前，不能据此定位执行停点。

[解析器](ib_summary.inc) 对 6 draw、2 blit、无 resolve 且先 draw 的匹配流新增五个标记。此分支 WHY=0 时 CUT 的低五位依次表示首次 draw 前、后，首次 blit 前、后，以及此后首个 WAIT_FOR_IDLE 之后的写入可见。标记不证明像素写回。原有 FP16 分支语义不变。未知指令或缺少边界时保留原提交。

[合成测试](../scripts/test-gen8-plan.py) 复现 2527 字、首次 DRAW=666 和 BLIT=722，验证跨三次读取、切点和拒绝路径。USB 只有摘要，无法重放完整原始指令。此版仅用于定位。

[NativeMetal 发包测试](../scripts/test-gen8-clear.py) 在主机用一个 LOAD 和两个强制 A2D CLEAR 的 FP16 pass 生成 1859 字，6 次绘制、2 次 blit，首次位置 834/884，WHY=0。只证明生成命令可分段。实机 2527 字的完整内容未知。未刷入 mA3482。

## tiuP42 A840 图形常量预加载

沿用 qKol2x 的分段采样。Mesa 的 A840 继承 a7xx_gen3 的 load_shader_consts_via_preamble。NativeMetal 为计算阶段关掉此项后，图形阶段恢复列表漏掉 A840。现在 Gen8 顶点与片段着色器默认使用图形编译器，保留 192/320 分区和 NM_AIR_DISABLE_PREAMBLE_CONSTS 回退。更新 A840 编译缓存键。未改面板或 PHY。

[策略测试](../scripts/test-gen8-preamble.py) 覆盖 16 种配置，仅验证分支。插件 SHA-256 1d95aae1808a9486bd1045d6a84bee6cb03829bf23381286ef9b28f5eb5e62fe。[镜像校验](../../private/ufs-active.tiuP42/release/SHA256SUMS)通过。[实机日志](../../private/boot-log.TfHlVC/live.txt)中 f=1–3 完成。f=4 ws=1，seen=2527/2527，draw=6、blit=2、resolve=0，首个 draw 偏移 666。hesDrawCuts 只接受两次绘制、无 blit、一次 FP16 resolve 等条件，故 WHY=1，未分段。BR 取指在 DRAW，BV 在 POST。延迟 n=32 仍为 SOP=1、EOP=0、PRE=4、POST=0，PIX 32 全零。取指位置不能证明哪条指令阻塞。此次预加载调整未消除超时，不能将不同批次的命令长度差异单独归因于它。

## qKol2x 提交身份与分段方案复核

ANec9n 的 USB 记录在约 336 秒时重新出现 fastboot。其他八份有 f=4 提交日志的历史样本均为 ws=1、单 IB，819 至 830 字。不能用这些样本代替本次缺失的数据。

[生成脚本](archive.py) 将 HES 渲染路径的 nextIsCompositor 输入从统计槽位改为连接打开时设置的 isRenderServer()，保留原统计槽位分配。[主机集成测试](../scripts/test-gen8-plan.py) 编译生成的槽位分配、采样和方案消费代码，模拟两条并存的渲染服务连接，第二条分到共享行 4。模拟旧入口在第二条连接或长度超过 1024 字时可产生 WHY=9，新入口在匹配的合成双绘制流上得到 WHY=0，验证了 820 至 8192 字、超限拒绝及分块读取失败。不能据此认定实机同时存在两条连接或确认首帧卡点。

[预检](../../private/ufs-active.qKol2x/release/preflight.txt)与显示交接通过，SHA-256 bce23fae1a7fbb18048a633a1d51d997df4cbcb980f198d7de525c34e975c7ea。仅修正诊断采样，尚未刷入。

## ANec9n 黑底照片复核与采样修正

照片 b31ea602 显示 BLACK 10、RAW/ALPHA 0、USB D9010502，f=3 前后 3/3，f=4 前后 4/0、WR=20、CUT=0、WHY=9，RET/EOP=0。BR 取指在 DRAW，BV 在 POST。没有 SEQ 或 LATE 行，不能推断延迟结果。WHY=9 是未收到候选方案，不能归因于某个未知操作码，也不能用 CUT=0 判定绘制内部进度。此次用户态调整未恢复可见画面。

旧采样入口同时要求 is_ws、单 IB、长度不超过 1024 字。新源码保持单次 VM 读取 1024 字上限，仅 f=4 允许分块读取到 8192 字，显示 DW（十进制字数）。WHY=B 表示长度不在范围，C 表示未标为 WindowServer，9 保留给未收到方案。主机合成测试覆盖 1024、1025、8192、8193 字以及读取失败。已随 qKol2x 打包，未上机。

## ANec9n 一加平板 3 Pro 实测配置对照

补齐 iceland 的浅克隆历史后，在清理前的 [8119df1 移植记录](https://github.com/zhangxucheng018/UniXNU-iceland/blob/8119df17a8658cff643d2c2bb7789d543faf8a65/porting.toml#L129-L133) 找到 VS 192、FS 320、7 位 branchstack 的描述。[同版启动日志](https://github.com/zhangxucheng018/UniXNU-iceland/blob/8119df17a8658cff643d2c2bb7789d543faf8a65/evidence/full-6subsys-v15-boot.log#L1507-L1553) 记录首次 WindowServer 提交 fence=7，随后 sub=7 ret=7。该日志不包含配套 NativeMetal 源码提交号、绘制 IB 或持续出帧证明。

- [编译器](../../NativeMetal/cpp/air-to-nir/src/air_to_nir_cabi.cpp) 将 A840 图形常量上限由 128/384 改为 192/320，共 512 个 vec4，覆盖普通、安全及不使用 SALU 的实例。只调整 A840 的 AIR 缓存键，旧缓存文件保留。
- [PM4](../../NativeMetal/cpp/pm4-a740/include/pm4_a740/ib_writer.hpp) 的寄存器字段可编码 7 位，所用 Mesa ir3_compiler.c 将 max_branchstack 设为 64，原提交校验却拒绝 64。现在仅对 A840 放行至 64，覆盖图形、分箱和计算路径。原始提交前拒绝无法单独解释已进入 GMU 的 f=4 超时。
- [合成测试](../scripts/test-gen8-clear.py) 已复现旧上限导致的提交失败。新版覆盖 0、63、64、65、127、128。A840 在 64 成功、65 及以上拒绝，A810 仍拒绝 64。保留 QyXEyw 的 WHY 和检查点，未切换调度方式。
- 新插件 SHA-256 c806b39753e185947dabff9b71cc70650f0dc3ae2cdbbeaceb4ddb063ac9b65c。原插件留在 private/gpu/partition.Y7AfwF/previous。QyXEyw 尚未上机，跨版结果无法独立归因于单一改动。

[4K 预检](../../private/ufs-active.ANec9n/release/preflight.txt)通过，镜像 SHA-256 e6d77d6a0a7975c36b38df098306ee202c0510bdfe35f6b48101264aaf2e8a17。PM4 单元测试、330 项描述符检查、CCU 对照与显示交接测试通过。[刷入记录](../../private/boot-log.rWGXgY/flash.log)确认 boot_a 写入成功，A 槽重试 0 → 7，已重启。[USB 采集](../../private/boot-log.rWGXgY/live.txt)。

## OPD2513 与 HES-W00 同芯片复核

两端 GPU 基础 ID 为 0x44050a01，三分片发布值均为 0x44050a31。重新用临时目录生成 HES 非 HWSCHED 版本，和 iceland 4600ec2 各跑 540 个主机命令环用例，去除已知分片 SRAM 初始化和标记差异后输出逐字节相同。该测试使用模拟地址和占位 IB，只覆盖外层提交。它没有执行 Metal 着色器。

[旧直接提交](../../private/boot-log.7bU3cC/frames.txt)目标 9、BV 与最终写回均为 8。[GMU 提交](../../private/boot-log.vdOuAn/live.txt)在 f=4 也缺少完成。两条路径均遇到首次 WindowServer 绘制超时，不能推断停在同一条指令。暂不以切换调度方式作为单独刷机理由。

一加仓 README 列出支持 A840 的 NativeMetal，未找到配套提交号。本地基于 8b31ef1 及工作树改动。仅更新了远程跟踪分支 UniXNU/NativeMetal origin/main 至 24d1597，未改工作树。其 cpp、objc、schema 中未匹配到 44050a31 或 Adreno 840 标识，无法确认它是同一套实现。后续对照优先核实一加实测 bundle 对应源码与首个实际绘制 IB。

## QyXEyw 分段回退检查

RfUxn4 照片 f54d5d7d 显示 BLACK 22、RAW/ALPHA 0、USB D9010502。f=3 为 3/3，f=4 为 4/0，WR=20、CUT=0，n=16 仍为 SOP/EOP 1/0。队列使用原来的三个描述符，五个检查点未启用，不能解释成第一段卡住。采集约 345 秒后重新出现 fastboot，未收到本轮运行期 USB 日志。

[NativeMetal](../../NativeMetal/cpp/pm4-a740/src/sysmem_3d.cpp) 可以内联发出 LOAD_STATE6。上版白名单会拒绝这些包，照片没有提供实际触发回退的操作码。本版按整包处理 32、34、36（十六进制），拒绝长度不足三字的负载。合成流分别插入三种状态包，验证负载中的伪命令头不会造成误切，条件执行 47 仍回退。

读取 EDGE F=4 的 WHY（十六进制），配合 WR、CUT。0 表示描述符匹配且选中分段，1 表示绘制特征不符，2 至 6 依次为长度越界、绘制顺序、包型、末段缺失和边界重复，7 为状态负载过短，8 为读取失败，9 为没有候选方案，A 为提交描述符不匹配。1xx 的低七位是未识别操作码。仅 WR=48 且 WHY=0 时解读五个检查点。f=3 始终是对照。

[4K 预检](../../private/ufs-active.QyXEyw/release/preflight.txt)通过，SHA-256 6aea3d359df80bed31a4671032aad663b625da7a7fde90a58608daf47e5268a4。尚未刷入。

## RfUxn4 首次绘制分段观察

LbO5pI 在采集第 329、338 秒短暂出现 fastboot 设备，随后断开。未采到 USB 绘制事件，结果以照片为准。

本版 [命令识别](ib_summary.inc) 只处理 f=4 的 WindowServer 单 IB，在完整解析、FP16 resolve、双绘制和末次线程字匹配时生成五个边界。未知操作、嵌套 IB、非法边界或读取失败均不启用分段。合成样本 891 字的边界是 342、867、871、875、883。实机上一轮为 820 字，边界须动态识别。

[提交器](hwsched_render.h) 保持原绘制内存内容和地址顺序，在同一 GMU 任务中交错排列六个原始区间、五个独立写回及原有前后标记，保留 LbO5pI 后标记前的 BR。13 个描述符共占 48 个队列字，原路径占 20 字。在与上轮相同的空队列起点，EDGE 行 WR=48 表示分段，WR=20 表示回退。USB 可用时还可核对 GMU cuts 行。CUT 为十六进制位图。

| 位值 | 观察到标记对应的位置 |
| --- | --- |
| 01 | resolve 事件后的首个 WFI 之后 |
| 02 | 第一次 draw 之前 |
| 04 | 第一次 draw 之后 |
| 08 | 第二次 draw 之后 |
| 10 | 第二次 draw 后首个 WFI 之后 |

例如 CUT=3 表示前两处写回可见，CUT=1F 表示五处均可见。标记只证明观察到写回，不能证明像素已落入显存。分段可能改变调度，观察到恢复时仍需单独验证。若 WR=20，不用 CUT 判定停点。主机模型测试涵盖六种写回进度、跨 4 GiB 地址与重复边界拒绝。

[4K 预检](../../private/ufs-active.RfUxn4/release/preflight.txt)通过，SHA-256 967cbb238a956b0f3a8a5589388d86cd1a4dbe2464ee1679f9bdc3fbc95ae656。[刷入记录](../../private/boot-log.ZWzlBm/flash.log)确认 boot_a 写入成功，A 槽重试 0 → 7，已重启。[本轮 USB 采集](../../private/boot-log.ZWzlBm/live.txt)。

## LbO5pI 单次 BR 选择实验

[提交器](hwsched_render.h) 仅对单 IB 的 f=4 后标记在原写回前发 70970001 00000001。该包与 OPD2513 原版 emitFramedFence 首次选 BR 逐字一致。原版发在主环，本实验发在 GMU 管理的第三个 IB，执行环境有区别。后标记长度从 16 变为 24 字节，队列仍占 20 字。f=3 不变。没有修改绘制 IB、固件、IRQ、面板或同步等待。f=4 按序号选择，必须核对 issue 的 ws=1 和 ib=1。

[解析器](ib_summary.inc) 在 seq 末尾附加 th=线程选择次数/最后一个控制字（十六进制）。该值来自提交前 CPU 可见的绘制流，不代表已经执行。没有这个字段时先查读回状态和日志截断。

- f=3 应为 3/3。f=4 若 post=4 而 EOP=0，说明已观察到后标记，继续核对固件完成和通知。
- f=4 若 pre=4、post=0，则显式选 BR 仍不足以恢复写回，不能仅凭取指判断卡在某条绘制命令。
- 若 EOP 和退休均成功，继续核对源图统计与实屏。单次成功不能排除时序差异。

[4K 预检](../../private/ufs-active.LbO5pI/release/preflight.txt)通过。镜像 SHA-256 为 cda173913227fdc67e1ddb87ea1bc6b88eac1fb84ef018557c434bb4dddeeb40。打包的原厂 boot_a 与备份逐字节一致。[本轮写入记录](../../private/boot-log.4JQnfC/flash.log)显示 boot_a 写入成功，A 槽重试次数从 0 恢复至 7 并重启。[USB 采集](../../private/boot-log.4JQnfC/live.txt)在 11.691 秒离开 fastboot，照片收到时未重新枚举调试口。

实机照片（6bb68e58）显示 BLACK 25、RAW 0、ALPHA 0、USB D9010502。f=3 前后为 3/3，f=4 为 4/0。绘制流 draw=700、WFI=6、TH=3/8000001，实机最后一次线程选择与合成流相符。两条管线取指均指向 POST，bridge=5、context=0。n=16 时 TS=1、SOP=1、EOP=0、RD=0、WR=20、PRE=4、POST=0。屏幕仅保留首次 n>=16 样本，不能推断 n=256。该版本仍黑屏，后标记前加 BR 未恢复写回，未证明该包已执行。下一轮应区分绘制内部进度和后标记写回，避免重复切换尾部线程。

## 一加平板 3 Pro 对照（OPD2513 / OP6547L1）

主参考为 [zhangxucheng018/UniXNU-iceland 4600ec2](https://github.com/zhangxucheng018/UniXNU-iceland/tree/4600ec2a65bd16abdb7c97958afa62559ac1cc14)，与 [prepare.py](prepare.py) 固定版本相同。下表的 Pad 4 是另一仓，仅作附加对照。3 Pro 的构建脚本 package/build-iceland-adreno840.py 直接编入 [NativeAdrenoRing.cpp](../../iceland/package/adreno840/NativeAdrenoRing.cpp)。

在工作区根目录执行 `python3 -B hes/scripts/test-gen8-ring.py --pad3-only`。本轮对原版编译并运行 540 个主机模拟场景，覆盖重置、换表、时间戳、抢占、环回绕及容量不足。成功提交的 IB 列表前为 BOTH、0x101，返回主环后先记序号、选 BR、失效深度与颜色，再由 BV 写 fence+12，BR 等同一地址同一序号，写 fence+4 并请求中断，最后 BOTH、0x100。顺序由生成的命令字验证，未在一加实机运行。

因此，3 Pro 在 **IB 返回后** 首次选的是 BR。恢复 BOTH 发生在双管线同步之后。该源码无法支持“绘制 IB 末尾遗漏 BOTH”的判断。HES 的 [GMU 路径](hwsched_render.h) 将 IB 描述符交给固件，不能从主机代码推断固件是否执行相同收尾。对照时需分别观察绘制内部写回、下一 IB 写回和固件 EOP，不能直接把主环等待包加到绘制内部。

## LbGe74 黑屏复核与三方提交路径

[本轮记录](../../private/boot-log.vdOuAn/live.txt)里，简单写回 f=3 的 pre/post 为 3/3。首个 WindowServer 绘制 f=4 在 n=64、128、256 复查时始终 pre/post=4/0、SOP/EOP=1/0、RD/WR=0/20。第 256 帧 raw、alpha、lit、peak 都为 0，pitch=11520。后续复制次数不能当作 GPU 完成次数。两个取指地址已落在 post 范围，无法证明对应写回执行过，也不能定位到某一个等待包。

| 资料 | 已核对的行为 | 对本机的适用范围 |
| --- | --- | --- |
| 荣耀 .117 msm_kgsl.ko，gen8_hwsched_submit_drawobj | 0x62d40 设置 0x20，0x62d88–0x62d94 按位 0x100 选择 0x20 或 0x120。对照 fairlady 收录的高通 adreno_gen8_hwsched_hfi.c 第 3787 行，NOTIFY 常开，EOF 按帧末设置 | [当前实现](hwsched_render.h)的三个内联 IB 用 0x20，符合普通提交。未确认此处应标记帧末。模块反汇编无法说明 GMU 固件内部的全部动作 |
| 一加 Pad 4 iceland a059578，hakios_iceland_gpu.c 第 4623–4680、5807 行 | submit_ex 的 full 路径在 IB 前选 BOTH 并写 0x101，之后 BR 处理 CCU，BV 写 fence，BR 等待该时间戳，最后恢复 BOTH 和 0x100 | 主机直接组织 ring。简单写回通过仅覆盖其中一部分。fairlady 收录的 KGSL 文件另作协议参考 |
| [Linux MSM a7xx_submit](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/msm/adreno/a6xx_gpu.c#L511-L638) | 包含 A8xx 分支，BV 写时间戳，BR 等待后发最终完成事件 | 同样由主机组织 ring，不能据此断定荣耀固件遗漏同步 |

[prepare.py](prepare.py) 的 render 分支禁用直接编程和写指针，改由 hesGmuSubmit 提交。直接修改 NativeAdrenoRing.cpp 原有尾包不会进入这条路径。[离线测试](../scripts/test-gen8-clear.py)现按包边界打印完整线程字。A840 合成双绘制 fetch=0/load=0 在第 2、4、265 字（从零计）依次为 3、3、0x08000001，最后一次为 BR 加 CONCURRENT_BIN_DISABLE。尾部与实机相同，但合成流 891 字，实机 820 字，尚不能认定线程位完全相同或跨 IB 保留。若需实机区分绘制、resolve 和最终等待，宜在同一轮分别记录完成写回，保持原有队列同步。先不叠加第二套 BV 等待，也不全局强制 EOF。YLP-W00 的双路 MUX 修正针对 PHY 重建，本路径继承 GOP，尚无证据能用它解释缺失的 GPU 写回。

## HES-W00 A840 最终绘制同步（LbGe74）

[2YHVfF 实机](../../private/boot-log.fmU43E/frames.txt)在采集 114.12 秒断开，413.934 秒重新枚举 fastboot。照片确认两条管线已取到 POST，但未看到后标记写回。取指可能提前，尚不能锁定执行停点。历史 USB 记录中的尾部 CcdIMW 见 [Y7x9c9](../../private/boot-log.era455/live.txt)。

[IbWriter](../../NativeMetal/cpp/pm4-a740/src/ib_writer.cpp) 仅在 A840 最终段同时有 clean 和 invalidate 时启用已有分段同步逻辑。C 为颜色缓存清理，c/d 为颜色和深度缓存失效，I 为 CACHE_INVALIDATE7，M 为等待内存写，W 为等待空闲。新顺序 CMWcdIW，在失效之前等待清理，在失效后再等待空闲。保留原有缓存事件、超时保护和前后标记。可能增加 GPU 等待；没有板上证据证明清理顺序就是根因。

[主机对照](../scripts/test-gen8-clear.py)新增 FP16 1440×2304、行距 11520 的两次绘制，覆盖装载与清屏、帧缓冲读取开关、强制 A2D 开关和 A810 对照。原有 96 组没有绘制包，单独跑它们不足以验证此变更。只切换最终段分支的[旧策略](../../private/gpu/split.6qBt1i/old.log)和[新策略](../../private/gpu/split.6qBt1i/new.log)各 112 组，只有 8 组 A840 双绘制的摘要变化，均增加一个字。合成包长度与实机 819 字不同，不能代替实机测试。若下轮实际尾部未变，先查是否命中路径。若变为 CMWcdIW 但仍然 post=0，应停止将这一处同步顺序视为充分修复。

[镜像预检](../../private/ufs-active.LbGe74/release/preflight.txt)通过，镜像 SHA-256 af81dcc39752fa30a2d2c4db022572b4b4989d87c5a99a20a349b91786d1f366。已刷入。

[LbGe74 刷入记录](../../private/boot-log.vdOuAn/flash.log)确认 boot_a 写入成功，A 槽重试 0 → 7。用户确认仍然黑屏。[USB 原始记录](../../private/boot-log.vdOuAn/live.txt)与[帧报告](../../private/boot-log.vdOuAn/frames.txt)确认 f=3 前后 3/3，f=4 实际 820 字、WFI 6 次、尾部 WAEWEERMWCMWcdIW，新路径已命中。仍然 stage=10 rc=10、SOP/EOP 1/0、前后 4/0、RD/WR 0/20。BR 0x800d060e 和 BV 0x80010206 均匹配后标记地址，bridge=5 context=0，busy=0xec1205。第 4 次复制 RAW/ALPHA/LIT 均零。仅拆分最终清理与失效不能解决黑屏，取指位置不代表完成位置。不要重复本轮改动。

## HES-W00 离线管线记录（2YHVfF）

4cc3ZT 黑底照片显示 BLACK 33 RAW 0 ALPHA 0，GMU S 10 RC 10 TS 1 RET 0 EOP 0 RD 0 WR 20 RX 0，首条 WS 摘要 f=4 draw=700。整帧转换时没有读到非零颜色和透明度。UNKNOWN 不说明任务没有提交。没有 USB 管线记录，无法从照片还原 IB1 基址。

[首次记录保存](hwsched_render.inc)为 f=3、4 前后标记，BR/BV 基址分类，CP2GMU 与上下文状态或读取失败原因，以及 n>=16 后首次延迟复查各保留一个槽。[黑帧显示](../display/check118.inc)沿用 USB 退出、前 256 次复制、未见彩色帧等条件，不从显示线程访问 GPU 寄存器。缺行不能按零处理。未改变 GPU 命令与 USB 上电条件。显示边界、模拟寄存器、提交模型和[镜像预检](../../private/ufs-active.2YHVfF/release/preflight.txt)通过。SHA-256 ae08f8b16a639bba1f62b787308e4cc9bb5c37985798f2f6ae6a42e1976721e4。

[2YHVfF 刷入记录](../../private/boot-log.fmU43E/flash.log)显示 boot_a 写入成功，A 槽重试 0 → 7。[USB 报告](../../private/boot-log.fmU43E/frames.txt)确认 f=3 pre=3 post=3，rd=20 EOP=RET=1，采集 114.12 秒时断开。后续依据用户黑屏照片，非 USB 实测。f=4 pre=4 post=0，BR/BV 两路 FETCH 均匹配 POST，BRIDGE=5 CONTEXT=0。超时阶段 10，RC=10，n=16 复查 WR=20 RD=0 SOP=1 EOP=0，前后标记仍为 4/0，RAW=ALPHA=0。照片中 STATE 部分字符不清，不推断位义。

两路 IB1 基址都切到了尾段，无法据此证明前面的绘制和同步已执行完。后标记与 EOP 均未观察到写回，单独漏收退休通知解释不了这个现象。下一步应区分绘制段末尾等待、后标记实际执行及 CPU 写回可见性。保留本轮对照，不单独用 PART=POST 判定任务成功。

## HES-W00 超时命令基址比对（4cc3ZT）

[Y7x9c9 复查](../../private/boot-log.era455/frames.txt)到 n=128 仍 pre=4 post=0、rd=0 wr=20、SOP=1 EOP=0。448.213 秒 USB 断开，497.856 秒重新枚举 fastboot。事件 5886 末段缺失，无法确认重启原因。

[超时采样](hwsched_render.inc)沿用 GX 电源检查。按一加 run160/reference/gen8_reg.h 的 0x900/901 复读两条管线的 IB1 基址，仅输出与前标记、绘制、后标记的精确匹配类别。变化、重合和未匹配分开记录。按 adreno_gen8_gmu.c 第 739–749 行采样 PIPE_STATUS，在恢复选择后读 CP2GMU 和 CONTEXT_SWITCH_CNTL。只在超时后执行，不能改变此前的绘制结果。即使基址匹配后标记，也只说明取指状态，不能证明写回成功。

模拟寄存器、提交模型、帧报告、显示交接及[预检](../../private/ufs-active.4cc3ZT/release/preflight.txt)通过。SHA-256 fb4741f50beeeb214545c9fac0de2ca0b6f5da3c2714b7b00314fefca831ad4b。

[4cc3ZT 已刷入](../../private/boot-log.UloC4r/flash.log)。蓝屏照片 USB D9010502、GUI 3、SWAP 0，随后用户看到黑底文字。[jointStart](../display/joint.inc) 返回状态 2，掩码 0x05 对应 [Usb148](../display/usb148.h) 的 USB30_PRIM GDSC 与 master 两项，未得到实际寄存器值。该路径在首次电源写入前退出，无法通过 USB 确认取指位置。当前黑帧叠字只保留首次序列与错误，未显示管线基址分类。

## HES-W00 绘制前后写回（Y7x9c9）

[mxLYwQ 帧报告](../../private/boot-log.FekGvU/frames.txt)在 n=256 仍为 rd=0 wr=12 sop=1 eop=0，源统计全零。采集 459.447 秒断开，508.853 秒重新枚举 fastboot。队列与 scratch 的 CPU 视图均用 kIOMapWriteCombineCache，内核和进程 GPU 页表均映射同一 scratch 页。不能仅凭这一点排除缓存问题。

[提交](hwsched_render.h)仅对单 IB 的围栏 3、4 各加前后两条独立 CP_MEM_WRITE IB。原绘制包未改，队列占用从 12 增到 20 字。先看 issue 的 ws 标志和 VM 切换。对照 f=3 预期 pre/post=3/3。若 f=4 为 4/0，只观察到前标记。若为 4/4 而 EOP 为零，优先查末尾同步和时间戳写回。0/0 不能确定绘制是否执行。多 IB 会改变调度，写回不保证像素可见。沿用超时停止策略。ASan/UBSan 模型、显示交接、报告测试及[预检](../../private/ufs-active.Y7x9c9/release/preflight.txt)通过。SHA-256 1ca2c7451129f4067dc54d24f1867413eae33bad3fb55c7b10b9542b995ec7a3。

[Y7x9c9 刷入记录](../../private/boot-log.era455/flash.log)和[实机帧报告](../../private/boot-log.era455/frames.txt)显示对照 f=3 前后均为 3，rd=20，EOP=RET=1。用户确认黑屏。WindowServer f=4 的 819 字绘制 IB 前标记为 4，后标记为 0，至 n=32 仍 rd=0、SOP=1、EOP=0，源像素统计为零。BR/BV 的初始长度均为 4，两个标记 IB 长度相同，无法仅据此识别是哪一个。仅漏报退休通知不足以解释后标记缺失。下一步应区分绘制内部等待和后标记未执行或未被 CPU 观察到。

## HES-W00 超时后复查（mxLYwQ）

[BJMWGx 实机](../../private/boot-log.A8k0Ip/frames.txt)第 128 帧源统计仍全零，复制两侧 AXI 未变。采集计时 446 秒时 USB 断开，495.614 秒时重新枚举为 fastboot。末条事件 6040 缺失分片 1–3，无法判断回到 fastboot 的原因。与 2Dk6rJ 相比，两条管线的 init 从 0x33e 变为 0x333，分别等于 830 和 819 字。两轮均 left=0、busy=0xec1205、irq=0、SOP=1、EOP=0。剩余字数为零不能证明渲染和写回完成。

[等待循环](hwsched_render.h)最多 5000 次，每次延时 100 微秒。超时会禁止后续提交，因此后续全零帧不能证明 GPU 一直停在同一位置。[复查](hwsched_render.inc)仅在 stage 10 超时发布一次常驻共享内存指针，MARK GMU late 的 n=0 是超时现场，后续 n 是抽样复制号。若 rd 追上 wr 且 eop 追上 ts，说明完成写回迟到，仍需另查固件通知。若不变，只能确认截至采样未观察到完成。无后续采样不能推断结果。保留超时保护，不重提、不伪造完成、不访问 PLL。

[预检](../../private/ufs-active.mxLYwQ/release/preflight.txt)与模拟迟到完成测试通过。SHA-256 63201cd8fa567380633f6eae776751c851ba975e4be3c80916ddcb7e660a7c1d。

[刷入](../../private/boot-log.FekGvU/flash.log)后实机全黑。[采集](../../private/boot-log.FekGvU/live.txt)中 f=1–3 完成，f=4 超时现场和第 128 次复制后的复查（n=0、128）均 wr=12 rd=0 sop=1 eop=0。n=128 源统计全零，复制前后 AXI 一致。一加 run160/reference/adreno_gen8_hwsched_hfi.c 第 3024–3025 行分设 SOP/EOP，第 3787 行请求 NOTIFY（BIT(5)），与本地 32 一致。原厂 .117 msm_kgsl.ko 的 gen8_hwsched_submit_drawobj 在 0x62d5c 装入 0x20。只漏通知无法单独解释 EOP 和读指针同时未更新。仍需区分 GPU 执行停滞和 CPU 未看到写回。

## HES-W00 显示交接与 FP16 清屏（BJMWGx）

- [上轮采样](../../private/boot-log.dmR7Rl/frames.txt)到第 256 帧源像素采样仍为零。第 4 次任务 SOP=1，EOP=0，RET=0。不能从采样推断整帧或 PLL 状态。
- YLP 双 C-PHY 在 bias 后对各路 PLL + 0x28 写 0xc0 并回读。HES .117 的 msm_drm.ko 在 dsi_pll_3nm_configure（186ac0、186afc）和 dsi_pll_3nm_program_slave（18860c）也有此写入，未证实紧随回读。HES DT 的 DSI0 pll_base 为 0x09ac1500，对应 0x09ac1528。HES 是单路 D-PHY，六组面板表均为 0x05 单字节 11、29。保留原表。若以后重建 PHY，在确认供电后比较接管前、bias 后、建链后及 reset 前的 MUX。
- 当前继承 GOP，未发现显示 PHY 重建。MARK AXI 只读 GCC HF/SF（0x12701c、0x127008），p=0 在 GPU 探测前，基址行距为占位零，p=1 为 GOP 映射，p=2/3 为抽样复制前后。未映射时寄存器显示 ffffffff。核对 GOP 行距 5760 与源 11520，时钟寄存器不能证明面板收到数据。
- A840 增加对齐、单目标、全幅线性 FP16 清屏路径。MARK GMU rect 核对实际区域和行距。96 项离线比较、快照、显示交接及[镜像预检](../../private/ufs-active.BJMWGx/release/preflight.txt)通过。实机是否命中仍待验证。SHA-256 cf4ac6f70fcfd397f96e0390f7aa1ba09bffb0cac7603e667bba57af3d7c0355。

- [实机刷入](../../private/boot-log.A8k0Ip/flash.log)后用户确认黑屏。[实时记录](../../private/boot-log.A8k0Ip/live.txt)中 p=1 早于 p=0，首次 ffffffff 为未映射占位。复制 1、3、7 前后 fb=fc800000 stride=5760 hf=8200001 sf=8000001。第 7 次源像素统计全零。f=4 的 blit 从 306 位置变成无 blit，命令长度从 830 变成 819，仍 SOP=1 EOP=0 RET=0 rc=10，WS submit=e00002ca。优先查此任务未完成的原因，AXI 采样不覆盖 PLL。

## HES-W00 USB 接管与首个 WindowServer 任务（2Dk6rJ）

上一版 khdwCx 实机仍在黑屏与文字之间闪烁。电脑在采集开始约 305 秒后重新枚举 fastboot，未取得本轮首帧日志。原因未定。

- [接管流程](../display/joint.inc)只在 HWSCHED 渲染版开启 [EP0 OUT 恢复](../usb/hs243.h)。稳定的 0x110 再等 10 毫秒复核，控制器停止、端点停用、无活动 USB 路由且 CB3 关闭时才允许 [Reset178](../usb/reset178.h) 尝试一次软复位。对照 [YLP Linux core.c](../../private/ylp-daily2/honor-mainline-linux-kernel/drivers/usb/dwc3/core.c) 的时钟同步轮询。超时停止，禁止强清 CMDACT。D9000008 表示恢复或独占复核未过，D9000009 为复位后状态异常，D905000A 为 PIPE 状态复核失败。无法保证调试口上线。
- 在 USB 退出且同步转换得到全黑帧时，前 256 次复制中可显示首个成功解码的 WS 序列和首次 GMU 错误。没有复制就无法保证文字可见。首个序列与首次错误可能属于不同任务。原厂 .117 msm_kgsl.ko 中 gen8_hwsched_submit_drawobj 的 0x62d40 至 0x62d60 对应 32 字节头、12 字节描述符、最多 82 条内联，与 [HES](hwsched_render.h) 一致。未更改 GPU 提交格式。
- [USB 模拟](../usb/test-hs243.cpp)含 10 个新增场景，ASan 与 UBSan 通过。显示范围、首次记录保留、快照、管线、原厂初始化表验证通过。[镜像预检](../../private/ufs-active.2Dk6rJ/release/preflight.txt)核对了提交和黑帧显示调用。[已刷入 boot_a](../../private/boot-log.dmR7Rl/flash.log)，A 槽重试从 0 恢复到 7。USB 约 70 秒出现，仅凭枚举不能证明走了软复位分支。镜像 SHA-256 为 `62194ef7477b245b55268cd9963d25d9ed236949b0bb3ac9c8ff80229ee3adf2`，继续使用临时 RAM Data。

[实机帧报告](../../private/boot-log.dmR7Rl/frames.txt)确认 f=4 长度 830，尾部 EIWWAWCcWECcdIMW。纯色 Blit 位于第 306 字，flags=0x210062，目标低八位 0x62 对应 FMT6_16_16_16_16_FLOAT，线性布局。旧版只允许 BGRA8 的 A840 清屏替代路径不匹配。首次 draw 位于第 711 字，WFI 5 次，寄存器和时间戳等待包均为 0。SOP=1、EOP=0、ret=0、rc=10，两管线 left=0。第 16 帧全零。无法据此判定 GPU 具体停在哪条指令，或确认 Blit 目标就是呈现源。

## HES-W00 A840 提交末尾屏障（khdwCx）

上轮 4Kj11Y 实机在全黑和文字间闪烁。[USB 记录](../../private/boot-log.xQpbME/events.txt)在 269 秒断开，约 527 秒重新枚举为 fastboot，尾部有缺失分片，进入方式未知。尽管传输和换帧标志置位，SRC 1 unknown 无法判定像素。没有证据表明闪烁与某条 GPU 指令一一对应。

[提交收尾](../../NativeMetal/cpp/pm4-a740/src/ib_writer.cpp)的快速路径假定旧环补做缓存维护。GMU 直接提交时固件的等价行为未验证。A840 在有末尾屏障的最终段使用完整屏障，按脏状态发包。16 组合成对照中 A840 末尾都有 IMW，A810 未改变。4,100 次主机模拟提交通过。代价可能是额外等待，若更早已阻塞则可能无效。

GMU seq 记录首个 Blit 和 Draw 的字位置（从 1 起，0 表示未见），flags 高位右移 20 后 1 为非纯色，2 为纯色，0 为未知。位 16 表示有目标格式，低 16 位为 A2D 目标信息。只统计直接寄存器包，reg 和 ts 为两类等待包数量。结合 f=4 的 ops、SOP、EOP、ret 和实际像素判断，不用计数推断停在哪条指令。

[预检](../../private/ufs-active.khdwCx/release/preflight.txt)通过。[刷入记录](../../private/boot-log.J2TgGO/flash.log)确认仅写 boot_a，A 槽重试由 0 恢复至 7 后重启。照片 T 41 显示 USB BE000110、GUI 3、SWAP 0、WS EXITS 0。按 [USB 接管检查](../usb/hs243.h)和[解码测试](../scripts/test-capture243.py)可知 EP0 OUT 忙且继承事件地址非零，[启动流程](../display/joint.inc)在接管前返回。尚无本次 f=4 日志，无法判断屏障效果。镜像 SHA-256 为 `7d1d4e9808b0083be8438f5215a3414b9d47720b6570681e5e66a942714a94b8`。临时 RAM Data。插件重建时输出目录覆盖了本轮插件编译日志，保留了签名回执和最终镜像预检结果。

## HES-W00 A840 清屏对照与超时采样（4Kj11Y）

2026-12-20，已通过[预检](../../private/ufs-active.4Kj11Y/release/preflight.txt)，已刷入 boot_a。[实机记录](../../private/boot-log.xQpbME/frames.txt)显示自检 f=1–3 完成，首个 WindowServer 任务 f=4 仍为 823 字，draw=2 blit=1 resolve=0 group=0，未触发新清屏路径。SOP=1 EOP=0 RET=0 rc=10，提交返回 0xe00002ca。两管线 init=0x337 left=0，只说明采样时无剩余取指，无法确认哪条指令卡住。下一步应先定位实际 blit 的发包位置和同步等待。

[4K 镜像](../../private/ufs-active.4Kj11Y/release/HES-E9-4K-OD-SMP-HWSCHED-Render-boot_a.img) 为 40,902,656 字节，SHA-256 为 `6896c01f4c2af1aaa4233f0cb41b68e3f555e3ca351e0790c574ade2bb449c0d`。插件 SHA-256 为 `3d7648a98a95517c97ebecac58992fe5d080b50f94efd00573dd82cd9b25552c`。原厂备份逐字节比对通过。继续使用临时 RAM Data。

- [Mesa 芯片表](../../upstream/.cache/mesa-work/src/freedreno/common/freedreno_devices.py)中 A840 继承 has_generic_clear。[用户态发包器](../../NativeMetal/cpp/pm4-a740/src/sysmem_3d.cpp)尝试在单颜色目标、无深度模板、单采样、线性 BGRA8 UNORM、完整渲染范围、16×4 对齐及地址、行距和长度条件满足时采用 SYSMEM resolve 清屏。设置 NM_A840_FORCE_A2D_CLEAR=1 可离线对照旧路径。未确认实机首个任务符合条件。
- [16 组对照](../scripts/test-gen8-clear.py)中符合条件的合成清屏由 625 字变成 614 字，解析到一次 resolve、组结束和清理。未对齐的高度、A810 和 LOAD 保持旧行为。此测试没有在 GPU 上执行指令。
- [任务统计](archive.py)输出 draw、blit、resolve、group、clean 和嵌套 IB 个数。仅覆盖完整解码的首个 IB，不展开嵌套。若仍超时，[采样器](hwsched_render.inc)先确认 GX 已打开、无固件故障且主机管线选择空闲，然后依次读取 BR、BV 的初始和剩余量，恢复选择。参考[Gen8 寄存器](../../private/sm8850-ref/Osilvfe-UniXNU-fairlady/patches/run160/reference/gen8_reg.h)。剩余量反映取指进度，不等于已执行或已退休。[模拟测试](../scripts/test-gen8-pipes.py)覆盖关电、选择占用、读取失败恢复和正常采样。

## HES-W00 A840 颜色与深度缓存（1HQ7Yc）

**实测全黑无字。** [事件记录](../../private/boot-log.p5qz36/events.txt)与[首帧分析](../../private/boot-log.p5qz36/frames.txt)覆盖序号 0–5727，片段中未报告 panic 或存储错误。主机监听结束后发现设备在 fastboot，尾段缺失，无法从记录确定进入方式。

- 任务 1–3 成功。WindowServer 的围栏 4、时间戳 1 提交单个 823 字 IB。CPU 视图完整解析，ccu=2/0/0，表明发出的两次直接写入都已选 A840。记录的同步事件摘要为 `TcdEIWWAWCcWECMW`。SOP=1，WR=12，RD=0，EOP=0，RET=0，stage=10，RC=10，RX=0。观察到了开始写回，未观察到完成或具体固件故障包。不能据此认定故障发生于哪条指令。
- 首帧源像素全零，目的抽样 39 个非零点，第二帧两边均为零。直到第 128 帧有记录的源像素统计均为零。面板初始化不能解释提交超时，屏幕后续能否显示有效桌面仍待验证。
- 旧 CPU 环 mbxyxO 的第 9 个任务也为 823 字。旧版 RBBM_STATUS 为 0xEC4485，包含 CP、CMP、UCHE 忙位，旧版 BR/BV 的 IB 剩余量均为 0。这些属于另一轮数据，不能推断本轮两条管线的指针或确证两份命令相同。
- [同尺寸合成对照](../scripts/test-gen8-clear.py)使用 1440×2304 线性 BGRA8，原清屏生成 625 字，尾部 `TTcdEIWWAWCcWE`，只与实机的部分同步事件重合。实机仅记录事件类别，无法还原 198 字的长度差或确认是清屏导致卡住。

2026-12-20，11:54 已[刷入并重启](../../private/boot-log.p5qz36/flash.log)。[镜像](../../private/ufs-active.1HQ7Yc/release/HES-E9-4K-OD-SMP-HWSCHED-Render-boot_a.img) 40,902,656 字节，SHA-256 为 `db580a2bf2d25289eee865c0eaea66db1728793f79992e141261ec823a299ed2`。核对机型、串号、端口和 A 槽后仅写入 boot_a。预读 super 不受支持，写入 boot_a 和重启均成功，重试次数 0 → 7。[原厂备份](../../private/ufs-active.1HQ7Yc/release/HES-original-boot_a.img)逐字节一致。沿用 4 KiB 页与临时 RAM Data。

- [Mesa 的 A840 参数](../../upstream/.cache/mesa-work/src/freedreno/common/freedreno_devices.py)为三切片、六组 CCU，按[缓存算法](../../upstream/.cache/mesa-work/src/freedreno/common/fd6_gmem_cache.h)在 18 MiB GMEM 顶部依次预留 VPC 和 CCU。每组深度 192 KiB、颜色 128 KiB，偏移分别为 0xED0000 和 0xFF0000。深度比例编码为 3，颜色为 0。
- 原 [Metal 发包器](../../NativeMetal/cpp/pm4-a740/include/pm4_a740/a8xx_config.hpp)的 VPC 已按设备选布局，RB_CCU_CACHE_CNTL 仍固定用 A810。修正初始化、SYSMEM 和恢复路径，共用按芯片选择的布局。[回归测试](../../NativeMetal/tools/pm4-gen8-audit/ccu_check.cpp)解析实际生成的 Type 4 包。修复前 0x88E5 两机型均写 0x40180038，修复后 A840 写 0xCED00FF0，A810 不变。两组描述符各 330 项和 Gen7 用例通过。这项差异是否引发实机超时仍需验证。
- 签名后的插件 SHA-256 为 `8696f82fd1eee18cb0116ca63b6b2ba63cfb4f3548d799f617fbdd50ef8115a2`。反汇编核对了芯片判断与新常量。[预检](../../private/ufs-active.1HQ7Yc/release/preflight.txt)校验镜像中解出的二进制、启动参数、内核、信任缓存、签名和回退镜像。
- [首批命令观察](archive.py)限 WindowServer 围栏 8 及以下，首个 IB 不超过 1,024 字。只统计 CPU 视图可见的直接寄存器写入，不跟随指针。GMU ib1 中 ccu 三项依次为 A840、A810 默认值、其他值，须同时核对 rc、st 和 seen。未读取或没有直接写入时无法判定配置。提交时清除上一条应答的 RX，超时附带 SOP 采样。仍以写回、退休通知、像素及实际画面验证结果。

## HES-W00 调度器特权映射（bhx5R3）

**实测仍黑屏。** [USB 记录](../../private/boot-log.Tg8inP/live.txt)共 6,778 条报告，序号 0–6777 连续，未报告 panic 或存储错误。启动后 USB 调试口出现，采集第 481.692 秒断开，第 542.025 秒重新枚举为 fastboot。11:48 核对同一台平板仍在 A 槽，剩余重试为 0，随后停止主机监听。用户确认是手动进入 fastboot。USB 重新枚举不能证明设备曾自动重启。

- [事件](../../private/boot-log.Tg8inP/events.txt)中调度器特权映射 7 项，跳过 1 项。独立进程页写回和恢复内核页表通过，围栏 1–3 均完成，GPU STEP 10，Metal stage 5 rc 0。WindowServer 和 loginwindow 已启动。
- 首次 WindowServer 提交为围栏 4，一个 823 字的 IB。stage 10 返回 10 表示本地等待超时，WR 12、RD 0、EOP 0、退休通知 0。RX 02510386 是之前设置指针的应答，不能当作任务回复。本轮没有上下文故障包，无法从零读指针断定命令执行位置。与 mbxyxO 的 CPU 环故障只确认长度相同。
- [画面报告](../../private/boot-log.Tg8inP/frames.txt)中第 1–8、16、32、64、128、256 帧的源 RGBA 统计均全零。换帧回执不能证明桌面已画好。应优先检查 GPU 命令和完成通知，仍未验证有效画面到达面板。

2026-12-20，11:39 已[刷入并重启](../../private/boot-log.Tg8inP/flash.log)。[4K 镜像](../../private/ufs-active.bhx5R3/release/HES-E9-4K-OD-SMP-HWSCHED-Render-boot_a.img) 共 40,902,656 字节，SHA-256 为 `fb0f1a096af8e2b08801037c5b42e35c6f8a0eab14382fc2338693593562a137`。仅写入 boot_a，A 槽重试次数从 0 恢复到 7。预读 super 不受支持。原厂备份已与 private/boot-input/boot_a.img 逐字节比对。沿用临时 RAM Data，重启后不保留。

- 对照[同平台 KGSL get_mem_alloc_entry](../../private/sm8850-ref/Osilvfe-UniXNU-fairlady/patches/run160/reference/adreno_hwsched.c)发现，之前在 START 分配的 GPU 调度缓冲区仅映射至内核 GPU 页表，临时进程只继承固定的 12 个驱动缓冲区。切换页表后可能缺失调度器需要的映射。原照片没有固件错误正文，不能确认因果。
- [进程映射](hwsched_globals.h)只复用已由内核映射且带 GFX_ACC 和 GFX_PRIV 的非安全块。核对地址、长度、读写和特权位，跳过非特权项，安全内存沿用独立路径。启动后不改变 GMU 自身页表。创建失败回滚和进程销毁都使用进程的句柄数组。
- [固件故障处理](hwsched.h)按 Gen8 结构保留上下文、时间戳、错误号及第一个非零故障寄存器键值。遇到故障仍更新队列 RD 和 EOP，停止提交，不重放。屏幕 `GMU BAD` 后是十进制错误号，K/V 是寄存器键和值，F 是 CB_FSR。Z 为故障地址分区，0 表示未见上下文故障位，1 表示高地址，2 为测试页，3 为暂存页，4 为其他低地址，32–63 为调度器映射槽加 32。未显示原始地址。
- [时钟预检](../display/usb148.h)只在联合启动首次投票前延长只读复核至最多 1 秒。静态条件不符时 `D901xx02` 的 xx 按位表示 GDSC、PHY、MASTER、CFG、AGG，依次为 01、02、04、08、10。未通过时不向控制器发起传输。
- [预检](../../private/ufs-active.bhx5R3/release/preflight.txt)核对了最终内核的 createVm 映射调用和故障标识。[主机测试](hwsched-globals-test.inc)覆盖地址、权限、失败回滚所需句柄、截断与跨队尾故障包。另通过 4,100 次提交、进程写回失败注入、原厂 Gen8 表、USB 147–151、EP0 重连和显示交接检查。中间打包目录已清理。

## HES-W00 进程页表写回与 USB 重连（dJGX1h）

2026-12-20，已实机刷入，进程页表测试期间收到固件上下文故障，未启动 Metal。[4K 镜像](../../private/ufs-active.dJGX1h/release/HES-E9-4K-OD-SMP-HWSCHED-Render-boot_a.img) 为 40,902,656 字节，SHA-256 为 `a00e2aa4b06926073edf5f2c08535d199d40d4ee18c1d31bfaec3d13d17a2e21`。[预检记录](../../private/ufs-active.dJGX1h/release/preflight.txt)与[校验表](../../private/ufs-active.dJGX1h/release/SHA256SUMS)已复查，原厂备份与 private/boot-input/boot_a.img 逐字节相同。Data 仍为 RAM 临时写入，重启不保留。

[刷入日志](../../private/boot-log.pC2M1d/flash.log)记录 fastboot 不支持预读 super，随后仅发送和写入 boot_a，均为 OKAY。A 槽重试从 0 恢复至 7 并重启。11:38 读回同一设备仍在 A 槽，剩余重试为 0，未再刷入。

- 照片可读到 `GPU STEP 7 METAL 0`、`GMU S 10 RC 9 TS 1 RET 0 EOP 0 RD 0 WR 12`、`GMU DONE 0` 和 `USB D9010002`。换行处的 RX 末尾为 `1096`。低字节 0x96 是 [Gen8 HFI 定义](../../private/sm8850-ref/Osilvfe-UniXNU-fairlady/patches/run160/reference/adreno_hfi.h)中的 F2H_MSG_CONTEXT_BAD。0x10 表示消息长度为 16 个 32 位字，错误号在第 9 个字，本版没有显示。RC 9 是本地 Fault 枚举，不能作为固件错误号。
- 内核单任务已通过，进程页表验证的首个任务已经通知固件，在等待完成时失败，原生围栏尚未推进。旧 drain 遇到错误先返回再更新读指针和 EOP，因此照片里的零值可能来自上次采样。当前证据不能证明任务未消费，不能断言写回结果，也不能据此定位到面板或旧版围栏 9。
- [首次监听](../../private/boot-log.pC2M1d/live.txt)只记录了 fastboot 断开。主机采集进程中途结束，11:32 在[同一物理端口恢复监听](../../private/boot-log.pC2M1d/resume/live.txt)，看到 fastboot 重新枚举后手动停止。两段记录均未收到诊断报告，中间有采集空档。D9010002 表示 Usb148 第一次电源请求前的静态条件未满足，尚未进入控制端点等待和重连分支。

- [页表验证](hwsched_vm.inc)改用独立 4 KiB 页。在临时进程 VM 的 0x50000000 执行 16 字节 CP_MEM_WRITE，向同页偏移 256 写入 0x5e9a8402。提交前清理缓存，等待退休，回读进程 TTBR0，再同步并核对写回。恢复内核 TTBR0 并复查上下文后才拆除映射。异常路径保留无法证明安全的资源，不发布 GPU 服务。原共享页上的 NOP 无法独立验证进程映射。
- [Gen8 参考](../../private/boot-log.6dHJdP/ref/adreno_gen8_hwsched_hfi.c)的注销回调使用 check_ack_failure，检查返回数据是否为全 1。[本地应答解析](hwsched.h)仅对 HFI 7 的 129 号三字注销应答允许非负返回数据，负值、错序和传输异常仍停止。尚未取得 agzIWs 的注销应答，不能认定它就是失败原因。
- [USB 控制口](../usb/cb3_243.h)在联合启动等待首个事件的最后 8,000 轮改为每轮休眠 1 毫秒。首次静默超时、未交付报告、未见事件、描述符控制字为零且没有待处理事件时，可沿现有停机和复位流程重连一次。保留设备归属、时钟和停机检查。无 USB 时，[画面](../display/check118.inc)显示首次故障，已有有效桌面帧后停止覆盖。

| 现场记录 | 判断 |
|---|---|
| GMU VM BANK / CREATE / ALLOC / CLEAN / MAP | 检查初始上下文、创建 VM、分配和同步测试页、映射。CREATE 的 DETAIL 为建表进度 |
| GMU S 3–6 | 注销、空闲及切表、注册、设置队列，结合 TX、RX、DATA、ST 判断。第 4 步显示的是上一次应答 |
| GMU VM SUBMIT / WAIT / PROCESS / ACQUIRE / WRITE | 区分提交、等待、进程页表回读、缓存同步和写回值不符 |
| GMU VM RESTORE / KERNEL / VERIFY / UNMAP / DESTROY / RELEASE | 恢复默认表、复核上下文或资源清理失败 |
| MARK GMU private VM write verified 及 MARK GMU vm probe ok | 测试页写回及恢复通过。仍需核对两轮客户端、Metal、WS 提交、PIX、GOP 与实际画面 |

主机验证覆盖[实际测试函数的成功和 16 个失败分支](hwsched-vm-test.inc)、4,100 次队列提交、注销应答、[EP0 超时重连与各步失败](../ufs/test-ep0-restart.cpp)、Gen8 原厂表、USB 回放和分片、显示交接、表面查询、帧报告。最终内核已检查 GMU 与 USB 分支及静默重连标识。模拟不保证实机时序或桌面可见。

## HES-W00 GMU 渲染接入（agzIWs）

**2026-12-20，实机停在 GPU STEP 7，未进入 Metal。** [4K 启动镜像](../../private/ufs-active.agzIWs/release/HES-E9-4K-OD-SMP-HWSCHED-Render-boot_a.img) 共 40,902,656 字节，SHA-256 为 `4a8cf3c39714f125719743d90a4f1a2332ed5b112229e096b5bb07a93d0fc1df`。[校验表](../../private/ufs-active.agzIWs/release/SHA256SUMS)、[预检记录](../../private/ufs-active.agzIWs/release/preflight.txt)和[原厂备份](../../private/ufs-active.agzIWs/release/HES-original-boot_a.img)已保留。打包产物和备份各自与输入逐字节一致。沿用 16 GiB 稀疏 RAM Data，重启后不保留这次 Data 写入。

[刷入记录](../../private/boot-log.OlRIAy/flash.log)确认仅写 boot_a，A 槽重试从 0 恢复至 7 后重启。fastboot 预读 super 不受支持，发送和写入均成功。[主机记录](../../private/boot-log.OlRIAy/events.txt)仅有初始 fastboot 和 7.545 秒后离线，未取得 USB 报告。约 12 分钟时手动结束监听，error.log 末尾的 KeyboardInterrupt 来自主机。11:27 再次识别同一设备，A 槽重试为 0。

用户照片显示 GPU STEP 7、METAL 0、WS EXITS 8、SIG 6，A 行右侧 E6060A03。按本版代码已通过单任务接管和提交器挂接，停在服务发布前后，无法定位具体子步骤。USB 阶段 0x0A 为控制口运行后等待首次事件超时，低位为状态快照，不能单凭此值判断物理故障。该轮未验证 WindowServer 实际渲染，更未证明此前第九个任务卡顿已解决。下列段落描述 agzIWs 的设计。

旧版 [mbxyxO 记录](../../private/boot-log.7bU3cC/frames.txt)中，WindowServer 提交后围栏 9 卡住，BV 和最终完成值均为 8。旧日志用十六进制输出 `words=0/337`，首个 IB 长度为 823 个 32 位字，即 3,292 字节。旧记录未读到命令内容。新版的自检次数和围栏编号已变，按 `GMU issue` 的 `ws=1`、`ib=1` 和十进制 `dw=823` 查找同长度提交。长度相同仅供比对。

1. 启动参数 `hes-hwsched=2` 选择[渲染路径](hwsched_render.inc)。单次写回测试通过并收到完成通知后，才接管上下文。禁用旧命令环编程、直接写指针和无围栏提交。固定启动性能档，避免调频线程竞争 HFI 消息。
2. [队列实现](hwsched_render.h)保留原有 VM 范围检查、缓冲区引用和缓存同步。每次最多 160 个 IB，不超过 82 个时直接内联，超过 82 个时整批使用 GMU 独立描述页。一次仅允许一个在途任务。队列消费位置、EOP 写回、按序完成通知及页表状态都正确后，才更新原生围栏。
3. 切换页表前注销旧上下文、等待确认并检查空闲，切换后回读 TTBR0。使用独立进程页表跑 NOP，确认能切回内核页表后再发布服务。两轮客户读写测试通过才启动 Metal。固件注销、跨进程切换和真实桌面负载均需实机验证。同步轮询可能降低帧率，异常时停止提交，不自动重放。
4. 采集时先核对 `GMU render adopted`、`GMU vm probe ok`，再按 `f` 关联 `GMU issue` 和 `GMU job`。每次重新注册后 `ts` 从 1 开始。若出现 `GMU stop`，阶段 1 为接管，2–4 为排空、注销及页表切换，5–6 为上下文和队列注册，7–10 为参数、提交前检查、通知固件和等待完成。任务完成后仍需分别核对 PIX 非黑像素、GOP 复制和实际屏幕。

[主机模型](hwsched-render-test.inc)用 ASan/UBSan 跑过 4,100 次循环提交，覆盖 1–160 个 IB、队列及序号回绕、延迟通知、丢写回、注销超时和错误页表回读。原厂 Gen8 表、帧报告、USB 分片重组、显示交接和表面查询测试通过。独立 D243 的 `test-usb-link243.py` 在本镜像缺少 `QcomDwc3Nub` 处停止。该脚本要求独立 XDCI 类，本版使用 [jointWorker](../display/joint.inc) 和 EarlyUsb243。已在[预检](../scripts/preflight-e9.py)核对最终内核中 SetupSession243 到 hes_take、原生提交到 GMU 和页表回调的实际分支，以及三个旧命令环入口的返回指令。实机 USB 连续性仍待确认。已清理本轮失败构建及临时打包目录。

```sh
HES_HWSCHED_RENDER=1 HES_HWSCHED_PROBE=1 HES_PAGE_SIZE=4096 HES_DESKTOP=1 HES_EDGE=0 HES_METAL=1 bash hes/build-hes16.sh
```

## HES-W00 GMU 连续 96 个任务（qruzmn）

**2026-12-20，实机连续 96 个 GPU 写内存任务全部通过。** [刷入记录](../../private/boot-log.Ru653p/flash.log)显示 fastboot 不支持预读 super，随后 boot_a 发送与写入都返回 OKAY。仅写入 boot_a，保持 A 槽，重试次数由 0 恢复为 7 后重启。未回刷原厂镜像。

[实机报告](../../private/boot-log.Ru653p/frames.txt)来自 USB 会话 4295943749。[原始数据](../../private/boot-log.Ru653p/raw.jsonl)共 352 条 EP0 记录，序号连续。第 7 至 14 条关键事件各有 4 个完整分片，独立重组与[事件记录](../../private/boot-log.Ru653p/events.txt)一致。采集期间未见 panic 或存储错误标记。收到终态后主动停止主机采集，error.log 末尾的 KeyboardInterrupt 来自此次操作。

| 实机观测 | 结论 |
|---|---|
| `phase=8 err=0 tables=3 pages=319 domain=0 probe=0 q=0`，`bind rc=0 count=1`，`trusted window verified` | 319 页转换、请求绑定、受保护范围回读均通过 |
| `HWS BURST n=96 sent=96 ok=96 bad=0 wr=140` | 96 个写回值全部核对通过，覆盖第 9 个任务和第 85 个跨队尾报文 |
| `HWS step=11 ack=9 rc=0`，`HWS JOB rd=140 eop=96 result=5e9a8460 power=9 retire=96` | 指针相符，按序收到 96 个完成通知，最后写回值正确 |

此结果只覆盖同一上下文内的 PM4 写内存任务。旧版 CPU 命令环使用的第 9 个渲染任务仍未在 GMU 路径复现。下一步可先对接实际渲染命令，关联每个任务的完成值、目标缓冲区像素和首次送帧记录，分别判断渲染和送屏是否成功。

[镜像](../../private/ufs-active.qruzmn/release/HES-E9-4K-OD-SMP-HWSCHED-96-boot_a.img)的 SHA-256 为 `dee81889a38c6f51101337df2b4e01effb3c24fde370fdd143cabfdf80b3f13f`。发布文件与本轮打包产物逐字节一致，原厂启动镜像与备份一致。[校验表](../../private/ufs-active.qruzmn/release/SHA256SUMS)和[预检记录](../../private/ufs-active.qruzmn/release/preflight.txt)保留在同一目录。

[连续提交代码](hwsched_burst.h)复用 GQXOkr 已验证的上下文和内存。前 9 个任务逐个提交，之后每批最多 16 个。每个任务有独立的命令缓冲区和写回字，每批结束复核此前所有任务。队列头占 12 字，剩余 1,012 字。每个报文含填充共 12 字，第 85 个报文跨过队尾。第 96 个任务完成时读写指针均应为 140。参考 [Gen8 上下文队列写入](../../private/sm8850-ref/Osilvfe-UniXNU-fairlady/patches/run159/reference/adreno_hwsched.c)的对齐、取模和内存屏障。

- 屏幕 SENT 记录已发布数，OK 记录上一次完整验证的任务数，BAD 记录首个写回不符的序号，RET 记录按序收到的通知数，WR 记录写指针。缺少通知时也可能出现 BAD 为 0。只在测试线程返回后显示终态。按序逐个通知是本实验的验证条件，若固件合并通知，需要结合 EOP 和写回分析。
- 本版沿用稀疏 RAM Data。重启后本次 Data 写入不会保留。
- [主机模型](hwsched-test.cpp)新增 10 组连续任务测试，覆盖缺失、延迟和重复通知，读写位置异常，门铃失败，第 9 和 85 个任务写回缺失，旧值损坏等。[USB 分析测试](../scripts/test-frame-report.py)覆盖计数不符、记录丢失及不完整结果。另通过 23 组 HFI、31 组安全域和 5 组模拟冷启动测试。

在工作区根目录构建连续任务版。去掉 `HES_HWSCHED_BURST=1` 即保留单任务路径。

```sh
HES_HWSCHED_BURST=1 HES_HWSCHED_PROBE=1 HES_PAGE_SIZE=4096 HES_DESKTOP=1 HES_EDGE=0 HES_METAL=1 bash hes/build-hes16.sh
```

## HES-W00 GMU 安全上下文单任务实验（GQXOkr）

**2026-12-20，实机单任务通过。** [刷入记录](../../private/boot-log.iPF7IZ/flash.log)确认只写入 boot_a，A 槽重试次数由 0 恢复为 7，随后重启。fastboot 预读 super 返回 unknown command，boot_a 的发送和写入均为 OKAY。没有回刷安卓。

[本轮采集结果](../../private/boot-log.iPF7IZ/frames.txt)和[原始 USB 记录](../../private/boot-log.iPF7IZ/raw.jsonl)属于同一轮测试。USB 会话 4295943370 的 2,848 条记录序号连续，重放生成的报告与采集结果一致。收到完整终态后，主机主动结束监测，error.log 最后的 KeyboardInterrupt 来自这次操作。采集期间未发现 panic 或存储错误标记。

- 第 7 条关键事件记录 `phase=8 err=0 tables=3 pages=319 domain=0 probe=0 q=0`。第 9、10 条记录 `bind rc=0 count=1` 和 `trusted window verified`。上版停止的 START 已完成。
- 第 11 至 13 条记录 `step=11 ack=9 rc=0`、`MEM n=10 kind=24 flags=33f bytes=4096 align=0` 和 `rd=12 eop=1 result=5e9a8401 power=9 retire=1`。MEM 显示最后处理的请求。队列读指针、完成时间戳、写回字和一次完成通知均符合预期。
- 此次只证明新建上下文可以执行一个 PM4 写内存任务。旧版 CPU 命令环的第 9 个任务、Metal 渲染、WindowServer 连续送帧与显示控制器均未在本次任务中测试。本版沿用 4 KiB 页和 16 GiB 稀疏 RAM Data，重启不会保留本次 Data 写入。

[测试镜像](../../private/ufs-active.GQXOkr/release/HES-E9-4K-OD-SMP-HWSCHED-Probe-boot_a.img) 共 40,902,656 字节，SHA-256 为 `c7364c3da7e620b14aad5cfeb6f0e7d8e1e4a987aa8103629f49eba8f545e67d`。[原厂备份](../../private/ufs-active.GQXOkr/release/HES-original-boot_a.img) 与原始输入逐字节一致。[校验表](../../private/ufs-active.GQXOkr/release/SHA256SUMS)及[启动预检](../../private/ufs-active.GQXOkr/release/preflight.txt)随镜像保留。

### 原厂证据与移植范围

- [原厂模块核对脚本](../scripts/audit-stock-gen8.py)固定荣耀 .117 模块哈希与 Build ID。检查 `kgsl_iommu_bind+0x7d0` 的 VMID 10、分配和归还路径中 VMID 3 与 10 的方向及权限 6 和 7。Gen8.2.1 表中 `0x133f000 - 0x1200000 = 0x13f000`，恰好等于实机请求的 319 页。驱动中的兼容地址区间为 `[0xf0000000, 0x100000000)`。
- [构建脚本](secure_csw.py)从本地 [Fairlady](../../private/sm8850-ref/Osilvfe-UniXNU-fairlady/patches/run172/GpuSecureMemory.cpp) 提交 `fb06775a686abbf5cfdbd285f0438e9fabafe93d` 读取 run161、162、165、170 和 172 的实现，只在实验构建中编入。本次冷启动已完成 SCM 内存移交、元数据共享与 QTB 检查。
- CM3 复位且 GX 关闭时，预分配连续缓冲区，检查保留区、普通 GPU 地址及现有流，向平台申请共享只读页表和移交数据页。SID 0、1 继续使用 CB0，SID 5 使用 CB1，SID 2 单独选择空闲上下文。用 QTB 逐页验证 319 个地址，数据移交后不会由 CPU 读取或写入。归属不明确时保留相关分配，不在运行中复用或尝试回收。当前没有热卸载和完整回收路径，失败后可能需要重启或刷回原厂启动镜像。
- [HFI 应答](hwsched.h)保留地址高低两字。[板级代码](hwsched_probe.inc)只为 `kind=5 flags=0x1007 bytes=1306624 align=0` 绑定本次冷启动的安全记录，地址固定为 `0xf0000000`。安全域准备失败时停止。GPU 初始化后回读 TSB 范围，任务结束后再次检查安全域。

### 安全上下文日志判读

| USB 标记 | 说明 |
|---|---|
| `CSW phase=4/5/6` | 依次开始注册共享元数据、共享页表、移交数据 |
| `CSW phase=7/8` | 开始挂接安全域、检查地址转换。单独的阶段号只表示开始 |
| `CSW phase=8 err=0 tables=3 pages=319 domain=0 probe=0 q=0` | 逐页检查完成。若 q=1，相关分配已隔离 |
| `CSW bind rc=0 count=1` 和 `CSW trusted window verified` | 请求绑定成功，受保护地址窗口回读一致 |
| `HWS step=11 ack=9 rc=0` 和 `HWS JOB rd=12 eop=1 result=5e9a8401 power=9` | 结合固件版本和同一 USB 会话核对任务是否完成 |

[日志分析](../scripts/frame-report.py)按 USB 会话区分记录。若在安全域准备阶段停止，屏幕可能还没有 HWS 终态，需查看 CSW 记录。缺少完整结果时，分析器会报告最后收到的阶段开始标记，实际完成位置仍未知。[分片回归测试](../scripts/test-frame-report.py)按固件版本、内存绑定和窗口回读的实际顺序穿插 HWS 和 CSW 消息，逐个丢弃三条关键记录的 12 个 USB 分片，确保残缺记录不会产生窗口回读成功的结论。主机端分析器更新不改变镜像。

离线复测使用下文的构建开关。另可在工作区根目录单独运行以下检查。安全域模型使用荣耀的流和上下文布局，替代了真实硬件访问。31 组安全域、23 组调度和 5 组冷启动模拟均通过，另重放了 kcwJuB 请求。原始记录没有保存句柄，重放用模拟值。

```sh
/usr/bin/python3 -B hes/scripts/audit-stock-gen8.py --check
python3 -B hes/gpu/secure_csw.py --test
python3 -B hes/scripts/test-frame-report.py
```

## HES-W00 GMU 硬件调度单任务实验（kcwJuB）

2026-12-20，4K 实验版已写入 boot_a 并重启，A 槽重试次数在重启前从 6 恢复到 7。[刷入记录](../../private/boot-log.MSOO6S/flash.log)中 fastboot 预读 super 时提示命令不支持，随后 boot_a 发送和写入均为 OKAY。仅写入此启动分区，尚未回刷安卓。

### 本轮实机结果

**GMU 在 START 请求安全内存时停止，测试任务尚未提交。** 前一轮 mbxyxO 使用 CPU 命令环，第 9 个 GPU 任务未完成。两个实验停止在不同阶段，本轮无法判定原先的桌面黑屏原因。

| [USB 实机记录](../../private/boot-log.MSOO6S/frames.txt) | 判读 |
|---|---|
| `core=50030030 hfi=20070001` | 与固件一致，前四个命令已收到应答 |
| `step=5 ack=4 rc=2 tx=70010a rx=d00b14` | START 尚未完成，收到了内存请求。RC 2 是本地驱动的返回值 |
| `n=7 kind=5 flags=1007 bytes=1306624 align=0` | 此前已回复 7 项服务请求。当前请求为安全特权上下文记录，319 个 4 KiB 页 |
| `rd=0 eop=0 result=0 power=4` | 尚未进入任务阶段，不能按已提交后挂起判读 |

[HFI 定义](../../private/sm8850-ref/Osilvfe-UniXNU-fairlady/patches/run160/reference/adreno_hfi.h)中类型 5 为 `HFI_MEMKIND_CSW_PRIV_SECURE`。标志按十六进制打印，`0x1007` 包含 GPU 访问、特权、写入和安全属性。kcwJuB 的服务函数未支持此请求，进入分配函数前即返回。大小在 2 MiB 上限以内，现有证据没有显示可用内存不足。

荣耀 .117 的 `msm_kgsl.ko` 中，`kgsl_allocate_user+0x11c` 调用 `kgsl_allocate_secure`，分配与回收函数都引用 `hyp_assign_table`。`secure_buffer.ko` 提供此接口并依赖 `qcom_scm_assign_mem_regions`。KGSL 还引用安全 VMID 配置和独立的安全页表操作。上述关系由 [模块核对脚本](../scripts/audit-stock-gen8.py) 验证，属于静态证据。

kcwJuB 只提供普通上下文映射。新实验版的独立安全域与回收限制见上文。

[原始记录](../../private/boot-log.MSOO6S/raw.jsonl)可用 `boot-events.py` 和 `frame-report.py` 重放。四条 HWS 记录连续完整，稍后的系统日志出现丢弃计数。单任务已返回终态后手动结束主机采集，故 error.log 末尾有 KeyboardInterrupt。队列测试按本轮请求头和已知字段重放，未记录的固件句柄使用模拟值，验证没有发送成功应答或触发提交。

本机原厂 KGSL 使用 Gen8 硬件调度。[原厂模块核对](../../private/boot-log.6dHJdP/原厂GPU驱动核对.md)记录了提交路径。一加同平台的 [HFI 参考实现](../../private/boot-log.6dHJdP/ref/adreno_gen8_hwsched_hfi.c)提供了启动和上下文命令顺序。荣耀模块的队列数据起点是 0x30，读写索引分别在 0x14、0x18。设备树中 GMU 为 qcom,gen8-gmu，显示使用 qcom,sde-kms 和 DSI 控制器，USB 使用 qcom,dwc-usb3-msm，存储使用 qcom,ufshc。GMU 可以调度 GPU 工作，显示控制器另行读取图像并送屏。

### 原厂驱动复核

kcwJuB 取代 AyUprT。旧版混用了核心版本和 HFI 协议版本，还沿用了另一处寄存器的位号。不要用旧版判断这台平板的硬件调度能力。这两处偏差是在实验代码中发现的，尚未确定之前桌面黑屏的原因。

- [原厂模块核对脚本](../scripts/audit-stock-gen8.py) 检查 HES .117 的 `msm_kgsl.ko`。根据 `gen8_gmu_version_info`，驱动从寄存器字索引 `0x1d3f8` 取核心版本，从字索引 `0x1d3fc` 取 HFI 版本（每字 4 字节）。当前固件对应 `0x50030030` 和 `0x20070001`。HFI 次版本为 7，四字应答中的非负功能值可以非零，仍需单独检查状态字。
- `gen8_hfi_irq_handler` 在 `GMU2HOST_INTR_INFO` 检查第 15 位。忙闲判定仍读取 `GMUAO_GPU_CX_BUSY_STATUS` 第 23 位。两者均从第 0 位计数。
- 参考一加同平台实现，实验路径在启动 CM3 前为队列、DCVS、虚拟寄存器页和跟踪缓冲区预留共 7 页，通过 `GMUCX_GENERAL_11` 指向 `0x61002000`。跟踪缓冲区满时丢弃新记录，未启用定时和阈值中断。此配置仍需实机验证。

### 构建和验证

- [实验镜像](../../private/ufs-active.kcwJuB/release/HES-E9-4K-OD-SMP-HWSCHED-Probe-boot_a.img) 是 40,902,656 字节。SHA-256 为 `662a48462e09b363c912fb86191e47cb368a1f285f979466aa7e204b3ae96788`。同目录有原厂回退镜像、[校验表](../../private/ufs-active.kcwJuB/release/SHA256SUMS)和[预检结果](../../private/ufs-active.kcwJuB/release/preflight.txt)。本轮沿用 16 GiB 稀疏 RAM Data，重启后本次 Data 写入不会保留。未改安卓分区。
- 构建开关为 `HES_HWSCHED_PROBE=1 HES_PAGE_SIZE=4096 HES_DESKTOP=1 HES_EDGE=0 HES_METAL=1 bash hes/build-hes16.sh`。仅在 4K Metal 构建上加入 `hes-hwsched=1`。该参数让 GPU 线程在测试后返回，不发布 Metal，不启动 WindowServer 的 GPU 提交路径。未指定时沿用原先的 CPU 命令环。两条路径不能在同一轮启动中切换。
- [协议](hwsched.h) 和 [板级接入](hwsched_probe.inc) 由 prepare.py 注入生成目录。启动前为 GMU 建好非缓存映射，按权限分组。START 期间处理内存与计数器请求，确认 GPU 映射后才答复。首个不支持的类型会中止。独立分配最多 32 项，每项不超过 2 MiB。kcwJuB 不支持安全内存、GMU 缓存请求、外设地址映射、平台服务、抢占和多上下文恢复。
- [5 组模拟冷启动](firmware-test.c) 读取平板提取的固件文件，模拟寄存器和就绪信号，不在主机执行固件。[队列和通信测试](hwsched-test.cpp)在 kcwJuB 时有 21 组，使用真正的 AdrenoHfi.c 命令写入函数与模拟固件。覆盖正常完成、回绕、旧版描述符、计数器、错误 ACK、队列满、缺失写回或完成值等。两组均通过 ASan/UBSan。未覆盖真实固件时序、物理映射、CP 执行和面板。原厂模块核对、Gen8 环、帧分析、显示交接、USB 日志与 IB 测试通过。以下命令在工作区根目录运行，仅生成临时测试产物。

```sh
python3 -B - <<'PY'
import subprocess, tempfile
with tempfile.TemporaryDirectory() as tmp:
    d = 'upstream/kits/AdrenoFirmware'
    flags = ['-Wall','-Wextra','-Werror','-fsanitize=address,undefined']
    src = 'private/gpu/src/'
    files = [src+'Iceland'+name+'.c' for name in ('Gmu','Hfi','CmdDb')]
    subprocess.run(['clang',*flags,'-O1','-I'+src,'hes/gpu/firmware-test.c',*files,'-o',tmp+'/fwtest'],check=True)
    subprocess.run([tmp+'/fwtest'],check=True)
    subprocess.run(['clang',*flags,'-c',d+'/AdrenoHfi.c','-o',tmp+'/hfi.o'],check=True)
    subprocess.run(['clang++','-std=c++17',*flags,'-I'+d,'hes/gpu/hwsched-test.cpp',tmp+'/hfi.o','-o',tmp+'/test'],check=True)
    subprocess.run([tmp+'/test'],check=True)
PY
```

### 实机判读

先看 `MARK HWS FW core=50030030 hfi=20070001`，再核对 `MARK HWS step=`、`MARK HWS MEM`、`MARK HWS JOB`。USB 断开时调试屏也会显示最终状态。屏幕若只剩黑色，不能据此断定任务成败。

| STEP | 对应位置 |
|---|---|
| 0 | GMU 或性能表启动未完成。若提前返回，查 maps failed、GMU not ready 和 power unavailable |
| 1–5 | HWSCHED、KPROF、CORE_FW_START、AQE、START。内存请求可从 MEM 读取种类、标志、字节数及对齐 |
| 6 | 电源投票、GX 就绪、寄存器回读 |
| 7–8 | 通过 HFI 发送 CP 初始化，检查空闲及原有 ZAP 加载流程 |
| 9–10 | 注册测试上下文和队列地址 |
| 11 | 单个 16 字节 IB 向测试页写入指定值。RD、EOP 与 RESULT 分开检查 |

实机自动判读要求同一次 USB 枚举的版本匹配、`step=11 ack=9 rc=0` 且 `rd=12 eop=1 result=5e9a8401 power=9`。9 个应答包括启动 5 个、CP 命令 2 个和上下文命令 2 个。retire 记录有无收到额外通知。RC 2 表示内存请求无法满足，4 为平台请求，5–8 为包格式、非预期应答、拒绝或传输故障，9 为硬件状态异常，10 为超时，11 为容量不足，12 为参数或状态不符，13 为任务未完整完成。即使通过，也仍需接入连续多帧、每进程页表、完成通知和故障恢复，才能用实机桌面验证黑屏原因。
