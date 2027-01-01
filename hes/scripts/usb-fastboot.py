"""One paired HES desktop to bootloader request. Default is a read-only probe."""
import argparse
import hashlib
import hmac
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import time

import fastboot_lab
from hes_fb_key import KEY, pairing
from watch190 import details, identify, locate, snapshot

TARGET = KEY.with_name("usb-fastboot-target.json")


def pin(port, serial, dest=TARGET):
    """Called when the bootloader identity and physical USB location were verified."""
    data = dict(port=port, serial_sha256=hashlib.sha256(serial.encode()).hexdigest())
    with tempfile.NamedTemporaryFile(dir=dest.parent, mode="w", delete=False) as temp:
        json.dump(data, temp)
    os.replace(temp.name, dest)


def match_device(rows, port):
    ids = identify(rows, port)
    if (len(ids) != 1 or ids[0][:2] != (0x1209, 1) or not ids[0][2] or
            details(rows, port)[0]["interfaces"] != [[0, 255, 0, 0]]):
        raise ValueError("已配对 USB 口上未找到 HES 桌面接口")
    return ids[0][2]


def respond(key, packet):
    if (len(packet) != 96 or packet[:8] != b"HFB1\x70\0\0\0" or
            packet[8:40] == bytes(32) or packet[72:] != bytes(24)):
        raise ValueError("USB 设备未返回有效的 HES 配对请求")
    nonce = packet[8:40]
    proof = hmac.digest(key, b"HES-FB1D" + nonce, "sha256")
    if not hmac.compare_digest(packet[40:72], proof):
        raise ValueError("USB 设备与本机配对不符")
    return hmac.digest(key, b"HES-FB1H" + nonce, "sha256")


def bridge(folder):
    exe = Path(folder) / "fb-ep0"
    subprocess.run(["xcrun", "clang", "-DHES_FB_PROXY", Path(__file__).with_name("ep0-read243.c"),
                    "-framework", "IOKit", "-framework", "CoreFoundation", "-o", exe], check=True)
    return exe


def transaction(exe, entry, port, key, reboot):
    with subprocess.Popen([exe, str(entry), str(port)], stdin=subprocess.PIPE,
                          stdout=subprocess.PIPE) as client:
        try:
            tag = respond(key, client.stdout.read(96))
            if reboot:
                print("HES 配对成功，正在请求进入 Fastboot，临时 Data 将清空。", flush=True)
            # The process accepts EOF alone as probe, or a single complete tag.
            reply, _ = client.communicate(tag if reboot else b"", timeout=12)
        except BaseException:
            client.kill()
            raise
        if reboot and (client.returncode or reply != b"HFB1\x79" + bytes(91)):
            # A disconnect during status can leave the outcome unknown.
            print("未收到完整回执，只等待设备重新枚举，指令不会重发。", flush=True)
        elif client.returncode:
            raise ValueError("USB 探测失败")
        elif reboot:
            print("已收到进入 Fastboot 的请求回执。", flush=True)


def fastboot_client():
    fb = shutil.which("fastboot") or Path.home() / "Downloads/platform-tools/fastboot"
    def call(*args):
        run = subprocess.run([fb, *args], stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                             timeout=5, text=True)
        if run.returncode:
            raise ValueError("Fastboot 读取失败")
        return run.stdout
    return call


def verify_return(port, identity, call, timeout):
    start = time.monotonic()
    while time.monotonic() - start < timeout:
        rows = [r.split() for r in call("devices").splitlines() if r.strip()]
        if not rows:
            time.sleep(0.6)
            continue
        if len(rows) != 1 or len(rows[0]) != 2 or rows[0][1] != "fastboot":
            raise ValueError("Fastboot 列表不唯一或设备未授权")
        serial = rows[0][0]
        if hashlib.sha256(serial.encode()).hexdigest() != identity:
            raise ValueError("Fastboot 设备不匹配")
        if locate(snapshot(), serial) != port:
            raise ValueError("Fastboot 所在 USB 口已变化")
        fastboot_lab.check(serial, call)
        return time.monotonic() - start
    raise TimeoutError("未在时限内看到已配对的 Fastboot 设备，未重发请求")


def main():
    args = argparse.ArgumentParser(description=__doc__)
    args.add_argument("--reboot", action="store_true", help="立即重启至 Fastboot，清空临时 Data")
    args.add_argument("--port", type=lambda s: int(s, 0), help="临时指定更换后的 USB locationID")
    args.add_argument("--timeout", type=int, default=150)
    a = args.parse_args()
    target = json.loads(TARGET.read_text())
    port = target["port"] if a.port is None else a.port
    identity = target["serial_sha256"]
    if (not re.fullmatch("[a-f0-9]{64}", identity) or type(port) is not int or
            not 0 < port <= 0xffffffff or not 1 <= a.timeout <= 600):
        raise ValueError("USB 配对信息或等待时限无效")
    key = pairing()
    with tempfile.TemporaryDirectory() as td:
        exe = bridge(td)
        entry = match_device(snapshot(), port)
        if a.reboot:
            call = fastboot_client()
            if call("devices").strip():
                raise ValueError("已有 Fastboot 设备连接，不发送重启指令")
        transaction(exe, entry, port, key, a.reboot)
    if not a.reboot:
        print("已验证 HES 桌面及 USB 配对，未发送重启指令。")
        return
    seconds = verify_return(port, identity, call, a.timeout)
    print(f"已确认同一台设备进入 Fastboot，canoe，A 槽，耗时 {seconds:.1f} 秒。")


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, KeyError, subprocess.SubprocessError) as error:
        sys.exit(str(error))
