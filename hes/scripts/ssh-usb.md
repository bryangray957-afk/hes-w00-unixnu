# HES 临时系统的 USB SSH

仅用于本机私有调试。执行 `HES_USB_SSH=1 HES_HEART=1 HES_ICELAND_CA=0 bash hes/build-quiet-desktop.sh`。构建只导入 ~/.ssh/id_ed25519_unixnu.pub。平板主机密钥位于 private/hes16/hes-usb-host，首次构建时生成，已装入临时 Data。请勿发布镜像、Data 文件或主机私钥。普通构建不启用此功能。

Mac 上在工作区根目录执行

```sh
clang -DHES_SSH_PROXY -Wno-deprecated-declarations hes/scripts/ep0-read243.c -framework IOKit -framework CoreFoundation -o private/hes16/hes-usb-proxy
python3 -B hes/scripts/ssh-usb.py "$d/raw.jsonl" /bin/sh -s < hes/scripts/hes-ssh-logs.sh > "$d/guest.log"
```

d 是同一 USB 端口从 Fastboot 开始采集的日志目录。先等 watch190.py 退出，确保只有一个客户端使用 EP0。脚本核对 USB 端口、设备和接口，使用预置的 known_hosts 校验平板。去掉 /bin/sh -s 及后面的重定向可进入终端。

设备端只连接回环 2222 端口。每次控制请求最多上传 4 字节、下载 91 字节，USB 错误后应重新连接，不能重发旧请求。只适合小型命令和日志。回环 sshd 仅允许 hes 公钥登录，不提供 TCP 转发。USB 断开时无法依靠 SSH 继续取日志。
