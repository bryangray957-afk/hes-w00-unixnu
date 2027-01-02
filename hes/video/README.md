# HES-W00 Iris VPU 4.0 硬解（VideoToolbox 半虚拟化）

**2027-01-02 更新**　实机已确认 Iris 视频硬解可用。YGn1MX 记录到 456 帧硬件输出。以下保留早期错误记录和复测方法。

## 验证硬件输出

Qs8sRT 曾有解码输出增长，后续同时出现依赖帧错误与固件致命状态。从 qWxOkF 起加入[恢复逻辑](hes-iris-recovery.patch)以及[错误回放](../tests/video-iris.py)。F5YoQz 的样片传输已校验，但 QuickTime 打开后没有窗口，不能据此确认该次播放。

YGn1MX 的临时桌面附有自制的「离线播放测试.mp4」，H.264、1920 × 1080、30 fps、450 帧，无音频。打包只接受配置的固定样片，未改外置数据包。只有本次播放期间硬解输出计数增长、无新增致命错误、画面正常推进才算硬解通过。应用能打开、历史累计帧数以及软件解码成功均不能证明这一点。

HES-W00（canoe / SM8850P）与 OPD2513、TB323FU 共用 Iris VPU 4.0 视频解码器。
这里把 iceland 的 `package/video` 平台移植到 HES，并把 `sheng/drivers/QcomIris`
（Iris HFI Gen2、SMMU 页表、VtHost/VtParavirt）接到 HES 的日用内核归档中。

## 已核对的本机资源（private/live.dtb）

| 资源 | 值 |
| --- | --- |
| VPU MMIO | `0x02000000`，`0xf0000` |
| GCC / VIDEO_CC | `0x00100000` / `0x020f0000` |
| GIC SPI | `174`（INTID 206） |
| Apps SMMU | `0x15000000`，SID `0x1940/0x1943/0x1944/0x1a20` |
| 固件 carveout | `video_mem 0x9a600000`，8 MiB |
| PAS ID | 9 |
| 固件 | `/private/var/firmware/vpu40_2v.mbn`（原厂 `vendor/firmware/vpu40_2v.mbn`，2,490,344 字节，SHA-256 `965513e9…79d4`） |

HES 的四条非安全视频流通过日用内核的共享路由表登记，占用独立的翻译域 CB79。USB、UFS、触摸和外设旁路保留各自的域。四条流同时通过回读后才公布，安装失败时撤销本次写入。

## 新增文件

- `hes/video/HesVideoProbe.cpp`：平台探测（SMMU 域、HFI 队列、时钟/电源、PAS 固件装载、
  IRQ 线程、`AppleVideoToolboxParavirtualizationDriver` 挂载）。由启动参数 `hesvideo=1`
  开启，默认关闭。探测在独立内核线程里运行。仅外置固件方案在 `/private/var/firmware/vpu40_2v.mbn`
  尚未就绪时最多等待 60 秒（Data 卷晚于早期显示探针挂载）。
- `hes/video/HesVideoPower.cpp`：`hes_video_rpmh_vote/unvote`（`mmcx.lvl`、`mxc.lvl`、
  MM1/SH1/CN0/MM0 BCM）。释放时只清视频独占的 MM1，避免影响 DPU 扫描输出。
- `hes/video/build.py`：HES 编译配方；C/C++ 对象均已用日用 XNU 的 arm64e 记录
  （`-Oz -Werror` + HES 头文件）离线编译通过。
- `hes/scripts/hes_video_seed.py`：以 M6 种子为底，在 APFS 中新增
  `/private/var/firmware/vpu40_2v.mbn`，生成 64,296,176 字节的新 Data 种子并回读验证。

## 日用构建

```sh
HES_VM16K=1 bash hes/build-daily.sh --baldur-desktop --edge-input --desktop-pool \
  --root-stage --ui-memlat --blank-pace --hd224-165 --baldur-srgb --reuse-m6 \
  --usb-fastboot --baldur-c4 --landscape --video-boot
```

- `--video-boot` 校验原厂 .117 固件摘要和长度，将它放入启动内核的数据区，驱动只读访问。打包后再检查默认内核中的完整固件。复用 M6 外置包，只需更新 `boot_a`。
- 原有的 `--video` 仍从 Data 卷加载固件。此选项生成含固件的新外置包，不能与未加固件的 M6 外置包混用。
- 两种方式都设置 `hesvideo=1`。未选上述开关的构建默认不接入 Iris。

## 实机验收

`MARK DAILY VIDEO` 后 14 项依次指初始化阶段、错误码、SMMU 状态、VideoToolbox 注册阶段、客户端打开数、消息数、拒绝数、媒体会话打开数、关闭数、已返回视频帧、帧错误、固件报错、最近一次固件载入结果和时钟错误细节。

初始化阶段 6 和注册阶段 2 表示服务已发布。Iris 按需上电。播放已知编码的 H.264 或 HEVC 时，应看到会话打开、返回帧数持续增加，并核对错误计数。仅有服务发布或播放器显示正常，都不足以证明实际硬解。
