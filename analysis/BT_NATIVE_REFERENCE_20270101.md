<!-- SPDX-License-Identifier: BSD-2-Clause-Patent -->
# 蓝牙原生系统接入路径的只读对照

2027-01-01。用户参考仓库固定为 xiangyongjun/UniXNU-Honor-Win-Pad@61b17e2c09f606c6107d07dff7f511e248f6ce3f。沿其 Sheng 固定版本 2b4662bca3615c412d73f565cc78d0d57639986e，确认 drivers/QcaBluetooth gitlink 为 UniXNU/QcaBluetooth@2e10ce0cb3282d24ba511dc3ac11b9d108ec2073。14 份只读文本保存在 build/reference/qca-bluetooth-2e10ce0，逐份 Git blob 核对；没有执行、导入或构建参考代码。

macOS 路径位于 src/qbt_tty.c，通过 BSD serial /dev/cu.BLTH 接入原生 bluetoothd 的 POSIX/H4 传输。它与 src/qbt_transport.c 的 iPadOS UART.SK/Skywalk 前端不同，不能将后者作为本项目 macOS 接入的直接替代。qbt_transport.h 的 worker wake/power、双向字节队列和背压仍依赖真正运行的板级 UART 控制器；创建节点本身不是 HCI 或配对通过。

参考 HES 的 hes/daily/bluetooth.py 验证固定 guest 的 bluetoothd、BlueTool、UART transport selector=3、BLTH/设备树路由和原生 launchd 服务。它保留原配对存储。该脚本的二进制偏移、摘要和设备树设置均依赖其固定系统，不能直接套到未经核对的其他镜像；本轮没有修改任何 guest 二进制、服务或配对数据。

许可证需逐文件处理：qbt_tty.c 与公共接口标为 BSD-2-Clause-Patent；qbt_transport.c 有独立来源/许可证记录，qbt_geni_regs.h 及部分 Linux 派生内容标为 GPL-2.0-only。没有将后者复制到本工程 BSD 文件。

参考 HES 使用 3,200,000 baud，本工程下载阶段使用 3,000,000。当前生产 NVM 传输副本已经修补 tag17 data[1] 为 0x0e；data[0] 不是该 baud 字节，不据其 0x15 另改速率。真实 SE5 根时钟仍未取得，#51 只在提供者能同时表示 115200 和 3000000 时允许发布 BT stage。不能用参考波特率或测试中的根时钟常量替代本机硬件证据。

本工程现有 CMD/EVT 固件下载仍缺实际独占 board owner、运行期双向 H4 数据及流控、原生系统路由和实机 HCI 验收。不能发布假 ready、替换配对存储，或以下载成功代替蓝牙耳机/键鼠可用。此记录不改动 #51 生产源码或 #47 设备会话。Wi-Fi 仍保持无线工作的首要目标。
