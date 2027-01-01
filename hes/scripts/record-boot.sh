#!/bin/bash
# Read-only capture. Start in fastboot, or pass the previous raw.jsonl as argument 3 on the same USB port. Never flashes or reboots.
set -euo pipefail
umask 077
cd "$(dirname "$0")/../.."
serial=${1:?serial required}
# Include the pre-reboot wait and late failures on a 30-minute run.
seconds=${2:-2400}
[[ $seconds =~ ^[1-9][0-9]*$ ]] || { echo "invalid duration" >&2; exit 2; }
dest=$(mktemp -d "$PWD/private/boot-log.XXXXXX")
echo "$dest"
summarize_capture() {
    python3 -B hes/scripts/boot-events.py < "$dest/raw.jsonl" > "$dest/events.txt" || return 1
    python3 -B hes/scripts/frame-report.py < "$dest/events.txt" > "$dest/frames.txt" || echo "Frame report unavailable" >&2
    python3 -B hes/scripts/login-display-report.py < "$dest/events.txt" > "$dest/timeline.txt" || echo "Boot timeline unavailable" >&2
    python3 -B hes/scripts/clock-report.py "$dest" > "$dest/clocks.txt" || echo "Clock report unavailable" >&2
    python3 -B hes/scripts/desktop-watchdog.py --touch "$dest" > "$dest/touch.txt" || echo "Touch report unavailable" >&2
    python3 -B hes/scripts/desktop-watchdog.py --launch "$dest" > "$dest/launch.txt" || echo "Launch report unavailable" >&2
    python3 -B hes/scripts/desktop-watchdog.py --meter "$dest" > "$dest/meter.txt" || echo "UFS meter unavailable" >&2
    python3 -B hes/scripts/desktop-watchdog.py --thermal "$dest" > "$dest/thermal.txt" || echo "Thermal report unavailable" >&2
    python3 -B hes/scripts/panel-cadence.py "$dest" > "$dest/cadence.txt" || echo "Display cadence unavailable" >&2
    python3 -B hes/scripts/panel-cadence.py --paired "$dest" > "$dest/paired.txt" || echo "Paired frame timing unavailable" >&2
    python3 -B hes/scripts/daily-report.py "$dest/live.txt" > "$dest/daily.txt" || echo "Daily device report unavailable" >&2
    python3 -B hes/scripts/touch-response.py "$dest" > "$dest/touch-response.txt" || echo "HID response report unavailable" >&2
    python3 -B hes/scripts/present-phases.py "$dest" > "$dest/present-phases.txt" || echo "Presenter phases unavailable" >&2
    python3 -B hes/scripts/vm-windows.py "$dest" > "$dest/vm-windows.txt" || echo "VM windows unavailable" >&2
    python3 -B hes/scripts/app-pressure.py "$dest/events.txt" > "$dest/pressure.txt" || echo "Memory report unavailable" >&2
    python3 -B hes/scripts/od-report.py < "$dest/events.txt" > "$dest/od-report.txt"
}
trap summarize_capture EXIT
previous=${3:-}
set --
if [[ -n $previous ]]; then
    port=$(python3 - "$previous" <<'END'
import json,sys
with open(sys.argv[1]) as records:
    first=json.loads(next(records))
port=first['location']
if type(port) is not int or not 0<port<=0xffffffff or len(first['devices'])!=1 or first['devices'][0][:2]!=[6353,53261]:
    sys.exit('Expected a capture starting with one Fastboot target')
print(port)
END
    )
    set -- --resume-port "$port"
fi
if [[ "${HES_ADAPTIVE_USB:-0}" == 1 ]]; then set -- "$@" --adaptive-usb; fi
caffeinate -i python3 -uB hes/scripts/watch190.py --serial "$serial" --d9 --seconds "$seconds" "$@" 2>"$dest/error.log" | python3 -uB hes/scripts/boot-log-sink.py "$dest" 2>"$dest/summary-error.log"
