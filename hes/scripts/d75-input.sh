export LC_ALL=C TMPDIR=/private/tmp
printf 'D64 D75 TMPFS 8M UID %s\n' "$EUID"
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
/bin/sleep 3 || exit 2
printf '%s 19 23\n' "$$" > "$TMPDIR/request" || exit 4
printf 'D64 D75 REQUEST SENT\n'
for attempt in {1..20}; do
    if [[ -s $TMPDIR/reply ]] && read -r pid parent client sum < "$TMPDIR/reply"; then
        printf 'D64 WORKER PID %s PPID %s SUM %s\n' "$pid" "$parent" "$sum"
        [[ $parent == 1 && $PPID == 1 && $pid != $$ && $client == $$ && $sum == 42 ]] || exit 5
        printf 'D64 D75 WATCH OK\n'
        exit 0
    fi
    /bin/sleep 1 || exit 6
done
control=NONE
stage=UNSEEN
if [[ -s $TMPDIR/control ]] && read -r worker parent client < "$TMPDIR/control"; then
    control=INVALID
    [[ $parent == 1 && $client == $$ ]] && control=OK
fi
[[ -s $TMPDIR/status ]] && read -r stage < "$TMPDIR/status"
printf 'D64 D75 CONTROL %s WATCH %s\n' "$control" "$stage"
printf 'D64 D75 WATCH TIMEOUT\n'
exit 7
