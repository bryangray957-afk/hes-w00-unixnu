# HES-W00 同型号参考整合

参考仓库：xiangyongjun/UniXNU-Honor-Win-Pad，固定提交 `8f78c3a0de1e1c803d7ae1dc0eb5a20ac06dc9f0`。公开源码与许可证来源见 `third_party/honor-win-pad/source_manifest.json`。

## 已接入生产源码，待本机验收

- 风扇：采用参考实现的 GPIO、PWM 和启动顺序；测速改读 INT_RT_STS。保留独立停止线程和固定试转窗口。#53 已完成内核构建，尚未实机启动。自动温控闭环仍待接入。
- USB3：导入完整 QMP、暖启动交接与角色策略；通过有界 MMIO 适配器使用明确的非回写 ldr/str。先由参考流程确认时钟、停机和旧 DMA 退出，再配置本项目 USB SMMU 和移交 AppleUSBXHCI。新路径不预先运行旧 USB2 时钟/复位代码。
- USB3 入口：`--stage4c --usb3-check --default-entry xnu-u4`；CDC 关闭、Host 开启，保留电压估算电量与显示亮灭。风扇默认关闭，标准板级参数为 1023 字节。既有菜单项保持原样。
- USB3 调谐：从本机备份 DT 生成固定格式 `usb-qmp.bin`，只在本地注入 addon。启动服务在释放 addon 前缓存调谐数据，USB 入口只读该缓存、检查精确大小，并在完整验证所有行后发布。无文件或无效时不写 PHY。

## 验证范围

- 上游 USB 模型：166 对调谐参数、CC1/CC2、HS/SS 角色重插、复位/时钟超时与回退。分别使用本机私有输入和公开合成输入通过。模型成功不等于本机 USB3 已通。
- 本地 MMIO/输入校验模型：边界、寄存器代理赋值、不完整或无效输入不修改调谐表。
- 菜单 15 项回归通过；固件增量注入 4 项回归通过。USB3 仍需完整内核编译与本机验收。
- USB3 此阶段只在启动时接管。AppleUSBXHCI 启动后不在其背后重置 PHY；运行中翻转插头与完整 OTG 角色切换尚未接入。

## 继续整合

Wi-Fi 的 Iceland/ath12k 驱动、Sheng Apple80211 网络层与 HES 电源源码已在隔离目录生成。依赖固定为 Iceland `ed9dc17c91cfc994d755c8bc76c2de70aed3c20d`、Sheng `f9d82c2b3be6e389939aa3fb9094ac328827cbf7`、Ath12kWifi `247804bdb864f8ac7c7f3f105ed00954ebaae171`。

接入前要将参考代码的固定物理 DMA 内存改为本项目拥有的分配与映射，协调 SMMU、电源票据和中断所有权，再连接真实网络收发。当前不将 Wi-Fi 标为生产接通。

蓝牙、灯效、完整 OTG、稳定外屏、快充、Apple ID 和 AirDrop 仍未在本机验收；逐项继续。Wi-Fi 网络接口并不自动提供 AirDrop 所需的 AWDL。

本轮仅临时 RAM 启动，不改变 boot_a/b，不启用刷写参数；本机固件、设备树、镜像与身份材料不提交。

补充：#54 文件路径读取方案未接通本项目的 addon 加载生命周期，USB3 不安排实机启用；后续构建改走内核缓存。#54 风扇路径仍与已编译 #53 相同。
