# HES-W00 临时自动登录镜像

在仓库根目录运行下列命令。默认构建仍使用原有 data-od.dbr。登录版仅在本机受控测试，镜像中的自动登录凭据可恢复，不能公开分发。

```sh
HES_AUTO_LOGIN=1 HES_A840_ONLY=1 HES_HWSCHED_RENDER=1 HES_HWSCHED_PROBE=1 HES_PAGE_SIZE=4096 HES_DESKTOP=1 HES_EDGE=0 HES_METAL=1 bash hes/build-hes16.sh
```

首次生成副本会为标准用户 hes 创建专用随机密码，保存在 private/hes16/data-hes-login.password。后续构建复用同一副本。仅加入 staff，原管理员组不变。临时 Data 在重启后重置，镜像内置账户和自动登录配置会重新生效。

`python3.14 -B hes/scripts/verify-hes-login.py` 检查副本。附加构建目录下的 d121-work/root.img 路径可复核成品预检使用的 Data。预检对比了启动项对应的 initrd、root.img 与副本。离线结果只能证明配置存在。实机需核对 Setup Assistant 是否出现、Finder 与 Dock 是否启动及实际屏幕内容。
