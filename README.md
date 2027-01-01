<div align="center">

# 荣耀 WIN 平板 · 原生 macOS 27.3

**HES-W00**　｜　Snapdragon SM8850P　｜　Adreno 840　｜　2304 × 1440 横屏

![阶段](https://img.shields.io/badge/阶段-实机开发中-d97706)
![系统](https://img.shields.io/badge/macOS-27.3%20%2826C5035r%29-2563eb)
![平台](https://img.shields.io/badge/平台-UniXNU-087f73)

简体中文 · [English](README.en.md)

[实机进度](#实机进度) · [离线测试](#离线测试) · [移植指南](hes/PORT.md) · [外设清单](hes/DRIVERS.md) · [参与开发](#参与开发)

</div>

在荣耀 WIN 平板上直接启动 XNU，进入 macOS 的 Finder 和 Dock。这个 [UniXNU](https://github.com/UniXNU/UniXNU) 分支记录了从首帧显示到触控操作、无线联网和外设调试的过程。

**想了解桌面体验？** 实机已能横屏操作、调节亮度和连接 Wi-Fi。屏幕曾在 60 Hz 和 165 Hz 之间双向切换，但滚动仍会卡顿，熄屏也偶有延迟。刷新率表示面板工作模式，应用未必能以相同帧率渲染。

> [!WARNING]
> 当前发布内容为开发源码和离线测试，不含刷机包、macOS 系统文件或设备固件。实验使用临时 Data 卷，重启后数据可能丢失。不同设备的分区和内存布局可能不同，直接套用开发记录中的写盘命令可能导致数据丢失或无法启动。

## 实机进度

截至 2027 年 1 月 1 日，下表汇总多个测试版本。最近刷入的版本为 `tjMR35`，后续振动驱动改动尚未在平板上验证。

| 模块 | 已观察到的结果 | 仍需验证 |
| --- | --- | --- |
| [桌面与图形](hes/BALDUR.md) | Finder、Dock 已出现，Adreno 840 参与渲染 | 滚动流畅度、长帧和待机发热 |
| [内屏与触控](hes/DRIVERS.md) | 横屏触控、手动亮度、60 ↔ 165 Hz 切换 | 部分切换被中断，按键熄屏偶有停顿 |
| [UFS 存储](hes/ufs/CANOE-MCQ.md) | 已从内置存储读取系统文件 | 持久化 Data 和连续重启可靠性 |
| [无线连接](hes/DRIVERS.md) | Wi-Fi 已联网，蓝牙可收到低功耗广播 | 近期版本未发现配对中的耳机，音频链路待测 |
| [USB](hes/usb/README.md) | 接入 Mac 后按 USB 2.0 枚举，主机报告 480 Mb/s | macOS 下的 USB 3、OTG 与反复插拔 |
| [外接显示](hes/dp/README.md) | 部分版本能检测到显示器 | 稳定出图、热插拔和外屏音频 |
| [视频解码](hes/video/README.md) | 已接入 Iris VPU 4.0 相关代码 | 实机硬解与播放性能 |
| [机身外设](hes/DRIVERS.md) | 已实现灯效、振动与风扇控制逻辑 | 未观察到背灯或左右短振，风扇未读到有效转速 |

## 离线测试

使用装有 Xcode、macOS SDK 和 Python 3.11 以上版本的 Apple Silicon Mac。基础测试不需要连接平板，也不读取设备分区。

```sh
git clone https://github.com/xiangyongjun/UniXNU-Honor-Win-Pad.git
cd UniXNU-Honor-Win-Pad
PYTHON=python3 bash hes/test-offline.sh
```

看到 `HES offline tests passed without external sources` 即表示基础测试通过。它覆盖 USB 日志解析、显示控制器模拟、触控事件和 UFS 读请求等。若要测试 GPU 命令提交或 Goodix SPI，请按[扩展测试说明](hes/PORT.md#offline-tests)准备指定版本的依赖。

## 参与开发

- **追踪启动过程**　从[板级参数](hes/board.toml)和[早期桌面记录](hes/DESKTOP-15DGbk.md)入手，再对照[后续实测](hes/BALDUR.md)。
- **复现构建环境**　先读[源码布局及构建输入](hes/PORT.md#source-layout-and-private-build-inputs)。HES 脚本使用单独固定版本的 `upstream/`。完整构建还需要自行准备系统文件和板级输入。
- **采集设备信息**　使用 `hes/system/` 下的 ADB 脚本前，先用 `adb devices` 核对目标并设置 `ANDROID_SERIAL`。`snapshot.py` 还需通过 `HES_GPT_BACKUP` 指定原始 GPT 备份目录。
- **报告问题**　请在 [Issues](https://github.com/xiangyongjun/UniXNU-Honor-Win-Pad/issues) 中写明机型、版本、复现步骤和预期结果。附日志前请移除设备序列号、无线网络信息及账号数据。

## 致谢与许可

感谢 [UniXNU](https://github.com/UniXNU/UniXNU)、[NativeMetal](https://github.com/UniXNU/NativeMetal)、[iceland](https://github.com/zhangxucheng018/UniXNU-iceland)、[sheng](https://github.com/UniXNU/UniXNU-sheng) 和 [macOS-DroidVM](https://github.com/Droid-VM/macOS-DroidVM) 的工作。页面编排参考了 [OPPO Pad Mini macOS Release](https://github.com/GuangYiDing/OPPO-Pad-Mini-macOS-Release)。

[贡献指南](CONTRIBUTING.md) · [BSD-2-Clause-Patent](LICENSE) · [依赖与版本](hes/PORT.md#source-layout-and-private-build-inputs)
