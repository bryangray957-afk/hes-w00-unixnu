umask 077
cd / || exit 1
for n in 1 2 3; do
    for tick in {0..119}; do
        [[ -f /private/tmp/request$n ]] && break
        /bin/sleep 1 || exit 2
    done
    read -r client key < "/private/tmp/request$n" || exit 3
    case "$key" in kern.osrelease|hw.ncpu|hw.pagesize) ;; *) exit 4 ;; esac
    value=$(/usr/sbin/sysctl -n "$key" 2>/dev/null)
    rc=$?
    printf '%s %s %s %s %s %s\n' "$$" "$PPID" "$client" "$key" "$rc" "$value" > "/private/tmp/reply$n" || exit 5
done
