"""HES host-side Fastboot checks. No flash, erase or slot changes."""
import argparse
import fcntl
import json
import os
from pathlib import Path
import re
import subprocess
import time

ROOT = Path(__file__).resolve().parents[2]
EXPECTED = {"product": "canoe", "current-slot": "a", "is-userspace": "no"}


def check(serial, call):
    for key, value in EXPECTED.items():
        output = call("-s", serial, "getvar", key)
        fields = re.findall(r"^" + re.escape(key) + r":[ \t]*(.*)$", output, re.M)
        if fields != [value]:
            raise ValueError(f"unexpected {key}: {fields}")


def present(serial, call):
    rows = [line.split() for line in call("devices").splitlines() if line.strip()]
    if rows and rows != [[serial, "fastboot"]]:
        raise ValueError("unexpected Fastboot device list")
    return bool(rows)


def run(serial, mode, call, log, timeout, clock=time.monotonic, sleep=time.sleep):
    if not present(serial, call):
        raise ValueError("target absent")
    check(serial, call)
    log("verified", **EXPECTED)
    if mode == "probe":
        return
    if mode == "loopback":
        call("-s", serial, "reboot-bootloader")
    deadline = clock() + timeout
    offline = False
    while clock() < deadline:
        online = present(serial, call)
        if not online and not offline:
            offline = True
            log("offline")
        elif online and offline:
            check(serial, call)
            sleep(1)
            if not present(serial, call):
                raise ValueError("unstable return")
            check(serial, call)
            if clock() < deadline:
                log("fastboot_returned")
                return
            break
        sleep(.25)
    raise TimeoutError("no verified return" if offline else "no disconnect observed")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("mode", choices=["probe", "watch", "loopback"], nargs="?", default="probe")
    parser.add_argument("--serial", required=True)
    parser.add_argument("--timeout", type=int, default=120)
    args = parser.parse_args()
    if not re.fullmatch("[A-Za-z0-9_-]+", args.serial) or not 5 <= args.timeout <= 600:
        parser.error("invalid serial or timeout (5..600 s)")
    os.umask(0o077)
    folder = ROOT / "private" / "fastboot-lab"
    folder.mkdir(parents=True, exist_ok=True)
    with (folder / "lock").open("a") as lock:
        fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        with (folder / f"{time.time_ns()}-{args.mode}.jsonl").open("x") as out:
            def log(event, **data):
                row = json.dumps(dict(time=time.time(), event=event, **data))
                print(row, file=out, flush=True)
                print(row, flush=True)

            def call(*words):
                result = subprocess.run(["fastboot", *words], text=True, timeout=5,
                                        stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
                log("command", args=words, rc=result.returncode, output=result.stdout)
                if result.returncode or "FAILED" in result.stdout:
                    raise ValueError("fastboot command failed")
                return result.stdout

            log("start", **vars(args))
            try:
                run(args.serial, args.mode, call, log, args.timeout)
            except (OSError, ValueError, subprocess.TimeoutExpired, KeyboardInterrupt) as exc:
                log("stopped", reason=str(exc) or type(exc).__name__)
                return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
