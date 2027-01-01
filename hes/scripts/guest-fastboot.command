#!/bin/sh
# Guest only. No sudo, partition writes or host-side fastboot commands.
set -eu
[ "$HOME" = /Users/hes ] && [ "$(/usr/bin/id -u)" = 501 ] || exit 1
umask 077
request="$HOME/.hes-fastboot-once"
confirm=$(/usr/bin/osascript <<'OSA'
tell current application
    activate
    set r to display dialog "重启将丢失临时 Data 中的所有文件和设置。请先保存到外部设备。只进入 Fastboot，不刷写分区。" with title "重启到 Fastboot" buttons {"取消", "重启到 Fastboot"} default button "取消" cancel button "取消" with icon caution giving up after 30
    if not (gave up of r) and (button returned of r is "重启到 Fastboot") then return "yes"
end tell
OSA
) || exit 0
[ "$confirm" = yes ] || exit 0
# Resolve any Automation permission dialog before opening the request window.
/usr/bin/osascript -e 'tell application "System Events" to get its name' >/dev/null || exit 1
/bin/rmdir "$request" 2>/dev/null || :
/bin/mkdir -m 700 "$request" || exit 1
if ! /usr/bin/osascript -e 'tell application "System Events" to restart'; then
    /bin/rmdir "$request" || :
    exit 1
fi
