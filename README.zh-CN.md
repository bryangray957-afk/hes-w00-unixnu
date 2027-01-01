<div align="center">

# 在荣耀 WIN 平板上运行 macOS 27.3

**8.4 英寸 · 2304 × 1440 横屏 · Adreno 840 · 60 / 165 Hz 实测切换**

![Device](https://img.shields.io/badge/HONOR_WIN_Pad-HES--W00-202938)
![SoC](https://img.shields.io/badge/Snapdragon-SM8850P-b52838)
![macOS](https://img.shields.io/badge/macOS_27.3-26C5035r-1769aa)
![Stage](https://img.shields.io/badge/阶段-开发预览-c26b12)

**简体中文** · [English](README.en.md)

[实机体验](#实机体验) · [硬件进度](#硬件进度) · [离线测试](#离线测试) · [移植指南](hes/PORT.md) · [审计复核](hes/AUDIT-61b17e2.md) · [参与开发](#参与开发)

</div>

这个 [UniXNU](https://github.com/UniXNU/UniXNU) 分支让荣耀 WIN 平板直接启动 XNU，进入 macOS 的 Finder 和 Dock。实机可以用手指操作横屏桌面、调节屏幕亮度、连接 Wi-Fi。开发工作集中在桌面流畅度、外设连接和重启后的数据保留。

> [!IMPORTANT]
> **目前提供源码和离线测试，尚无可直接安装的发行包。** 仓库不含 macOS 系统文件、设备固件和启动镜像。想先了解适配情况，可以看下方实测表。参与开发可从[无需平板的离线测试](#离线测试)开始。

## 实机体验

**USB 3 与散热**　在 [`F5YoQz` 实机测试](hes/AUDIT-61b17e2.md)中，平板端 macOS 和连接的 Mac 均报告 **5 Gb/s**。这是 USB 协商速率，实际文件传输速度仍待测量。风扇设为 7,000 rpm 后，驱动多次读到转速反馈。


**触控与显示**　`F5YoQz` 已实测 60 Hz 和 165 Hz 双向切换，滚动仍可能卡顿。面板设备树带有原厂 60/90/120/165/185/240 Hz 六档 DFPS 时序；自 `GUNeI2` 起，显示工作循环按原厂 LP DCS 切换命令在静置 60 Hz 与启动高刷档之间自动切换，实机已记录到切换确认与失败回退。较早的 `Qs8sRT` 已确认触摸和左右振动有响应，独立蓝牙窗口可以发现测试配件，系统设置里仍看不到。

**外设供电**　灯效供电与 ADSP 服务此前被挂在音频链路成功之后，音频初始化失败时灯效服务与供电都不会启动。当前候选构建（`M0JBft`）已把两者与音频解耦，待实机复验；风扇与振动本就独立于音频，剩余问题按 `MARK DAILY` 日志核对。

**稳定性**　`qWxOkF` 曾在进入桌面后黑屏重启，原因尚未查明。当前源码更新了 USB 连接检测、显示诊断和 XNU 超时保护。详见[审计复核](hes/AUDIT-61b17e2.md)和[内核补丁说明](hes/patches/xnu/PATCHES.md)。

## 硬件进度

下表汇总多个构建的实测结果。各版本的差异见[外设记录](hes/DRIVERS.md)和[桌面调试记录](hes/BALDUR.md)。

| 模块 | 进度 | 已验证的能力与限制 |
| --- | --- | --- |
| [桌面与 GPU](hes/BALDUR.md) | 🟢 已进桌面 | Finder、Dock 和 Adreno 840 渲染已运行，仍有长帧和待机发热 |
| [内屏与触控](hes/display/) | 🟢 实机可用 | 横屏触控、手动亮度、60 ↔ 165 Hz 切换已实测，按键熄屏偶有延迟 |
| [Wi-Fi](hes/daily/HesWifiCurrent.inc) | 🟢 已联网 | 测试机已连接无线网络 |
| [UFS 与 Data](hes/ufs/CANOE-MCQ.md) | 🟡 部分可用 | 可读取内置存储中的系统文件，Data 仍使用临时卷 |
| [蓝牙](hes/DRIVERS.md) | 🟡 部分可用 | 独立窗口能发现配件，系统列表、配对、重连与音频仍待验证 |
| [USB 与 OTG](hes/usb/README.md) | 🟡 部分可用 | 实机已协商到 5 Gb/s，持续传输与反复插拔待测，OTG 的 DMA 隔离仍在完善 |
| [Iris 视频解码](hes/video/README.md) | 🟡 已有输出 | 硬件解码出现过输出，也记录到固件错误，持续播放待验证 |
| [外接显示](hes/dp/README.md) | 🟡 已检测到设备 | 部分版本能识别显示器，稳定出图、热插拔和外屏音频待验证 |
| [振动、背灯与风扇](hes/DRIVERS.md) | 🟡 部分可用 | 左右振动有响应，风扇已读到转速，机身背灯未亮；外设供电与 ADSP 的错误耦合已修复，待实机复验 |
| [扬声器与麦克风](hes/DRIVERS.md) | ⚪ 待实测 | 已有驱动和音频接口，仍需确认双声道播放与录音质量 |

> [!WARNING]
> 临时 Data 卷中的改动可能在重启后丢失。开发记录中的分区地址和内存布局来自特定测试机。直接照搬写盘命令可能损坏数据或导致设备无法启动。

## 离线测试

使用装有 Xcode、macOS SDK 和 Python 3.11 或更新版本的 Apple Silicon Mac。基础测试不需要连接平板，也不读取设备分区。

```sh
git clone https://github.com/xiangyongjun/UniXNU-Honor-Win-Pad.git
cd UniXNU-Honor-Win-Pad
PYTHON=python3 bash hes/test-offline.sh
```

看到 `HES offline tests passed without external sources` 即表示基础测试通过。它覆盖 USB 日志解析、显示控制器模拟、触控事件和 UFS 读请求等。若要测试 GPU 命令提交或 Goodix SPI，请按[扩展测试说明](hes/PORT.md#offline-tests)准备指定版本的依赖。

## 源码导航

| 想了解什么 | 从哪里开始 |
| --- | --- |
| 日用构建采用哪些配置 | [板级配置](hes/board-daily.toml) · [构建脚本](hes/build-daily.sh) · [源码清单](hes/configs/daily-scripts.list) |
| 启动时怎样交接硬件 | [UEFI](hes/scripts/uefi/) · [XNU 补丁](hes/patches/xnu/) · [存储驱动](hes/ufs/) |
| 如何复核驱动修改 | [审计逐项说明](hes/AUDIT-61b17e2.md) · [测试用例](hes/tests/) · [离线测试入口](hes/test-offline.sh) |

## 参与开发

- **追踪启动过程**　从[板级参数](hes/board.toml)和[早期桌面记录](hes/DESKTOP-15DGbk.md)入手，再对照[后续实测](hes/BALDUR.md)。
- **复现构建环境**　先读[源码布局及构建输入](hes/PORT.md#source-layout-and-private-build-inputs)。HES 脚本使用单独固定版本的 `upstream/`。完整构建还需要自行准备系统文件和板级输入。
- **采集设备信息**　使用 `hes/system/` 下的 ADB 脚本前，先用 `adb devices` 核对目标并设置 `ANDROID_SERIAL`。`snapshot.py` 还需通过 `HES_GPT_BACKUP` 指定原始 GPT 备份目录。
- **报告问题**　请在 [Issues](https://github.com/xiangyongjun/UniXNU-Honor-Win-Pad/issues) 中写明机型、版本、复现步骤和预期结果。附日志前请移除设备序列号、无线网络信息及账号数据。

## 致谢与许可

感谢 [UniXNU](https://github.com/UniXNU/UniXNU)、[NativeMetal](https://github.com/UniXNU/NativeMetal)、[iceland](https://github.com/zhangxucheng018/UniXNU-iceland)、[sheng](https://github.com/UniXNU/UniXNU-sheng) 和 [macOS-DroidVM](https://github.com/Droid-VM/macOS-DroidVM) 的工作。页面编排参考了 [OPPO Pad Mini macOS Release](https://github.com/GuangYiDing/OPPO-Pad-Mini-macOS-Release)。

[贡献指南](CONTRIBUTING.md) · [BSD-2-Clause-Patent](LICENSE) · [依赖与版本](hes/PORT.md#source-layout-and-private-build-inputs)
