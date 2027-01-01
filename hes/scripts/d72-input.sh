export LC_ALL=C TMPDIR=/private/tmp
printf 'D64 D72 TMPFS 8M UID %s\n' "$EUID"
msg=$(/sbin/mount_tmpfs -o nosuid,nodev,noexec -s 8388608 "$TMPDIR" 2>&1)
rc=$?
printf 'D64 MOUNT RC %s %.40s\n' "$rc" "${msg: -40}"
if ((rc)); then
    printf 'D64 ERR %.48s\n' "$msg"
    exit 1
fi
umask 077
set -C
printf 'D64 CLIENT PID %s PPID %s\n' "$$" "$PPID"
printf '%s 19 23\n' "$$" > "$TMPDIR/request" || exit 2
for attempt in {1..12}; do
    if [[ -s $TMPDIR/reply ]] && read -r pid parent client sum < "$TMPDIR/reply"; then
        printf 'D64 WORKER PID %s PPID %s\n' "$pid" "$parent"
        [[ $parent == 1 && $PPID == 1 && $pid != $$ && $client == $$ && $sum == 42 ]] || exit 3
        printf 'D64 D72 TWO JOBS SUM 42 OK\n'
        exit 0
    fi
    /bin/sleep 1 || exit 4
done
printf 'D64 D72 WORKER TIMEOUT\n'
exit 5
