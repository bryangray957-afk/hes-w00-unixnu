# 荣耀 WIN Pad HES-W00

当前问题和验收进度见[交接文档](../HANDOFF.md)。移植细节见[开发指南](PORT.md)和[桌面、触控与重启记录](DESKTOP-15DGbk.md)。实测已到 Finder，尚有显示、触控和稳定性问题。下面保留项目最早的板级勘查记录。

## 早期移植

参考仓库 iceland 提交 4600ec2a65bd16abdb7c97958afa62559ac1cc14。当前仅含板级片段，无法启动。不要使用一加的 board.toml、UEFI、RAM 地址、磁盘 LBA 或持久日志补丁。

实机 fastboot 报告 canoe、hw-revision 20000、UFS、A/B、活动槽 a、unlocked yes。未发现 unixnu 分区。boot_a 和 vendor_boot_a 各 96 MiB，dtbo_a 8 MiB。KBL ADB 读取的 dtbo_a SHA-256 为 7d2aed92ba417d86cfa9511cfa77b0902e20edde37e45888e53953b88a8efd0e。

- 表项 1 为第一层 HES 0x177d，表项 0 为第二层 0x1f68，产品 HES-W00、HES_W00_VA、SH1HESM。
- 第一层 THP 触控使用 qupv3_se2_spi，CS0，10 MHz。输入和笔坐标上限 1440 × 2304。具体 IC、复位、IRQ 待验证。第二层指定 WCN7851。片段中两者默认禁用。
- reservations.csv 仅列出第一层通过 reserved_memory 符号指向的节点。启动画面预留 43 MiB，不能据此确定活动 framebuffer、stride 或可分配内存。

## Android 17 实机核验

已从 root ADB 读取 /sys/firmware/fdt 和 /proc/iomem。SM8850P，SoC ID 661 rev 2.0，MemTotal 15809604 KiB，Adreno840v2。触控 spi2.0 绑定 honor_thp，控制器地址 0xa88000。面板 260_494 8p4 project_HD224 ver_002，DSI 命令模式，1440×2304，DRM 列出 60/90/120/165/185/240 Hz，背光上限 16383。这些参数不能替代启动时 GOP 查询。

**禁止沿用一加磁盘参数。** 安卓 userdata 为 sda63，起始 36585472 个 512 字节扇区，长度 960368640 个扇区。一加的 300 GiB 区域全部与其重叠。board.toml 不含部署、固件或数据分区配置，内核配置为 RAM 方案草稿。

live-reservations.csv 记录运行树 68 个保留节点。layout.py 取运行树内存和 System RAM 交集，扣除已知静态预留和 iomem 子区域后按 2 MiB 对齐。候选区间 [0x8c0000000, 0xbe5800000) 仅用于离线测试。动态预留、加载器及 UEFI 分配尚未核实。Android 没有导出 EFI 内存图。

## 离线复验

在工作区根目录运行下列命令。需要 Python 3.11+ 和 dtc 工具集。private 内含可能带设备标识的本机原始数据，不应公开。

```sh
python3.14 hes/extract.py
python3.14 hes/reservations.py
python3.14 hes/layout.py
sh hes/check.sh
python3.14 hes/verify.py
```

UniXNU 主树 7b1237932be1c66c85b39ddb702e1473deb1cc3b。feeds.toml 锁定 Sunshineix 的 SM8850 公共树，和 iceland 引用的版本不同。适配了三单元中断描述。private/hes-test.dtb 为离线测试树，触控片段另测，未挂入主树。还缺荣耀 UEFI 平台、启动时内存图和 GOP 实测、XNU 补丁移植与完整构建验证。未执行设备启动测试。

## 首批驱动源码与验证

在工作区执行 `bash hes/build.sh`。使用本机 Kernel.framework、Apple IOHIDFamily e31e90a24c27ad6cbe981650d12a1a4124065b03、UniXNU/ShengHidInput 114061452959a547aaa08f9ca5aa54033394ca2f 和上游 GopFramebuffer 2bb3503f0d6206a14011abe5104448e82700f19d。构建脚本在 private/build 中生成荣耀坐标版本的 NativeHidInput.cpp，编译 arm64e 静态库并运行测试。IOHIDDevice 有 SDK 弃用警告。测试需要 private 下的 live.dtb、inputs.txt 和 display-storage.txt。

库为独立的板级开发产物，尚未链接到目标 XNU。目标 26C5035r 仍需完成 IOHIDFamily ABI、元类注册、预链接和启动调用。当前不与另一个 NativeHidInput 或 NativeGOPPresenter 实例同时链接。入口见 package/HesBoard.h。由同一初始化线程在 IOKit 和 C++ 元类就绪后调用。

- hes_start_gop 仅在引导层确认 BGRX、无旋转、1440×2304、32 位、映射位于 splash 预留区时允许创建 GOP 服务。按实际行跨度检查大小。只提供帧传输，不带 GPU 接管、WindowServer 显示注册、DSI 命令模式刷新或背光。无法确认格式时传 false。
- hes_start_input 注册组合 HID，hes_start_digitizer 可补挂独立数字化仪。[THESCI1500 触控进度](DRIVERS.md#触控) 包括原厂帧解析和模拟测试。BNmGXE 已接入启动镜像，运行结果见驱动说明。
- hes_start_keys 需要平台先提供经确认的 PON 专用 observer 通道映射和 GPIO101 输入寄存器映射。在独立的 IOWorkLoop 上每 5 ms 采样，15 ms 防抖。电源事件由调用方显式选择，初次测试应关闭。会向 observer 命令寄存器发起读事务，当前没有在设备执行。读取失败停止轮询。销毁映射前在同一工作循环调用 hes_stop_keys。
- tests/test.cpp 仅对纯逻辑进行 ASan 与 UBSan 测试。tests/live.py 对照安卓采样和 DTB，并核对库内板级符号。两者均不能证明目标系统可加载驱动。

## Adreno 840 内核驱动

[适配记录和验证范围](gpu/README.md)。在工作区根目录运行 `bash hes/build.sh --gpu` 可复验显示、输入、GPU 两个静态库。默认 defconfig 仍关闭 GPU，SDK 产物不可刷入。

## 显示、电源与触控更新

最新接口、离线测试和实机验证缺口见 [DRIVERS.md](DRIVERS.md)。
