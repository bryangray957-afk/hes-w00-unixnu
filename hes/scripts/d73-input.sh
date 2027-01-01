export LC_ALL=C TMPDIR=/private/tmp
printf 'D64 D73 TMPFS 8M UID %s\n' "$EUID"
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
for round in 1 2; do
    printf '%s %s\n' "$$" "$round" > "$TMPDIR/request$round" || exit 2
    reply=$TMPDIR/reply$round
    for attempt in {1..20}; do
        if [[ -s $reply ]] && read -r pid parent client value < "$reply"; then
            printf 'D64 ROUND %s PID %s PPID %s VALUE %s\n' "$round" "$pid" "$parent" "$value"
            [[ $parent == 1 && $PPID == 1 && $pid != $$ && $pid != "$previous" && $client == $$ && $value == $((21*round)) ]] || exit 3
            previous=$pid
            continue 2
        fi
        /bin/sleep 1 || exit 4
    done
    printf 'D64 D73 TIMEOUT ROUND %s\n' "$round"
    exit 5
done
printf 'D64 D73 RESTART OK\n'
