#!/bin/sh
# Run in guest via ssh-usb.py. Only system and graphics process diagnostics.
date
uname -a
id
uptime
vm_stat
ps -A -o pid,stat,%cpu,rss,etime,comm | grep -Ei 'WindowServer|Wallpaper|Dock$|Finder$|loginwindow|sshd|kernel_task'
/usr/bin/log show --last 3m --style compact --predicate '(process == "WindowServer" OR process BEGINSWITH "Wallpaper" OR process == "kernel") AND (messageType == error OR messageType == fault OR eventMessage CONTAINS[c] "GPU" OR eventMessage CONTAINS[c] "HES ")' 2>&1 | tail -180
