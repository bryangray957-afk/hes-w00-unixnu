#!/bin/sh
# Guest only. No process arguments or environment variables are collected.
export LC_ALL=C
date
uptime
/usr/sbin/sysctl hw.ncpu hw.activecpu hw.memsize hw.cpufrequency vm.loadavg
vm_stat
# Skip the first top sample, which spans process lifetime.
top -l 6 -s 2 -n 8 -o cpu -stats pid,command,cpu,threads,state,time,mem |
awk '/^Processes:/{sample++} sample>1 && (/^(Processes:|CPU usage:|PhysMem:|Disks:|VM:|Load Avg:|PID)/ || /^[ ]*[0-9]+[ ]/){print}'
vm_stat
date
